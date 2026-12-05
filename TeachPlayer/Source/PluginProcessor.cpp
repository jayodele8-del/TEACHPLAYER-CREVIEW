#include "PluginProcessor.h"
#include "PluginEditor.h"

TeachPlayerProcessor::TeachPlayerProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    // JUCE 9 no longer provides addDefaultFormats(); register the VST3 host explicitly.
    pluginFormats.addFormat (new juce::VST3PluginFormat());
    audioFormats.registerBasicFormats();
    synth.addSound (new SineSound());
    for (int i = 0; i < 16; ++i) synth.addVoice (new SineVoice());
    setOnboardPreset (0);

    // Restore the last successful VST3 scan from disk. Startup never scans plug-in
    // folders; users explicitly rescan only when they install another VST3.
    const auto cacheFile = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                               .getChildFile ("TeachPlayer").getChildFile ("vst3-cache.xml");
    if (auto xml = juce::XmlDocument::parse (cacheFile))
    {
        juce::KnownPluginList cachedPlugins;
        cachedPlugins.recreateFromXml (*xml);
        const auto cachedTypes = cachedPlugins.getTypes();
        for (const auto& description : cachedTypes)
            if (description.pluginFormatName.equalsIgnoreCase ("VST3"))
                vst3Descriptions.add (new juce::PluginDescription (description));
    }
}

TeachPlayerProcessor::~TeachPlayerProcessor()
{
    if (scanThread.joinable())
        scanThread.join();
}

void TeachPlayerProcessor::prepareToPlay (double sr, int blockSize)
{
    currentSampleRate = sr;
    currentBlockSize = blockSize;
    synth.setCurrentPlaybackSampleRate (sr);
    engine.prepare (sr);
    {
        const juce::ScopedLock audioLock (audioTransportLock);
        audioTransport.prepareToPlay (blockSize, sr);
        audioMixBuffer.setSize (2, juce::jmax (1, blockSize), false, false, true);
    }

    const juce::ScopedLock sl (instrumentLock);
    if (instrument != nullptr)
    {
        instrument->setPlayConfigDetails (0, 2, sr, blockSize);
        instrument->prepareToPlay (sr, blockSize);
    }
}

void TeachPlayerProcessor::setMetronomeEnabled (bool enabled)
{
    metronomeEnabled.store (enabled);
    if (enabled)
        metronomeBeatCounter.store (0);
}

void TeachPlayerProcessor::setMetronomeSettings (double bpm, int beatsPerBar, int beatDenominator, int subdivisions)
{
    metronomeBpm.store (juce::jlimit (40.0, 240.0, bpm));
    metronomeBeatsPerBar.store (juce::jlimit (1, 12, beatsPerBar));
    metronomeBeatDenominator.store (beatDenominator == 8 ? 8 : 4);
    metronomeSubdivisions.store (juce::jlimit (1, 3, subdivisions));
}

void TeachPlayerProcessor::releaseResources()
{
    {
        const juce::ScopedLock audioLock (audioTransportLock);
        audioTransport.stop();
        audioTransport.setSource (nullptr);
        audioTransport.releaseResources();
        audioSource.reset();
        audioLoaded = false;
    }
    const juce::ScopedLock sl (instrumentLock);
    if (instrument != nullptr)
        instrument->releaseResources();
}


bool TeachPlayerProcessor::loadAudioFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

    std::unique_ptr<juce::AudioFormatReader> reader (audioFormats.createReaderFor (file));
    if (reader == nullptr)
        return false;

    // Reject malformed/unsupported files before handing a reader to the transport.
    // A zero/invalid sample rate or empty stream can make transport setup unsafe.
    const double sourceRate = reader->sampleRate;
    if (! std::isfinite (sourceRate) || sourceRate < 8000.0 || sourceRate > 384000.0
        || reader->lengthInSamples <= 0 || reader->numChannels <= 0)
        return false;

    auto newSource = std::make_unique<juce::AudioFormatReaderSource> (reader.release(), true);

    // The audio callback and the UI file chooser both access AudioTransportSource.
    // Serialize source replacement with getNextAudioBlock so the old reader cannot
    // be destroyed while the callback is decoding from it.
    {
        const juce::ScopedLock audioLock (audioTransportLock);
        audioTransport.stop();
        audioTransport.setSource (nullptr);
        audioLoaded = false;
        audioSource.reset();
        audioSource = std::move (newSource);
        audioTransport.setSource (audioSource.get(), 0, nullptr, sourceRate);
        audioTransport.setPosition (0.0);
        audioFileName = file.getFileName();
        audioLoaded = true;
    }
    return true;
}

