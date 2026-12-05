#include "PluginEditor.h"

void AudioPlayheadView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat().reduced (1.0f);
    const float cy = area.getCentreY(), th = 7.0f;
    auto track = juce::Rectangle<float> (area.getX(), cy - th * 0.5f, area.getWidth(), th);
    g.setColour (juce::Colour (0xff263b36)); g.fillRoundedRectangle (track, 3.5f);
    if (duration > 0.0 && hasLoop)
    {
        const float x1 = track.getX() + (float) (loopStart / duration) * track.getWidth();
        const float x2 = track.getX() + (float) (loopEnd / duration) * track.getWidth();
        g.setColour (juce::Colour (0x664bd8bd));
        g.fillRoundedRectangle (juce::Rectangle<float> (x1, track.getY() - 4.0f, x2 - x1, track.getHeight() + 8.0f), 4.0f);
    }
    if (duration > 0.0)
    {
        const float fraction = (float) (playhead / duration);
        g.setColour (Theme::accent); g.fillRoundedRectangle (track.withWidth (track.getWidth() * fraction), 3.5f);
        const float x = track.getX() + track.getWidth() * fraction;
        g.setColour (juce::Colours::white); g.fillEllipse (x - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    }
}
void AudioPlayheadView::mouseDown (const juce::MouseEvent& e)
{
    if (duration <= 0.0) return;
    auto area = getLocalBounds().reduced (1);
    playhead = juce::jlimit (0.0, 1.0, (double) (e.x - area.getX()) / juce::jmax (1, area.getWidth())) * duration;
    dragStart = dragEnd = playhead;
    dragging = true;
    if (onSeek) onSeek (playhead);
    repaint();
}
void AudioPlayheadView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging || duration <= 0.0) return;
    auto area = getLocalBounds().reduced (1);
    dragEnd = juce::jlimit (0.0, 1.0, (double) (e.x - area.getX()) / juce::jmax (1, area.getWidth())) * duration;
    repaint();
}
void AudioPlayheadView::mouseUp (const juce::MouseEvent&)
{
    if (! dragging) return;
    dragging = false;
    if (std::abs (dragEnd - dragStart) >= 0.1)
    {
        loopStart = juce::jmin (dragStart, dragEnd);
        loopEnd = juce::jmax (dragStart, dragEnd);
        hasLoop = true;
        if (onLoopSelected) onLoopSelected (loopStart, loopEnd);
    }
    repaint();
}

class TeachPlayerEditor::FloatingPanelWindow : public juce::DocumentWindow
{
public:
    FloatingPanelWindow (const juce::String& title, juce::Component& content,
                         std::function<void()> onClose)
        : DocumentWindow (title, Theme::panel, DocumentWindow::allButtons), closeCallback (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setResizable (true, true);
        setContentNonOwned (&content, true);
        centreWithSize (getWidth(), getHeight());
    }
    void closeButtonPressed() override
    {
        setVisible (false);
        if (closeCallback) closeCallback();
    }
private:
    std::function<void()> closeCallback;
};

MetronomePanel::MetronomePanel (TeachPlayerProcessor& p) : processor (p)
{
    tempoLabel.setText ("TEMPO", juce::dontSendNotification);
    meterLabel.setText ("TIME SIGNATURE", juce::dontSendNotification);
    subdivisionLabel.setText ("SUBDIVISION", juce::dontSendNotification);
    for (auto* label : { &tempoLabel, &meterLabel, &subdivisionLabel })
    {
        label->setFont (Theme::font (11.0f, true));
        label->setColour (juce::Label::textColourId, Theme::muted);
    }
    tempoLabel.setJustificationType (juce::Justification::centredLeft);
    meterLabel.setJustificationType (juce::Justification::centredLeft);
    subdivisionLabel.setJustificationType (juce::Justification::centredLeft);

    tempoSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    tempoSlider.setRange (40.0, 240.0, 1.0);
    tempoSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 26);
    tempoSlider.setValue (processor.getMetronomeBpm(), juce::dontSendNotification);
    tempoSlider.setTooltip ("Tempo in beats per minute. Adjust while the metronome is running.");

    meterBox.addItem ("2/4", 1);
    meterBox.addItem ("3/4", 2);
    meterBox.addItem ("4/4", 3);
    meterBox.addItem ("5/4", 4);
    meterBox.addItem ("6/8", 5);
    meterBox.addItem ("7/8", 6);
    meterBox.addItem ("12/8", 7);
    meterBox.setSelectedId (3, juce::dontSendNotification);

    subdivisionBox.addItem ("Quarter notes", 1);
    subdivisionBox.addItem ("Eighth notes", 2);
    subdivisionBox.addItem ("Triplets", 3);
    subdivisionBox.setSelectedId (1, juce::dontSendNotification);

    addAndMakeVisible (tempoLabel);
    addAndMakeVisible (meterLabel);
    addAndMakeVisible (subdivisionLabel);
    addAndMakeVisible (tempoSlider);
    addAndMakeVisible (meterBox);
    addAndMakeVisible (subdivisionBox);
    addAndMakeVisible (startStopButton);
    addAndMakeVisible (tapButton);

    tempoSlider.onValueChange = [this] { applySettings(); };
    meterBox.onChange = [this] { applySettings(); };
    subdivisionBox.onChange = [this] { applySettings(); };
    startStopButton.onClick = [this]
    {
        const bool enable = ! processor.isMetronomeEnabled();
        processor.setMetronomeEnabled (enable);
        startStopButton.setButtonText (enable ? "Stop" : "Start");
        repaint();
    };
    tapButton.onClick = [this]
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (lastTapTimeMs > 0.0)
        {
            const double interval = now - lastTapTimeMs;
            if (interval > 2000.0)
                tapIntervals.clear();
            else if (interval >= 250.0 && interval <= 2000.0)
            {
                tapIntervals.push_back (interval);
                if (tapIntervals.size() > 4)
                    tapIntervals.erase (tapIntervals.begin());
                double average = 0.0;
                for (const auto value : tapIntervals) average += value;
                average /= (double) tapIntervals.size();
                tempoSlider.setValue (juce::jlimit (40.0, 240.0, 60000.0 / average));
            }
        }
        lastTapTimeMs = now;
    };

    applySettings();
    setSize (500, 250);
    startTimerHz (30);
}

