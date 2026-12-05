#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "MidiEngine.h"
#include "SineSynth.h"
#include "FluidSynthEngine.h"
#include <thread>

class TeachPlayerProcessor : public juce::AudioProcessor
{
public:
    TeachPlayerProcessor();
    ~TeachPlayerProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "TeachPlayer"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& dest) override
    {
        juce::XmlElement xml ("TEACHPLAYER");
        xml.setAttribute ("highlight", juce::String::toHexString ((int) highlightARGB.load()));
        xml.setAttribute ("names", nameMode.load());
        xml.setAttribute ("onboardPreset", onboardPreset.load());
        xml.setAttribute ("audioVolume", audioVolume.load());
        copyXmlToBinary (xml, dest);
    }

    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size))
            if (xml->hasTagName ("TEACHPLAYER"))
            {
                highlightARGB = (juce::uint32) xml->getStringAttribute ("highlight", "ff3dd6c6").getHexValue32();
                nameMode = juce::jlimit (0, 2, xml->getIntAttribute ("names", 1));
                setOnboardPreset (xml->getIntAttribute ("onboardPreset", 0));
                setAudioVolume (xml->getDoubleAttribute ("audioVolume", 1.0));
            }
    }

    MidiEngine engine;
    juce::MidiKeyboardState keyboardState;

    juce::StringArray getVST3InstrumentNames() const;
    void scanVST3InstrumentsAsync (std::function<void (const juce::StringArray&, const juce::String&)> completion,
                                  std::function<void (const juce::String&)> progress = {});
    void loadVST3Instrument (int index, std::function<void (bool, const juce::String&)> completion);
    void unloadVST3Instrument();
    void setOnboardPreset (int preset);
    bool loadSoundFont (const juce::File& file, juce::String& error);
    bool isSoundFontLoaded() const;
    juce::String getSoundFontName() const;
    int getOnboardPreset() const { return onboardPreset.load(); }
    static juce::StringArray getOnboardPresetNames();

    bool loadAudioFile (const juce::File& file);
    void startAudioPlayback();
    void pauseAudioPlayback();
    void stopAudioPlayback();
    bool isAudioLoaded() const { return audioLoaded.load(); }
    bool isAudioPlaying() const;
    juce::String getAudioFileName() const;
    double getAudioLengthSeconds() const;
    double getAudioPositionSeconds() const;
    void setAudioPositionSeconds (double seconds);
    void setAudioVolume (double volume) { audioVolume = juce::jlimit (0.0, 1.0, volume); }
    double getAudioVolume() const { return audioVolume.load(); }
    void nudgeAudioPosition (double seconds);
    void setAudioLoopRegion (double startSeconds, double endSeconds);
    void clearAudioLoopRegion();
    void setAudioLoopEnabled (bool enabled);
    bool isAudioLoopEnabled() const { return audioLoopEnabled.load(); }
    double getAudioLoopStart() const { return audioLoopStart.load(); }
    double getAudioLoopEnd() const { return audioLoopEnd.load(); }
    juce::String getLoadedInstrumentName() const;
    juce::AudioProcessorEditor* createInstrumentEditor();

    void setMetronomeEnabled (bool enabled);
    bool isMetronomeEnabled() const { return metronomeEnabled.load(); }
    void setMetronomeSettings (double bpm, int beatsPerBar, int beatDenominator, int subdivisions);
    double getMetronomeBpm() const { return metronomeBpm.load(); }
    int getMetronomeBeatsPerBar() const { return metronomeBeatsPerBar.load(); }
    int getMetronomeBeatDenominator() const { return metronomeBeatDenominator.load(); }
    int getMetronomeSubdivisions() const { return metronomeSubdivisions.load(); }
    int getMetronomeBeatCounter() const { return metronomeBeatCounter.load(); }

    // user settings (saved with the plugin / standalone state)
    std::atomic<juce::uint32> highlightARGB { 0xff3dd6c6 };   // colour of pressed keys
    std::atomic<int> nameMode { 1 };                          // 0 off, 1 sounding notes, 2 all keys

    std::atomic<bool> metronomeEnabled { false };
    std::atomic<double> metronomeBpm { 100.0 };
    std::atomic<int> metronomeBeatsPerBar { 4 }, metronomeBeatDenominator { 4 }, metronomeSubdivisions { 1 };
    std::atomic<int> metronomeBeatCounter { 0 };

private:
    juce::Synthesiser synth;
    std::atomic<int> onboardPreset { 0 };
    FluidSynthEngine fluidSynth;
    juce::AudioPluginFormatManager pluginFormats;
    juce::OwnedArray<juce::PluginDescription> vst3Descriptions;
    std::unique_ptr<juce::AudioPluginInstance> instrument;
    mutable juce::CriticalSection instrumentLock;
    juce::String instrumentName;
    juce::AudioFormatManager audioFormats;
    juce::AudioTransportSource audioTransport;
    mutable juce::CriticalSection audioTransportLock;
    std::unique_ptr<juce::AudioFormatReaderSource> audioSource;
    std::atomic<bool> audioLoaded { false };
    std::atomic<double> audioVolume { 1.0 };
    std::atomic<bool> audioLoopEnabled { false };
    std::atomic<double> audioLoopStart { 0.0 }, audioLoopEnd { 0.0 };
    juce::AudioBuffer<float> audioMixBuffer;
    juce::String audioFileName;
    std::thread scanThread;
    std::atomic<bool> scanInProgress { false };
    double currentSampleRate = 44100.0;
    int currentBlockSize = 512;

    double metronomeSamplesUntilEvent = 0.0;
    int metronomeClickSamplesRemaining = 0, metronomeBeatInBar = 0, metronomeSubdivisionInBeat = 0;
    double metronomeClickPhase = 0.0, metronomeClickFrequency = 1200.0;
    float metronomeClickAmplitude = 0.18f;
    bool metronomeWasEnabled = false;
    double lastMetronomeBpm = 100.0;
    int lastMetronomeBeatsPerBar = 4, lastMetronomeBeatDenominator = 4, lastMetronomeSubdivisions = 1;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TeachPlayerProcessor)
};