juce::StringArray TeachPlayerProcessor::getVST3InstrumentNames() const
{
    juce::StringArray names;
    const juce::ScopedLock sl (instrumentLock);
    for (const auto* description : vst3Descriptions)
        if (description != nullptr)
            names.add (description->name + (description->isInstrument ? "" : " [VST3 plug-in]"));
    return names;
}

void TeachPlayerProcessor::scanVST3InstrumentsAsync (
    std::function<void (const juce::StringArray&, const juce::String&)> completion,
    std::function<void (const juce::String&)> progress)
{
    if (scanInProgress.exchange (true))
    {
        if (completion)
            juce::MessageManager::callAsync ([completion = std::move (completion)] { completion ({}, "A VST3 scan is already in progress. Please wait for it to finish."); });
        return;
    }

    if (scanThread.joinable())
        scanThread.join();

    scanThread = std::thread ([this, completion = std::move (completion),
                               progress = std::move (progress)] () mutable
    {
        juce::StringArray names;
        juce::OwnedArray<juce::PluginDescription> discovered;
        juce::KnownPluginList knownPlugins;
        juce::String diagnostic;

        // Do not assume VST3 is format index zero. Ask the format manager for
        // the actual VST3 format so a different registered format cannot make
        // this scan silently search the wrong plugin type.
        juce::AudioPluginFormat* vst3Format = nullptr;
        for (int i = 0; i < pluginFormats.getNumFormats(); ++i)
        {
            auto* candidate = pluginFormats.getFormat (i);
            if (candidate != nullptr && candidate->getName().equalsIgnoreCase ("VST3"))
            {
                vst3Format = candidate;
                break;
            }
        }

        if (vst3Format == nullptr)
        {
            diagnostic = "This TeachPlayer build does not have VST3 hosting enabled.";
        }
        else
        {
            const auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
            const auto quarantine = appData.getChildFile ("TeachPlayer").getChildFile ("vst3-scan-deadmans-pedal");
            quarantine.getParentDirectory().createDirectory();

            auto searchPaths = vst3Format->getDefaultLocationsToSearch();
            const juce::File locations[] {
                juce::File ("C:/Program Files/Common Files/VST3"),
                juce::File ("C:/Program Files (x86)/Common Files/VST3"),
                juce::File ("C:/Program Files/Steinberg/VST3"),
                juce::File ("C:/Program Files/Common Files/Steinberg/Audio/Plug-Ins/VST3"),
                appData.getChildFile ("Programs/Common/VST3"),
                appData.getChildFile ("VST3"),
                appData.getChildFile ("Steinberg/Audio/Plug-Ins/VST3")
            };

            for (const auto& path : locations)
            {
                if (! path.isDirectory())
                    continue;

                bool alreadyPresent = false;
                for (int i = 0; i < searchPaths.getNumPaths(); ++i)
                    if (searchPaths[i] == path)
                    {
                        alreadyPresent = true;
                        break;
                    }

                if (! alreadyPresent)
                    searchPaths.add (path);
            }

            // Scan only actual VST3 directories. Report the current path to the
            // UI so a slow vendor bundle never looks like a silent frozen scan.
            juce::PluginDirectoryScanner scanner (knownPlugins, *vst3Format,
                                                   searchPaths, true, quarantine, false);
            int scanned = 0;
            juce::String currentPath;
            while (scanned < 1000 && scanner.scanNextFile (true, currentPath))
            {
                ++scanned;
                if (progress)
                {
                    const auto status = "Scanning VST3 " + juce::String (scanned)
                                      + ": " + juce::File (currentPath).getFileName();
                    juce::MessageManager::callAsync ([progress, status] { progress (status); });
                }
            }

            const auto foundTypes = knownPlugins.getTypes();
            for (const auto& description : foundTypes)
            {
                if (description.pluginFormatName.equalsIgnoreCase ("VST3"))
                {
                    discovered.add (new juce::PluginDescription (description));
                    names.add (description.name + (description.isInstrument ? "" : " [VST3 plug-in]"));
                }
            }

            diagnostic = "Rescanned " + juce::String (scanned) + " VST3 item(s); found "
                       + juce::String (names.size()) + " plug-in(s).";

            // Persist the successful scan so the next launch can populate the
            // instrument menu immediately without walking plug-in directories.
            const auto cacheFile = appData.getChildFile ("TeachPlayer").getChildFile ("vst3-cache.xml");
            cacheFile.getParentDirectory().createDirectory();
            if (auto xml = knownPlugins.createXml())
                xml->writeTo (cacheFile);
        }

        // Keep the cached descriptions in alphabetical order so the visible
        // list and the indexes passed to loadVST3Instrument always agree.
        std::vector<juce::PluginDescription> sortedDescriptions;
        for (auto* description : discovered)
            if (description != nullptr)
                sortedDescriptions.push_back (*description);
        std::stable_sort (sortedDescriptions.begin(), sortedDescriptions.end(),
            [] (const juce::PluginDescription& a, const juce::PluginDescription& b)
            {
                const int comparison = a.name.compareIgnoreCase (b.name);
                if (comparison != 0) return comparison < 0;
                return a.pluginFormatName.compareIgnoreCase (b.pluginFormatName) < 0;
            });

        names.clear();
        {
            const juce::ScopedLock sl (instrumentLock);
            vst3Descriptions.clear();
            for (const auto& description : sortedDescriptions)
            {
                vst3Descriptions.add (new juce::PluginDescription (description));
                names.add (description.name + (description.isInstrument ? "" : " [VST3 plug-in]"));
            }
        }

        scanInProgress = false;
        juce::MessageManager::callAsync ([completion = std::move (completion), names,
                                          diagnostic, progress] () mutable
        {
            if (progress) progress (diagnostic);
            if (completion) completion (names, diagnostic);
        });
    });
}