MetronomePanel::~MetronomePanel()
{
    stopTimer();
}

void MetronomePanel::applySettings()
{
    const int id = meterBox.getSelectedId();
    const int numerator = id == 1 ? 2 : id == 2 ? 3 : id == 3 ? 4 : id == 4 ? 5 : id == 5 ? 6 : id == 6 ? 7 : 12;
    const int denominator = id >= 5 ? 8 : 4;
    processor.setMetronomeSettings (tempoSlider.getValue(), numerator, denominator, subdivisionBox.getSelectedId());
}

void MetronomePanel::timerCallback()
{
    startStopButton.setButtonText (processor.isMetronomeEnabled() ? "Stop" : "Start");
    repaint();
}

void MetronomePanel::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    auto area = getLocalBounds().toFloat().reduced (18.0f);
    g.setColour (Theme::accent);
    g.setFont (Theme::font (21.0f, true));
    g.drawText ("METRONOME", area.removeFromTop (28.0f), juce::Justification::centredLeft);

    const int id = meterBox.getSelectedId();
    const int beats = id == 1 ? 2 : id == 2 ? 3 : id == 3 ? 4 : id == 4 ? 5 : id == 5 ? 6 : id == 6 ? 7 : 12;
    const int current = (processor.getMetronomeBeatCounter() - 1 + beats) % juce::jmax (1, beats);
    auto lights = area.removeFromBottom (54.0f).reduced (8.0f, 4.0f);
    const float step = lights.getWidth() / (float) beats;
    const float diameter = juce::jmin (22.0f, step * 0.55f);
    for (int i = 0; i < beats; ++i)
    {
        const auto centerX = lights.getX() + step * ((float) i + 0.5f);
        const auto centerY = lights.getCentreY();
        g.setColour (processor.isMetronomeEnabled() && i == current ? Theme::accent : Theme::panel.brighter (0.15f));
        g.fillEllipse (centerX - diameter * 0.5f, centerY - diameter * 0.5f, diameter, diameter);
        g.setColour (Theme::text);
        g.setFont (Theme::font (11.0f, true));
        g.drawText (juce::String (i + 1), (int) (centerX - step * 0.5f), (int) (centerY + diameter * 0.5f + 2.0f),
                    (int) step, 14, juce::Justification::centred);
    }
}

void MetronomePanel::resized()
{
    auto area = getLocalBounds().reduced (18);
    area.removeFromTop (30);
    auto tempoRow = area.removeFromTop (34);
    tempoLabel.setBounds (tempoRow.removeFromLeft (66));
    tempoSlider.setBounds (tempoRow.removeFromLeft (250));
    tempoRow.removeFromLeft (8);
    tapButton.setBounds (tempoRow.withSizeKeepingCentre (120, 30));

    area.removeFromTop (8);
    auto optionsRow = area.removeFromTop (34);
    meterLabel.setBounds (optionsRow.removeFromLeft (112));
    meterBox.setBounds (optionsRow.removeFromLeft (105).withSizeKeepingCentre (105, 30));
    optionsRow.removeFromLeft (10);
    subdivisionLabel.setBounds (optionsRow.removeFromLeft (92));
    subdivisionBox.setBounds (optionsRow.withSizeKeepingCentre (130, 30));

    area.removeFromTop (8);
    auto startRow = area.removeFromTop (32);
    startStopButton.setBounds (startRow.withSizeKeepingCentre (140, 32));
}

