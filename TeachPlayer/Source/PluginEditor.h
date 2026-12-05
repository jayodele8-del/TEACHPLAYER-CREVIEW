#pragma once
#include "PluginProcessor.h"
#include "Theme.h"
#include "IconButton.h"
#include "ChordDisplay.h"
#include "NotationView.h"
#include "NoteNameStrip.h"
#include "ColourPopup.h"
#include "AudioBpmDetector.h"
#include <vector>

class PianoPanelComponent : public juce::Component
{
public:
    PianoPanelComponent (juce::MidiKeyboardComponent& k, NoteNameStrip& n) : keyboard (k), names (n)
    {
        // These controls are owned by the editor but must be children of this
        // panel so they remain visible both docked and in the floating window.
        addAndMakeVisible (names);
        addAndMakeVisible (keyboard);
    }
    void resized() override
    {
        auto area = getLocalBounds();
        names.setBounds (area.removeFromTop (32));
        keyboard.setBounds (area);
        keyboard.setKeyWidth ((float) getWidth() / 52.0f);
        keyboard.setLowestVisibleKey (21);
    }
private:
    juce::MidiKeyboardComponent& keyboard;
    NoteNameStrip& names;
};

class AudioPlayheadView : public juce::Component
{
public:
    std::function<void (double)> onSeek;
    std::function<void (double, double)> onLoopSelected;
    void setLoopRegion (double start, double end) { loopStart = start; loopEnd = end; hasLoop = end > start; repaint(); }
    void setDuration (double value) { duration = juce::jmax (0.0, value); repaint(); }
    void setPlayhead (double value) { playhead = juce::jlimit (0.0, duration, value); repaint(); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    double duration = 0.0, playhead = 0.0, loopStart = 0.0, loopEnd = 0.0, dragStart = 0.0, dragEnd = 0.0;
    bool dragging = false, hasLoop = false;
};

class MetronomePanel final : public juce::Component, private juce::Timer
{
public:
    explicit MetronomePanel (TeachPlayerProcessor&);
    ~MetronomePanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void applySettings();

    TeachPlayerProcessor& processor;
    juce::Slider tempoSlider;
    juce::ComboBox meterBox, subdivisionBox;
    juce::TextButton startStopButton { "Start" }, tapButton { "Tap Tempo" };
    juce::Label tempoLabel, meterLabel, subdivisionLabel;
    double lastTapTimeMs = 0.0;
    std::vector<double> tapIntervals;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MetronomePanel)
};

class TeachPlayerEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit TeachPlayerEditor (TeachPlayerProcessor&);
    ~TeachPlayerEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void openFile();
    void openAudioFile();
    void loadSoundFont();
    void detectAudioTempo();
    void showDetectedTempo (const AudioBpmDetector::Result&);
    void showView (bool showScore);
    void applyHighlight();
    void applyNameMode();
    void toggleFloatingPanel (int panel);
    void restoreFloatingPanel (int panel);
    void showVST3Menu();
    void showVST3InstrumentList (const juce::StringArray& names);
    void loadVST3InstrumentAt (int index);
    void showInstrumentEditor();
    void showMetronomePanel();

    TeachLookAndFeel laf;           // declared first so it is destroyed last
    TeachPlayerProcessor& proc;

    juce::TextButton audioPlayButton { "Play" }, audioStopButton { "Stop" }, audioBackButton { "-5s" }, audioForwardButton { "+5s" }, audioLoopButton { "Loop" }, audioClearLoopButton { "Clear" };
    juce::Slider audioVolumeSlider;
    juce::Label audioVolumeLabel;
    AudioPlayheadView audioPlayhead;
    juce::Label audioTimeLabel;
    juce::TextButton openButton { "Open MIDI" }, loopButton { "LOOP" }, clearLoopButton { "Clear loop" },
                     zoomInButton { "+" }, zoomOutButton { "-" },
                     speed50 { "50%" }, speed75 { "75%" }, speed100 { "100%" },
                     namesButton { "Names" },
                     clearPlayedButton { "Clear played" }, bpmButton { "Detect BPM" }, recordButton { "Record MIDI" }, exportButton { "Export MIDI" }, audioButton { "Open Audio" };
    SwatchButton colourButton;
    IconButton playButton { IconButton::Play }, stopButton { IconButton::Stop };
    juce::Slider speedSlider;
    juce::ComboBox onboardSoundBox;
    juce::Label titleLabel, fileLabel, posLabel, bpmLabel, speedCaption, zoomCaption, colourCaption, midiLabel;
    ChordDisplay chordDisplay;
    juce::TextButton metronomeButton { "Metronome" };
    juce::TextButton floatPianoButton { "Float piano" }, floatScoreButton { "Float stave" }, floatChordButton { "Float chords" },
                     instrumentButton { "Load VST3" }, soundFontButton { "Load SF2" };
    class FloatingPanelWindow;
    std::unique_ptr<FloatingPanelWindow> pianoWindow, scoreWindow, chordWindow, instrumentWindow, metronomeWindow;
    std::unique_ptr<MetronomePanel> metronomePanel;
    NotationView score, liveScore;
    juce::TabbedComponent notationTabs { juce::TabbedButtonBar::TabsAtTop };
    juce::MidiKeyboardComponent keyboard;
    NoteNameStrip nameStrip;
    PianoPanelComponent pianoPanel;
    std::unique_ptr<juce::FileChooser> chooser, exportChooser, audioChooser, soundFontChooser;
    juce::File loadedAudioFile;
    ChordAnalyzer::Result lastResult;
    juce::String lastNotes;
    std::set<int> pausedFileKeys;
    juce::uint32 appliedHighlight = 0;
    int appliedNameMode = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TeachPlayerEditor)
};