void TeachPlayerProcessor::loadVST3Instrument (int index,
                                                std::function<void (bool, const juce::String&)> completion)
{
    juce::PluginDescription description;
    {
        const juce::ScopedLock sl (instrumentLock);
        if (! juce::isPositiveAndBelow (index, vst3Descriptions.size()))
        {
            if (completion) completion (false, "The selected VST3 instrument is no longer available.");
            return;
        }
        description = *vst3Descriptions[index];
    }
    const auto name = description.name;
    pluginFormats.createPluginInstanceAsync (description, currentSampleRate, currentBlockSize,
        [this, name, completion = std::move (completion)] (std::unique_ptr<juce::AudioPluginInstance> instance,
                                                           const juce::String& error) mutable
        {
            if (instance == nullptr)
            {
                if (completion) completion (false, error.isNotEmpty() ? error : "TeachPlayer could not load this VST3 instrument.");
                return;
            }

            instance->setPlayConfigDetails (0, 2, currentSampleRate, currentBlockSize);
            instance->prepareToPlay (currentSampleRate, currentBlockSize);

            std::unique_ptr<juce::AudioPluginInstance> previous;
            {
                const juce::ScopedLock sl (instrumentLock);
                previous = std::move (instrument);
                instrument = std::move (instance);
                instrumentName = name;
            }
            previous.reset();
            if (completion) completion (true, {});
        });
}

juce::StringArray TeachPlayerProcessor::getOnboardPresetNames()
{
    return { "Concert Grand (synth)", "Electric Piano", "Wurlitzer-style EP",
             "Organ", "Strings", "Soft Pad" };
}

void TeachPlayerProcessor::setOnboardPreset (int preset)
{
    const int selected = juce::jlimit (0, 5, preset);
    onboardPreset = selected;
    const juce::ScopedLock sl (instrumentLock);
    for (int i = 0; i < synth.getNumVoices(); ++i)
        if (auto* voice = dynamic_cast<SineVoice*> (synth.getVoice (i)))
            voice->setPreset (selected);
    fluidSynth.setProgram (selected);
}

bool TeachPlayerProcessor::loadSoundFont (const juce::File& file, juce::String& error)
{
    const juce::ScopedLock sl (instrumentLock);
    return fluidSynth.loadSoundFont (file, error);
}

bool TeachPlayerProcessor::isSoundFontLoaded() const
{
    const juce::ScopedLock sl (instrumentLock);
    return fluidSynth.isLoaded();
}

juce::String TeachPlayerProcessor::getSoundFontName() const
{
    const juce::ScopedLock sl (instrumentLock);
    return fluidSynth.getSoundFontName();
}

void TeachPlayerProcessor::unloadVST3Instrument()
{
    std::unique_ptr<juce::AudioPluginInstance> previous;
    {
        const juce::ScopedLock sl (instrumentLock);
        previous = std::move (instrument);
        instrumentName.clear();
    }
    previous.reset();
}