TeachPlayerEditor::TeachPlayerEditor (TeachPlayerProcessor& p)
    : AudioProcessorEditor (&p), proc (p), score (p.engine), liveScore (p.engine),
      keyboard (p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard),
      nameStrip (keyboard, p.keyboardState, p.engine), pianoPanel (keyboard, nameStrip)
{
    setLookAndFeel (&laf);

    for (auto* c : std::initializer_list<juce::Component*> {
            &openButton, &loopButton, &clearLoopButton, &zoomInButton, &zoomOutButton,
            &speed50, &speed75, &speed100, &playButton, &stopButton, &speedSlider,
            &titleLabel, &fileLabel, &posLabel, &bpmLabel, &speedCaption, &zoomCaption,
            &namesButton, &clearPlayedButton, &midiLabel, &colourButton, &colourCaption, &chordDisplay, &notationTabs,
            &floatPianoButton, &floatScoreButton, &floatChordButton, &instrumentButton, &soundFontButton, &recordButton, &exportButton, &audioButton, &bpmButton,
            &audioPlayButton, &audioStopButton, &audioBackButton, &audioForwardButton, &audioLoopButton, &audioClearLoopButton, &audioPlayhead, &audioTimeLabel, &audioVolumeSlider, &audioVolumeLabel,
            &metronomeButton, &pianoPanel, &onboardSoundBox })
        addAndMakeVisible (c);

    score.setLiveInputTab (false);
    liveScore.setLiveInputTab (true);
    notationTabs.addTab ("MIDI PLAYBACK", Theme::panel, &score, false);
    notationTabs.addTab ("LIVE INPUT", Theme::panel, &liveScore, false);
    notationTabs.setCurrentTabIndex (0, false);

    metronomePanel = std::make_unique<MetronomePanel> (proc);
    metronomeButton.onClick = [this] { showMetronomePanel(); };
    metronomeButton.setTooltip ("Open the tempo, time signature and beat subdivision metronome.");

    floatPianoButton.onClick = [this] { toggleFloatingPanel (0); };
    floatScoreButton.onClick = [this] { toggleFloatingPanel (1); };
    floatChordButton.onClick = [this] { toggleFloatingPanel (2); };
    instrumentButton.onClick = [this] { showVST3Menu(); };
    instrumentButton.setTooltip ("Scan for and load a third-party VST3 instrument.");
    soundFontButton.onClick = [this] { loadSoundFont(); };
    soundFontButton.setTooltip ("Load a sampled piano or other instrument from an SF2 SoundFont. Requires the 64-bit FluidSynth runtime.");
    const auto onboardNames = TeachPlayerProcessor::getOnboardPresetNames();
    for (int i = 0; i < onboardNames.size(); ++i)
        onboardSoundBox.addItem (onboardNames[i], i + 1);
    onboardSoundBox.setSelectedId (proc.getOnboardPreset() + 1, juce::dontSendNotification);
    onboardSoundBox.setTooltip ("Choose TeachPlayer's built-in synthesized instrument. Sampled piano libraries will be added separately.");
    onboardSoundBox.onChange = [this]
    {
        if (onboardSoundBox.getSelectedId() > 0)
            proc.setOnboardPreset (onboardSoundBox.getSelectedId() - 1);
    };

    titleLabel.setText ("TeachPlayer", juce::dontSendNotification);
    titleLabel.setFont (Theme::font (26.0f, true));
    titleLabel.setColour (juce::Label::textColourId, Theme::accent);

    fileLabel.setText ("No file loaded", juce::dontSendNotification);
    fileLabel.setFont (Theme::font (15.0f));
    fileLabel.setColour (juce::Label::textColourId, Theme::muted);
    fileLabel.setJustificationType (juce::Justification::centredRight);

    posLabel.setFont (Theme::font (18.0f, true));
    bpmLabel.setFont (Theme::font (14.0f));
    bpmLabel.setColour (juce::Label::textColourId, Theme::muted);

    speedCaption.setText ("SPEED", juce::dontSendNotification);
    speedCaption.setFont (Theme::font (12.0f, true));
    speedCaption.setColour (juce::Label::textColourId, Theme::muted);
    zoomCaption.setText ("ZOOM", juce::dontSendNotification);
    zoomCaption.setFont (Theme::font (12.0f, true));
    zoomCaption.setColour (juce::Label::textColourId, Theme::muted);
    zoomCaption.setJustificationType (juce::Justification::centredRight);


    openButton.onClick = [this] { openFile(); };
    audioButton.onClick = [this] { openAudioFile(); };
    audioButton.setTooltip ("Import MP3, WAV, AIFF, FLAC or OGG audio for playback alongside MIDI.");
    bpmButton.onClick = [this] { detectAudioTempo(); };
    audioPlayButton.onClick = [this] { if (proc.isAudioPlaying()) proc.pauseAudioPlayback(); else proc.startAudioPlayback(); };
    audioPlayButton.setTooltip ("Play or pause the imported audio.");
    audioStopButton.setTooltip ("Stop audio and return to the beginning.");
    audioBackButton.setTooltip ("Move backward 5 seconds.");
    audioForwardButton.setTooltip ("Move forward 5 seconds.");
    audioLoopButton.setTooltip ("Toggle playback of the selected range.");
    audioClearLoopButton.setTooltip ("Clear the selected loop range.");
    audioVolumeLabel.setText ("VOL", juce::dontSendNotification);
    audioVolumeLabel.setFont (Theme::font (11.0f, true));
    audioVolumeLabel.setColour (juce::Label::textColourId, Theme::muted);
    audioVolumeLabel.setJustificationType (juce::Justification::centred);
    audioVolumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    audioVolumeSlider.setRange (0.0, 1.0, 0.01);
    audioVolumeSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 42, 22);
    audioVolumeSlider.setValue (proc.getAudioVolume(), juce::dontSendNotification);
    audioVolumeSlider.setTooltip ("Set the imported MP3/audio playback volume without changing instrument volume.");
    audioVolumeSlider.onValueChange = [this] { proc.setAudioVolume (audioVolumeSlider.getValue()); };
    audioStopButton.onClick = [this] { proc.stopAudioPlayback(); };
    audioBackButton.onClick = [this] { proc.nudgeAudioPosition (-5.0); };
    audioForwardButton.onClick = [this] { proc.nudgeAudioPosition (5.0); };
    audioLoopButton.setClickingTogglesState (true);
    audioLoopButton.onClick = [this] { proc.setAudioLoopEnabled (audioLoopButton.getToggleState()); };
    audioClearLoopButton.onClick = [this] { proc.clearAudioLoopRegion(); audioLoopButton.setToggleState (false, juce::dontSendNotification); };
    audioPlayhead.onSeek = [this] (double seconds) { proc.setAudioPositionSeconds (seconds); };
    audioPlayhead.onLoopSelected = [this] (double start, double end) { proc.setAudioLoopRegion (start, end); audioLoopButton.setToggleState (true, juce::dontSendNotification); };
    audioTimeLabel.setFont (Theme::font (12.0f, true));
    audioTimeLabel.setColour (juce::Label::textColourId, Theme::muted);
    audioTimeLabel.setJustificationType (juce::Justification::centredRight);
    bpmButton.setTooltip ("Analyse the imported audio waveform and estimate its BPM.");
    playButton.onClick = [this]
    {
        if (proc.engine.isPlaying())
        {
            proc.engine.pause();
        }
        else
        {
            const auto liveHeld = proc.engine.getHeldLiveNotes();
            for (const int note : pausedFileKeys)
                if (liveHeld.count (note) == 0)
                    proc.keyboardState.noteOff (1, note, 0.0f);
            pausedFileKeys.clear();
            proc.engine.play();
        }
    };
    stopButton.onClick = [this]
    {
        const auto liveHeld = proc.engine.getHeldLiveNotes();
        for (const int note : pausedFileKeys)
            if (liveHeld.count (note) == 0)
                proc.keyboardState.noteOff (1, note, 0.0f);
        pausedFileKeys.clear();
        proc.engine.stop();
    };

    loopButton.setClickingTogglesState (true);
    loopButton.onClick = [this]
    {
        const bool on = loopButton.getToggleState();
        if (on && proc.engine.getLoopEnd() <= proc.engine.getLoopStart())
            proc.engine.setLoopRegion (0.0, proc.engine.getLengthBeats());
        proc.engine.setLoopEnabled (on);
    };
    clearLoopButton.onClick = [this]
    {
        proc.engine.setLoopEnabled (false);
        proc.engine.setLoopRegion (0.0, 0.0);
        loopButton.setToggleState (false, juce::dontSendNotification);
    };
    auto loopChanged = [this]
    {
        loopButton.setToggleState (proc.engine.isLoopOn(), juce::dontSendNotification);
    };
    score.onLoopChanged = loopChanged;

    zoomInButton.onClick  = [this]
    {
        (notationTabs.getCurrentTabIndex() == 1 ? liveScore : score).zoom (0.8);
    };
    zoomOutButton.onClick = [this]
    {
        (notationTabs.getCurrentTabIndex() == 1 ? liveScore : score).zoom (1.25);
    };

    speedSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    speedSlider.setRange (25, 150, 1);
    speedSlider.setValue (100, juce::dontSendNotification);
    speedSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 24);
    speedSlider.setTextValueSuffix ("%");
    speedSlider.onValueChange = [this] { proc.engine.setSpeed (speedSlider.getValue() / 100.0); };
    speed50.onClick  = [this] { speedSlider.setValue (50); };
    speed75.onClick  = [this] { speedSlider.setValue (75); };
    speed100.onClick = [this] { speedSlider.setValue (100); };

    keyboard.setBlackNoteLengthProportion (0.6f);   // shorter black keys
    keyboard.setAvailableRange (21, 108);
    keyboard.setScrollButtonsVisible (false);
    keyboard.setColour (juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour (0xffffffff));
    keyboard.setColour (juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour (0xff000000));
    keyboard.setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour (0xff000000));

    colourCaption.setText ("KEY COLOUR", juce::dontSendNotification);
    colourCaption.setFont (Theme::font (11.0f, true));
    colourCaption.setColour (juce::Label::textColourId, Theme::muted);
    colourCaption.setJustificationType (juce::Justification::centredRight);

    clearPlayedButton.onClick = [this] { proc.engine.clearLive(); };
    recordButton.setColour (juce::TextButton::buttonOnColourId, Theme::accent);
    recordButton.onClick = [this]
    {
        if (proc.engine.isRecording())
        {
            proc.engine.stopRecording();
            recordButton.setButtonText ("Record MIDI");
            recordButton.setToggleState (false, juce::dontSendNotification);
        }
        else
        {
            proc.engine.drainLive();
            proc.engine.startRecording();
            recordButton.setButtonText ("Stop Rec");
            recordButton.setToggleState (true, juce::dontSendNotification);
        }
    };
    exportButton.onClick = [this]
    {
        if (proc.engine.isRecording())
        {
            proc.engine.stopRecording();
            recordButton.setButtonText ("Record MIDI");
            recordButton.setToggleState (false, juce::dontSendNotification);
        }
        proc.engine.drainLive();
        if (proc.engine.getRecordedNotes().empty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                "Export MIDI", "There is no recorded MIDI take to export yet.");
            return;
        }
        exportChooser = std::make_unique<juce::FileChooser> ("Export recorded MIDI",
            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("TeachPlayer-Take.mid"),
            "*.mid");
        exportChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                    | juce::FileBrowserComponent::warnAboutOverwriting,
            [this] (const juce::FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == juce::File()) return;
                if (! file.hasFileExtension ("mid")) file = file.withFileExtension ("mid");
                if (! proc.engine.exportRecording (file))
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                        "Export MIDI", "TeachPlayer could not write the MIDI file.");
            });
    };
    midiLabel.setText ("MIDI IN", juce::dontSendNotification);
    midiLabel.setFont (Theme::font (11.0f, true));
    midiLabel.setColour (juce::Label::textColourId, Theme::muted);
    midiLabel.setJustificationType (juce::Justification::centredRight);

    colourButton.onClick = [this]
    {
        auto popup = std::make_unique<ColourPopup> (juce::Colour (proc.highlightARGB.load()),
                                                    [this] (juce::Colour c)
                                                    {
                                                        proc.highlightARGB = c.getARGB();
                                                        applyHighlight();
                                                    });
        juce::CallOutBox::launchAsynchronously (std::move (popup), colourButton.getBounds(), this);
    };
    namesButton.onClick = [this]
    {
        proc.nameMode = (proc.nameMode.load() + 1) % 3;
        applyNameMode();
    };
    applyHighlight();
    applyNameMode();

    setResizable (true, true);
    setResizeLimits (1050, 700, 2200, 1300);
    setSize (1150, 800);
    startTimerHz (60);
}

TeachPlayerEditor::~TeachPlayerEditor()
{
    stopTimer();
    pianoWindow.reset();
    scoreWindow.reset();
    chordWindow.reset();
    instrumentWindow.reset();
    metronomeWindow.reset();
    metronomePanel.reset();
    setLookAndFeel (nullptr);
}

void TeachPlayerEditor::openFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a MIDI file", juce::File(), "*.mid;*.midi");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (! f.existsAsFile()) return;

            if (proc.engine.load (f))
            {
                score.reload();
                fileLabel.setText (proc.engine.getFileName(), juce::dontSendNotification);
                loopButton.setToggleState (false, juce::dontSendNotification);
                lastResult = ChordAnalyzer::Result();
                lastNotes = {};
            }
            else
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                        "TeachPlayer", "Could not read that MIDI file.");
        });
}


void TeachPlayerEditor::loadSoundFont()
{
    soundFontChooser = std::make_unique<juce::FileChooser> ("Choose a SoundFont 2 library", juce::File(), "*.sf2");
    soundFontChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (! file.existsAsFile()) return;
            soundFontButton.setEnabled (false);
            soundFontButton.setButtonText ("Loading...");
            juce::String error;
            const bool loaded = proc.loadSoundFont (file, error);
            soundFontButton.setEnabled (true);
            if (loaded)
            {
                soundFontButton.setButtonText ("SF: " + proc.getSoundFontName().substring (0, 12));
                soundFontButton.setTooltip (file.getFileName() + " loaded. MIDI will play through this sampled SoundFont unless a VST3 instrument is active.");
            }
            else
            {
                soundFontButton.setButtonText ("Load SF2");
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "SoundFont loading", error);
            }
        });
}