juce::String TeachPlayerProcessor::getLoadedInstrumentName() const
{
    const juce::ScopedLock sl (instrumentLock);
    return instrumentName;
}

juce::AudioProcessorEditor* TeachPlayerProcessor::createInstrumentEditor()
{
    const juce::ScopedLock sl (instrumentLock);
    return instrument != nullptr ? instrument->createEditorIfNeeded() : nullptr;
}

void TeachPlayerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    const int n = buffer.getNumSamples();

    // Inject on-screen keyboard events before capturing live MIDI. This ensures
    // both the physical MIDI input and the virtual keyboard feed the live-note
    // recorder, chord analyser and stave display.
    keyboardState.processNextMidiBuffer (midi, 0, n, true);
    engine.captureLive (midi, n);

    juce::MidiBuffer generated;
    engine.process (n, generated);                             // the MIDI file
    keyboardState.processNextMidiBuffer (generated, 0, n, false);
    midi.addEvents (generated, 0, n, 0);
    {
        const juce::ScopedLock sl (instrumentLock);
        if (instrument != nullptr) instrument->processBlock (buffer, midi);
        else if (fluidSynth.isLoaded()) fluidSynth.render (buffer, midi);
        else synth.renderNextBlock (buffer, midi, 0, n);
    }

    {
        const juce::ScopedLock audioLock (audioTransportLock);
        if (audioLoaded.load() && audioMixBuffer.getNumSamples() > 0)
        {
            // Host block sizes can vary. Process in preallocated chunks instead of
            // silently dropping audio whenever a host supplies a larger block.
            int offset = 0;
            while (offset < n)
            {
                int chunk = juce::jmin (audioMixBuffer.getNumSamples(), n - offset);
                if (audioLoopEnabled.load())
                {
                    const double loopStart = audioLoopStart.load();
                    const double loopEnd = audioLoopEnd.load();
                    const double position = audioTransport.getCurrentPosition();
                    if (loopEnd > loopStart && position >= loopEnd - 0.001)
                        audioTransport.setPosition (loopStart);
                    if (loopEnd > loopStart)
                    {
                        const double untilLoop = loopEnd - audioTransport.getCurrentPosition();
                        chunk = juce::jmin (chunk, juce::jmax (1, (int) std::ceil (untilLoop * currentSampleRate)));
                    }
                }
                audioMixBuffer.clear (0, chunk);
                audioTransport.getNextAudioBlock ({ &audioMixBuffer, 0, chunk });
                for (int channel = 0; channel < juce::jmin (2, buffer.getNumChannels()); ++channel)
                    buffer.addFrom (channel, offset, audioMixBuffer, channel, 0, chunk, (float) audioVolume.load());
                offset += chunk;
            }
        }
    }
    // Sample-count based metronome click generation runs on the audio thread.
    const bool metroOn = metronomeEnabled.load();
    if (! metroOn)
    {
        metronomeWasEnabled = false;
        metronomeSamplesUntilEvent = 0.0;
        metronomeClickSamplesRemaining = 0;
        metronomeSubdivisionInBeat = 0;
    }
    else
    {
        const double bpm = metronomeBpm.load();
        const int beatsPerBar = metronomeBeatsPerBar.load();
        const int denominator = metronomeBeatDenominator.load();
        const int subdivisions = metronomeSubdivisions.load();

        if (! metronomeWasEnabled || bpm != lastMetronomeBpm
            || beatsPerBar != lastMetronomeBeatsPerBar
            || denominator != lastMetronomeBeatDenominator
            || subdivisions != lastMetronomeSubdivisions)
        {
            metronomeWasEnabled = true;
            metronomeSamplesUntilEvent = 0.0;
            metronomeBeatInBar = 0;
            metronomeSubdivisionInBeat = 0;
            metronomeClickSamplesRemaining = 0;
            metronomeBeatCounter.store (0);
            lastMetronomeBpm = bpm;
            lastMetronomeBeatsPerBar = beatsPerBar;
            lastMetronomeBeatDenominator = denominator;
            lastMetronomeSubdivisions = subdivisions;
        }

        const double beatSamples = currentSampleRate * 60.0 / bpm * (4.0 / (double) denominator);
        const double subdivisionSamples = beatSamples / (double) subdivisions;
        const int clickLength = juce::jmax (1, (int) std::round (currentSampleRate * 0.022));
        for (int sample = 0; sample < n; ++sample)
        {
            if (metronomeSamplesUntilEvent <= 0.0)
            {
                const bool downbeat = metronomeBeatInBar == 0 && metronomeSubdivisionInBeat == 0;
                metronomeClickFrequency = downbeat ? 1850.0 : 1250.0;
                metronomeClickAmplitude = downbeat ? 0.28f : (metronomeSubdivisionInBeat == 0 ? 0.18f : 0.11f);
                metronomeClickPhase = 0.0;
                metronomeClickSamplesRemaining = clickLength;
                if (metronomeSubdivisionInBeat == 0)
                    metronomeBeatCounter.fetch_add (1);

                ++metronomeSubdivisionInBeat;
                if (metronomeSubdivisionInBeat >= subdivisions)
                {
                    metronomeSubdivisionInBeat = 0;
                    metronomeBeatInBar = (metronomeBeatInBar + 1) % beatsPerBar;
                }
                metronomeSamplesUntilEvent = subdivisionSamples;
            }

            if (metronomeClickSamplesRemaining > 0)
            {
                const float envelope = (float) metronomeClickSamplesRemaining / (float) clickLength;
                const float click = (float) std::sin (metronomeClickPhase) * metronomeClickAmplitude * envelope;
                for (int channel = 0; channel < juce::jmin (2, buffer.getNumChannels()); ++channel)
                    buffer.addSample (channel, sample, click);
                metronomeClickPhase += juce::MathConstants<double>::twoPi * metronomeClickFrequency / currentSampleRate;
                --metronomeClickSamplesRemaining;
            }
            metronomeSamplesUntilEvent -= 1.0;
        }
    }

}