void TeachPlayerEditor::openAudioFile()
{
    audioChooser = std::make_unique<juce::FileChooser> ("Choose an audio file", juce::File(),
        "*.mp3;*.wav;*.aif;*.aiff;*.flac;*.ogg");
    audioChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (! file.existsAsFile()) return;
            if (proc.loadAudioFile (file))
            {
                loadedAudioFile = file;
                audioPlayhead.setDuration (proc.getAudioLengthSeconds());
                audioPlayhead.setLoopRegion (0.0, 0.0);
                proc.clearAudioLoopRegion();
                audioLoopButton.setToggleState (false, juce::dontSendNotification);
                audioButton.setButtonText ("Audio loaded");
                audioButton.setTooltip (file.getFileName() + " | " +
                    juce::String (proc.getAudioLengthSeconds(), 1) + " seconds");
            }
            else
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                    "TeachPlayer", "Could not decode this audio file. Try MP3, WAV, AIFF, FLAC or OGG.");
        });
}

void TeachPlayerEditor::detectAudioTempo()
{
    if (! loadedAudioFile.existsAsFile())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
            "Detect BPM", "Import an audio file first.");
        return;
    }

    bpmButton.setEnabled (false);
    bpmButton.setButtonText ("Analysing...");
    const auto file = loadedAudioFile;
    juce::Component::SafePointer<TeachPlayerEditor> safeThis (this);
    std::thread ([safeThis, file]
    {
        const auto result = AudioBpmDetector::analyse (file);
        juce::MessageManager::callAsync ([safeThis, result]
        {
            if (safeThis == nullptr) return;
            safeThis->bpmButton.setEnabled (true);
            safeThis->bpmButton.setButtonText ("Detect BPM");
            safeThis->showDetectedTempo (result);
        });
    }).detach();
}

void TeachPlayerEditor::showDetectedTempo (const AudioBpmDetector::Result& result)
{
    if (! result.valid)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
            "BPM analysis", result.message);
        return;
    }

    auto* alert = new juce::AlertWindow ("Detected tempo", result.message, juce::MessageBoxIconType::InfoIcon);
    alert->addTextEditor ("bpm", juce::String (result.bpm, 1), "BPM (edit to correct)");
    alert->addButton ("Apply tempo", 1, juce::KeyPress (juce::KeyPress::returnKey));
    alert->addButton ("Cancel", 0);
    const auto details = "Estimated " + juce::String (result.bpm, 1) + " BPM | Half-time "
        + juce::String (result.halfTime, 1) + " | Double-time " + juce::String (result.doubleTime, 1)
        + " | Confidence " + juce::String (result.confidence * 100.0, 0) + "%";
    alert->setMessage (details);
    juce::Component::SafePointer<TeachPlayerEditor> safeThis (this);
    alert->enterModalState (true,
        juce::ModalCallbackFunction::create ([safeThis, alert] (int button)
        {
            if (button == 1 && safeThis != nullptr)
            {
                const double bpm = alert->getTextEditorContents ("bpm").getDoubleValue();
                if (bpm >= 30.0 && bpm <= 300.0)
                {
                    safeThis->proc.engine.setTempoAtBeat (0.0, bpm);
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                        "Tempo applied", juce::String (bpm, 1) + " BPM has been applied at the start of the project tempo map.");
                }
                else
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                        "Invalid BPM", "Enter a tempo between 30 and 300 BPM.");
            }
        }), true);
}

void TeachPlayerEditor::timerCallback()
{
    proc.engine.drainLive();

    // Playback sends all-notes-off when paused. Rebuild the visual key state from
    // the imported MIDI timeline so the chord at the frozen playhead stays visible.
    if (! proc.engine.isPlaying() && ! proc.engine.isLiveSessionActive())
    {
        const auto desired = proc.engine.getFileNotesAtBeat (proc.engine.getPositionBeats());
        const auto liveHeld = proc.engine.getHeldLiveNotes();
        for (const int note : pausedFileKeys)
            if (desired.count (note) == 0 && liveHeld.count (note) == 0)
                proc.keyboardState.noteOff (1, note, 0.0f);
        for (const int note : desired)
            if (pausedFileKeys.count (note) == 0 && liveHeld.count (note) == 0)
                proc.keyboardState.noteOn (1, note, 0.8f);
        pausedFileKeys = desired;
    }
    else if (proc.engine.isPlaying())
    {
        // The transport handler clears our paused overlay before playback resumes.
        // Do not send note-offs here: a resumed MIDI note may already be sounding.
        pausedFileKeys.clear();
    }

    std::set<int> notes;
    for (int n = 0; n < 128; ++n)
        if (proc.keyboardState.isNoteOnForChannels (0xffff, n)) notes.insert (n);

    const auto mine = proc.engine.getHeldLiveNotes();      // what YOU are holding down
    if (! mine.empty())
    {
        lastResult = ChordAnalyzer::analyze (mine);
        lastNotes = ChordAnalyzer::noteList (mine);
        chordDisplay.set (lastResult, lastNotes, true, true);
    }
    else if (! notes.empty())
    {
        lastResult = ChordAnalyzer::analyze (notes);
        lastNotes = ChordAnalyzer::noteList (notes);
        chordDisplay.set (lastResult, lastNotes, true, false);
    }
    else
        chordDisplay.set (lastResult, lastNotes, false);

    const double beats = proc.engine.getViewPositionBeats();
    const auto barBeat = proc.engine.getBarBeatAtBeat (beats);
    posLabel.setText ("BAR " + juce::String (barBeat.first)
                      + "   BEAT " + juce::String (barBeat.second),
                      juce::dontSendNotification);
    bpmLabel.setText (juce::String ((int) std::round (proc.engine.getTempoAtBeat (beats) * proc.engine.getSpeed())) + " BPM",
                      juce::dontSendNotification);

    playButton.setIcon (proc.engine.isPlaying() ? IconButton::Pause : IconButton::Play);
    audioPlayButton.setButtonText (proc.isAudioPlaying() ? "Pause" : "Play");
    const double audioPosition = proc.getAudioPositionSeconds();
    audioPlayhead.setDuration (proc.getAudioLengthSeconds());
    audioPlayhead.setPlayhead (audioPosition);
    audioPlayhead.setLoopRegion (proc.getAudioLoopStart(), proc.getAudioLoopEnd());
    const auto timeText = [] (double value) { int t=juce::jmax(0,(int)value); return juce::String::formatted("%02d:%02d",t/60,t%60); };
    audioTimeLabel.setText (timeText(audioPosition) + " / " + timeText(proc.getAudioLengthSeconds()), juce::dontSendNotification);
    audioLoopButton.setToggleState (proc.isAudioLoopEnabled(), juce::dontSendNotification);
    midiLabel.setColour (juce::Label::textColourId,
                         proc.engine.midiInputRecentlyActive() ? Theme::live : Theme::muted);
    score.tick();
    liveScore.tick();

    if (proc.highlightARGB.load() != appliedHighlight) applyHighlight();   // e.g. after state is restored
    if (proc.nameMode.load() != appliedNameMode) applyNameMode();
    if (appliedNameMode != 0) nameStrip.repaint();
}

void TeachPlayerEditor::applyHighlight()
{
    const juce::Colour c (proc.highlightARGB.load());
    appliedHighlight = c.getARGB();
    keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, c.withAlpha (0.85f));
    keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, c.withAlpha (0.3f));
    colourButton.setColourValue (c);
    nameStrip.setHighlight (c);
    keyboard.repaint();
}

void TeachPlayerEditor::applyNameMode()
{
    const int m = proc.nameMode.load();
    appliedNameMode = m;
    nameStrip.setMode (m);
    namesButton.setButtonText (m == 0 ? "Names: Off" : (m == 1 ? "Names: Playing" : "Names: All"));
}

void TeachPlayerEditor::showView (bool)
{
    score.setVisible (true);
    resized();
}

void TeachPlayerEditor::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
}

void TeachPlayerEditor::resized()
{
    auto area = getLocalBounds().reduced (14);

    // Two dedicated command rows prevent the file, instrument and panel controls
    // from competing for the same horizontal space.
    auto top = area.removeFromTop (36);
    titleLabel.setBounds (top.removeFromLeft (155));
    top.removeFromLeft (6);
    metronomeButton.setBounds (top.removeFromLeft (108).withSizeKeepingCentre (108, 30));
    top.removeFromLeft (8);
    floatChordButton.setBounds (top.removeFromRight (100).withSizeKeepingCentre (100, 30));
    top.removeFromRight (5);
    floatScoreButton.setBounds (top.removeFromRight (96).withSizeKeepingCentre (96, 30));
    top.removeFromRight (5);
    floatPianoButton.setBounds (top.removeFromRight (92).withSizeKeepingCentre (92, 30));
    top.removeFromRight (8);
    soundFontButton.setBounds (top.removeFromRight (92).withSizeKeepingCentre (92, 30));
    top.removeFromRight (5);
    instrumentButton.setBounds (top.removeFromRight (108).withSizeKeepingCentre (108, 30));

    area.removeFromTop (5);
    auto files = area.removeFromTop (34);
    openButton.setBounds (files.removeFromLeft (100).withSizeKeepingCentre (100, 32));
    files.removeFromLeft (6);
    audioButton.setBounds (files.removeFromLeft (108).withSizeKeepingCentre (108, 32));
    files.removeFromLeft (6);
    bpmButton.setBounds (files.removeFromLeft (100).withSizeKeepingCentre (100, 32));
    files.removeFromLeft (8);
    onboardSoundBox.setBounds (files.removeFromLeft (168).withSizeKeepingCentre (168, 30));
    files.removeFromLeft (8);
    colourCaption.setBounds (files.removeFromLeft (70));
    colourButton.setBounds (files.removeFromLeft (32).withSizeKeepingCentre (32, 30));
    files.removeFromLeft (10);
    namesButton.setBounds (files.removeFromLeft (112).withSizeKeepingCentre (112, 30));
    fileLabel.setBounds (files.reduced (8, 0));

    area.removeFromTop (6);
    auto audioRow = area.removeFromTop (78);
    auto audioControls = audioRow.removeFromTop (30);
    audioPlayButton.setBounds(audioControls.removeFromLeft(38).withSizeKeepingCentre(38,28)); audioControls.removeFromLeft(4);
    audioStopButton.setBounds(audioControls.removeFromLeft(34).withSizeKeepingCentre(34,28)); audioControls.removeFromLeft(4);
    audioBackButton.setBounds(audioControls.removeFromLeft(48).withSizeKeepingCentre(48,28)); audioControls.removeFromLeft(4);
    audioForwardButton.setBounds(audioControls.removeFromLeft(48).withSizeKeepingCentre(48,28)); audioControls.removeFromLeft(8);
    audioLoopButton.setBounds(audioControls.removeFromLeft(94).withSizeKeepingCentre(94,28)); audioControls.removeFromLeft(4);
    audioClearLoopButton.setBounds(audioControls.removeFromLeft(88).withSizeKeepingCentre(88,28));
    audioTimeLabel.setBounds(audioControls.removeFromRight(112));
    audioControls.removeFromRight (8);
    audioVolumeSlider.setBounds (audioControls.removeFromRight (126).withSizeKeepingCentre (126, 26));
    audioControls.removeFromRight (3);
    audioVolumeLabel.setBounds (audioControls.removeFromRight (34).withSizeKeepingCentre (34, 26));
    audioRow.removeFromTop(3); audioPlayhead.setBounds(audioRow);
    area.removeFromTop (6);
    auto transport = area.removeFromTop (76);
    auto transportTop = transport.removeFromTop (38);
    playButton.setBounds (transportTop.removeFromLeft (44).withSizeKeepingCentre (44, 36));
    transportTop.removeFromLeft (5);
    stopButton.setBounds (transportTop.removeFromLeft (38).withSizeKeepingCentre (38, 36));
    transportTop.removeFromLeft (10);
    posLabel.setBounds (transportTop.removeFromLeft (132));
    bpmLabel.setBounds (transportTop.removeFromLeft (76));
    transportTop.removeFromLeft (12);
    speedCaption.setBounds (transportTop.removeFromLeft (48));
    speedSlider.setBounds (transportTop);

    transport.removeFromTop (4);
    auto transportBottom = transport.removeFromTop (32);
    loopButton.setBounds (transportBottom.removeFromLeft (62).withSizeKeepingCentre (62, 30));
    transportBottom.removeFromLeft (5);
    clearLoopButton.setBounds (transportBottom.removeFromLeft (82).withSizeKeepingCentre (82, 30));
    transportBottom.removeFromLeft (5);
    clearPlayedButton.setBounds (transportBottom.removeFromLeft (90).withSizeKeepingCentre (90, 30));
    transportBottom.removeFromLeft (5);
    recordButton.setBounds (transportBottom.removeFromLeft (88).withSizeKeepingCentre (88, 30));
    transportBottom.removeFromLeft (5);
    exportButton.setBounds (transportBottom.removeFromLeft (88).withSizeKeepingCentre (88, 30));
    midiLabel.setBounds (transportBottom.removeFromLeft (58));
    zoomCaption.setBounds (transportBottom.removeFromRight (48));
    transportBottom.removeFromRight (4);
    zoomOutButton.setBounds (transportBottom.removeFromRight (32).withSizeKeepingCentre (32, 30));
    transportBottom.removeFromRight (4);
    zoomInButton.setBounds (transportBottom.removeFromRight (32).withSizeKeepingCentre (32, 30));
    transportBottom.removeFromRight (8);
    speed50.setBounds (transportBottom.removeFromRight (48).withSizeKeepingCentre (48, 30));
    transportBottom.removeFromRight (4);
    speed75.setBounds (transportBottom.removeFromRight (48).withSizeKeepingCentre (48, 30));
    transportBottom.removeFromRight (4);
    speed100.setBounds (transportBottom.removeFromRight (52).withSizeKeepingCentre (52, 30));

    area.removeFromTop (7);
    const int pianoHeight = 148;
    auto pianoArea = area.removeFromBottom (pianoHeight);
    area.removeFromBottom (8);

    // Put the notation staff above the chord-name strip.
    const int chordHeight = 68;
    auto chordArea = area.removeFromBottom (chordHeight);
    if (chordWindow == nullptr) chordDisplay.setBounds (chordArea);
    area.removeFromBottom (7);
    if (scoreWindow == nullptr) notationTabs.setBounds (area);
    if (pianoWindow == nullptr) pianoPanel.setBounds (pianoArea);
}