juce::AudioProcessorEditor* TeachPlayerProcessor::createEditor() { return new TeachPlayerEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TeachPlayerProcessor(); }

void TeachPlayerProcessor::startAudioPlayback()
{
    const juce::ScopedLock audioLock (audioTransportLock);
    if (audioLoaded.load()) audioTransport.start();
}

void TeachPlayerProcessor::pauseAudioPlayback()
{
    const juce::ScopedLock audioLock (audioTransportLock);
    audioTransport.stop();
}

void TeachPlayerProcessor::stopAudioPlayback()
{
    const juce::ScopedLock audioLock (audioTransportLock);
    audioTransport.stop();
    audioTransport.setPosition (0.0);
}

bool TeachPlayerProcessor::isAudioPlaying() const
{
    const juce::ScopedLock audioLock (audioTransportLock);
    return audioTransport.isPlaying();
}

juce::String TeachPlayerProcessor::getAudioFileName() const
{
    const juce::ScopedLock audioLock (audioTransportLock);
    return audioFileName;
}

double TeachPlayerProcessor::getAudioLengthSeconds() const
{
    const juce::ScopedLock audioLock (audioTransportLock);
    return audioTransport.getLengthInSeconds();
}

double TeachPlayerProcessor::getAudioPositionSeconds() const
{
    const juce::ScopedLock audioLock (audioTransportLock);
    return audioTransport.getCurrentPosition();
}

void TeachPlayerProcessor::setAudioPositionSeconds (double seconds)
{
    const juce::ScopedLock audioLock (audioTransportLock);
    if (audioLoaded.load()) audioTransport.setPosition (juce::jlimit (0.0, audioTransport.getLengthInSeconds(), seconds));
}
void TeachPlayerProcessor::nudgeAudioPosition (double seconds)
{
    const juce::ScopedLock audioLock (audioTransportLock);
    if (audioLoaded.load()) audioTransport.setPosition (juce::jlimit (0.0, audioTransport.getLengthInSeconds(), audioTransport.getCurrentPosition() + seconds));
}
void TeachPlayerProcessor::setAudioLoopRegion (double startSeconds, double endSeconds)
{
    const juce::ScopedLock audioLock (audioTransportLock);
    const double length = audioTransport.getLengthInSeconds();
    const double start = juce::jlimit (0.0, length, startSeconds), end = juce::jlimit (0.0, length, endSeconds);
    if (end - start >= 0.05) { audioLoopStart = start; audioLoopEnd = end; audioLoopEnabled = true; }
}
void TeachPlayerProcessor::clearAudioLoopRegion()
{
    audioLoopEnabled = false; audioLoopStart = 0.0; audioLoopEnd = 0.0;
}
void TeachPlayerProcessor::setAudioLoopEnabled (bool enabled)
{
    audioLoopEnabled = enabled && audioLoopEnd.load() - audioLoopStart.load() >= 0.05;
}