void TeachPlayerEditor::showMetronomePanel()
{
    if (metronomeWindow != nullptr)
    {
        metronomeWindow->setVisible (true);
        metronomeWindow->toFront (true);
        return;
    }
    metronomePanel->setVisible (true);
    metronomeWindow = std::make_unique<FloatingPanelWindow> (
        "TeachPlayer Metronome", *metronomePanel,
        [this] { juce::MessageManager::callAsync ([this] { restoreFloatingPanel (3); }); });
    metronomeWindow->setSize (520, 290);
    metronomeWindow->centreWithSize (520, 290);
    metronomeWindow->setVisible (true);
    metronomeWindow->toFront (true);
}

void TeachPlayerEditor::toggleFloatingPanel (int panel)
{
    juce::Component* component = panel == 0 ? static_cast<juce::Component*> (&pianoPanel)
                              : panel == 1 ? static_cast<juce::Component*> (&notationTabs)
                                           : static_cast<juce::Component*> (&chordDisplay);
    auto& window = panel == 0 ? pianoWindow : panel == 1 ? scoreWindow : chordWindow;
    if (window != nullptr)
    {
        window->setVisible (true);
        window->toFront (true);
        return;
    }

    removeChildComponent (component);
    component->setVisible (true);
    const auto title = panel == 0 ? "Virtual Piano" : panel == 1 ? "Stave / Notation" : "Chord Names";
    window = std::make_unique<FloatingPanelWindow> (title, *component, [this, panel] { juce::MessageManager::callAsync ([this, panel] { restoreFloatingPanel (panel); }); });
    window->setVisible (true);
    window->toFront (true);
    resized();
}

void TeachPlayerEditor::restoreFloatingPanel (int panel)
{
    if (panel == 3)
    {
        if (metronomeWindow != nullptr)
        {
            metronomeWindow->clearContentComponent();
            metronomeWindow.reset();
        }
        return;
    }
    auto& window = panel == 0 ? pianoWindow : panel == 1 ? scoreWindow : chordWindow;
    if (window == nullptr) return;
    auto* content = window->getContentComponent();
    window->clearContentComponent();
    if (content != nullptr)
        addAndMakeVisible (content);
    window.reset();
    resized();
}


namespace
{
class VST3InstrumentChooser final : public juce::Component,
                                    private juce::ListBoxModel
{
public:
    VST3InstrumentChooser (const juce::StringArray& pluginNames,
                           std::function<void (int)> onChoose)
        : chooseCallback (std::move (onChoose))
    {
        for (int i = 0; i < pluginNames.size(); ++i)
            entries.push_back ({ pluginNames[i], i });
        std::stable_sort (entries.begin(), entries.end(),
            [] (const Entry& a, const Entry& b)
            {
                return a.name.compareIgnoreCase (b.name) < 0;
            });

        search.setTextToShowWhenEmpty ("Type to search for an instrument...", Theme::muted);
        search.setSelectAllWhenFocused (true);
        search.onTextChange = [this] { rebuildFilteredList(); };
        addAndMakeVisible (search);

        list.setModel (this);
        list.setRowHeight (32);
        list.setColour (juce::ListBox::backgroundColourId, Theme::panel);
        list.setOutlineThickness (1);
        addAndMakeVisible (list);

        loadButton.setButtonText ("Load selected");
        loadButton.onClick = [this] { loadSelection(); };
        addAndMakeVisible (loadButton);
        cancelButton.setButtonText ("Cancel");
        cancelButton.onClick = [this] { closeWindow(); };
        addAndMakeVisible (cancelButton);

        rebuildFilteredList();
        setSize (760, 560);
        search.grabKeyboardFocus();
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (14);
        search.setBounds (area.removeFromTop (38));
        area.removeFromTop (10);
        auto buttons = area.removeFromBottom (38);
        cancelButton.setBounds (buttons.removeFromRight (100));
        buttons.removeFromRight (8);
        loadButton.setBounds (buttons.removeFromRight (140));
        area.removeFromBottom (10);
        list.setBounds (area);
    }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height,
                           bool selected) override
    {
        if (row < 0 || row >= (int) filtered.size())
            return;
        if (selected)
            g.fillAll (Theme::accent.withAlpha (0.25f));
        else if ((row % 2) != 0)
            g.fillAll (Theme::panel.darker (0.12f));

        g.setColour (Theme::text);
        g.setFont (Theme::font (14.0f));
        g.drawText (filtered[(size_t) row].name,
                    juce::Rectangle<int> (10, 0, width - 20, height),
                    juce::Justification::centredLeft, true);
    }

    int getNumRows() override { return filtered.size(); }

    void selectedRowsChanged (int row) override
    {
        loadButton.setEnabled (row >= 0 && row < (int) filtered.size());
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (row >= 0 && row < (int) filtered.size())
        {
            list.selectRow (row);
            loadSelection();
        }
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::returnKey)
        {
            loadSelection();
            return true;
        }
        if (key == juce::KeyPress::escapeKey)
        {
            closeWindow();
            return true;
        }
        return false;
    }

private:
    struct Entry { juce::String name; int originalIndex = 0; };
    std::vector<Entry> entries, filtered;
    juce::TextEditor search;
    juce::ListBox list { "VST3 instruments", this };
    juce::TextButton loadButton, cancelButton;
    std::function<void (int)> chooseCallback;

    void rebuildFilteredList()
    {
        filtered.clear();
        const auto query = search.getText().trim();
        for (const auto& entry : entries)
            if (query.isEmpty() || entry.name.containsIgnoreCase (query))
                filtered.push_back (entry);
        list.updateContent();
        if (! filtered.empty())
            list.selectRow (0);
        else
            loadButton.setEnabled (false);
        list.repaint();
    }

    void loadSelection()
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= (int) filtered.size())
            return;
        const int index = filtered[(size_t) row].originalIndex;
        if (chooseCallback)
            chooseCallback (index);
        closeWindow();
    }

    void closeWindow()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);
    }
};
}

void TeachPlayerEditor::showVST3InstrumentList (const juce::StringArray& names)
{
    if (names.isEmpty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
            "VST3 instruments", "No cached VST3 instruments were found. Choose Rescan for new VST3 plug-ins after installing an instrument.");
        return;
    }

    juce::Component::SafePointer<TeachPlayerEditor> safeThis (this);
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Choose VST3 instrument";
    options.dialogBackgroundColour = Theme::panel;
    options.escapeKeyTriggersCloseButton = true;
    options.resizable = true;
    options.useNativeTitleBar = true;
    options.content.setOwned (new VST3InstrumentChooser (names,
        [safeThis] (int index)
        {
            if (safeThis != nullptr)
                safeThis->loadVST3InstrumentAt (index);
        }));
    options.launchAsync();
}

void TeachPlayerEditor::loadVST3InstrumentAt (int index)
{
    instrumentWindow.reset();
    instrumentButton.setButtonText ("Loading...");
    juce::Component::SafePointer<TeachPlayerEditor> safeThis (this);
    proc.loadVST3Instrument (index, [safeThis] (bool success, const juce::String& error)
    {
        if (safeThis == nullptr) return;
        if (! success)
        {
            safeThis->instrumentButton.setButtonText ("Load VST3");
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                "VST3 loading failed", error);
            return;
        }
        safeThis->instrumentButton.setButtonText (safeThis->proc.getLoadedInstrumentName().substring (0, 16));
        safeThis->showInstrumentEditor();
    });
}

void TeachPlayerEditor::showVST3Menu()
{
    juce::PopupMenu menu;
    const bool loaded = proc.getLoadedInstrumentName().isNotEmpty();
    const auto cachedNames = proc.getVST3InstrumentNames();
    menu.addItem (1, "Load cached VST3 instrument...", ! cachedNames.isEmpty());
    menu.addItem (2, "Rescan for new VST3 plug-ins...");
    menu.addItem (3, "Open instrument interface", loaded);
    menu.addItem (4, "Unload instrument", loaded);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&instrumentButton),
        [this] (int result)
        {
            if (result == 1)
            {
                showVST3InstrumentList (proc.getVST3InstrumentNames());
            }
            else if (result == 2)
            {
                instrumentButton.setButtonText ("Rescanning...");
                instrumentButton.setEnabled (false);
                juce::Component::SafePointer<TeachPlayerEditor> safeThis (this);
                proc.scanVST3InstrumentsAsync ([safeThis] (const juce::StringArray& names, const juce::String& diagnostic)
                {
                    if (safeThis == nullptr) return;
                    safeThis->instrumentButton.setEnabled (true);
                    safeThis->instrumentButton.setButtonText (
                        safeThis->proc.getLoadedInstrumentName().isNotEmpty()
                            ? safeThis->proc.getLoadedInstrumentName().substring (0, 16) : "Load VST3");
                    if (names.isEmpty())
                    {
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                            "VST3 rescan result", diagnostic + "\n\nNo selectable VST3 plug-ins were found. Your previous cache remains available only if the scan completed successfully.");
                        return;
                    }
                    safeThis->showVST3InstrumentList (names);
                },
                [safeThis] (const juce::String& status)
                {
                    if (safeThis == nullptr) return;
                    safeThis->instrumentButton.setButtonText (status.substring (0, 22));
                    safeThis->instrumentButton.setTooltip (status);
                });
            }
            else if (result == 3) showInstrumentEditor();
            else if (result == 4)
            {
                instrumentWindow.reset();
                proc.unloadVST3Instrument();
                instrumentButton.setButtonText ("Load VST3");
            }
        });
}

void TeachPlayerEditor::showInstrumentEditor()
{
    auto* editor = proc.createInstrumentEditor();
    if (editor == nullptr)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
            "VST3 instrument", "This instrument does not provide a custom interface.");
        return;
    }
    if (instrumentWindow == nullptr)
        instrumentWindow = std::make_unique<FloatingPanelWindow> (
            proc.getLoadedInstrumentName(), *editor,
            [this] { if (instrumentWindow != nullptr) instrumentWindow->setVisible (false); });
    instrumentWindow->setVisible (true);
    instrumentWindow->toFront (true);
}
