#pragma once

#include "../Controller.h"
#include "CurveEditor.h"
#include "HeaderLayout.h"
#include "PadPress.h"
#include "ToneBuilder.h"
#include "ToneHosts.h"
#include "Widgets.h"
#include "guitarrero/SongGrid.h"

/// The takes of a loop, dropped down from a pad of it as lanes, one per take,
/// each showing its playing across the pad. Tapping a lane plays that take
/// across the pad; tapping its number plays it across the whole loop.
class TakeLanes final : public juce::Component
{
public:
    explicit TakeLanes (Arranger& arrangerToUse);

    /// Shows the takes of a group across a stretch of it.
    void show (int group, guitarrero::BeatRange stretch);
    int group() const noexcept { return shownGroup; }

    /// How tall the lanes want to be for a number of takes, within a height.
    static int heightFor (int takes, int available);

    std::function<void()> onClose;
    std::function<void (const juce::String&)> onHint;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::Rectangle<int> laneArea (int take) const;

    Arranger& arranger;
    int shownGroup = -1;
    guitarrero::BeatRange stretch;
    juce::TextButton commitButton { "Commit" }, closeButton { "x" };
};

/// The song laid out as pads, one per bar or group of bars, coloured by
/// section the way GroupCtl paints the Launchpad. Tapping a pad plays from it. Held
/// still a moment and then dragged up or down (with a mouse, just dragged; on a
/// trackpad, panned with Option), it turns the guitar up or down across it, or across
/// the whole range when the pad lies in it; a finger dragged without the hold scrolls.
/// The reference take's waveform is drawn across the pads, and grows on them as it is
/// recorded. Held and let go, a pad of a loop that has takes drops them down from it,
/// to choose between.
class PadGrid final : public juce::Component
{
public:
    explicit PadGrid (Controller& controllerToUse);

    /// Lays the current song out again (after a song change or a zoom).
    void rebuild();

    /// Follows the playhead; call regularly.
    void tick();

    /// While on, two taps mark the ends of the range instead of seeking.
    void setSelectingRange (bool shouldSelect);
    bool isSelectingRange() const noexcept { return selectingRange; }
    std::function<void()> onRangeChosen;

    /// While on, the next pad tapped picks its whole section as the range.
    void setSelectingSection (bool shouldSelect);
    bool isSelectingSection() const noexcept { return selectingSection; }

    /// While on, a press on a pad shows where a copy of the range would start, and
    /// follows the finger: letting go copies it there, letting go off the pads does
    /// nothing. Cmd-dragging a pad of the range does the same, carrying the range
    /// by that pad. Either way it is decided only when the finger comes up.
    void setPickingCopy (bool shouldPick);
    bool isPickingCopy() const noexcept { return pickingCopy; }
    std::function<void (double startBeat)> onCopyTo;

    /// Lights up a stretch for a moment, to show something just happened to it.
    void flash (guitarrero::BeatRange range);

    /// A line to show the player, about what a gesture did or could do.
    std::function<void (const juce::String&)> onHint;

    /// Drops a pad's takes down from it, or puts them away.
    void openLanes (int pad);
    void closeLanes();

    void zoom (int direction);
    double barsPerPad() const noexcept { return barsEach; }
    const std::vector<guitarrero::Pad>& padList() const noexcept { return pads; }

    /// Where the first row of pads starts, down from the top: they sit in the middle when they leave room.
    float padsTop() const noexcept;

    /// Sizes the grid to the viewport it scrolls in: its width, and as tall as the rows
    /// need to be tapped, which zoomed in may be taller than the viewport.
    void fitToView();
    bool canZoom (int direction) const noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /// With Option, a two-finger pan up or down over a pad does what a drag does, and the
    /// level is kept once the fingers have been still for a moment; without it, it scrolls.
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void commitLevel();
    /// Draws a stretch of a waveform whose frame 0 is at originBeat.
    void drawWaveform (juce::Graphics&, const guitarrero::TakePeaks&, double originBeat,
                       juce::Rectangle<float> area, double startBeat, double endBeat, juce::Colour) const;

    juce::Rectangle<float> padBounds (int index) const;
    int padAtPoint (juce::Point<int> point) const;

    Controller& controller;
    std::vector<guitarrero::Pad> pads;
    std::vector<juce::String> toneLabels;  // per pad: the tones heard in it ("A", "A / B"), empty with no recorded switches

    /// Per pad: the guitar's volume across it, as (fraction of the pad, pedal position)
    /// corners of a line; empty where the guitar is at full throughout.
    std::vector<std::vector<juce::Point<float>>> volumeShapes;

    /// Per pad: whether a control of a tone is automated to move somewhere in it.
    std::vector<bool> movedPads;
    double barsEach = 1.0;
    bool zoomedByHand = false;
    std::string laidOutSong;

    std::vector<guitarrero::PadPlace> places;   // per pad, in columns
    int columns = 16, rows = 1;
    float padWidth = 0.0f, padHeight = 0.0f;   // of a column, a full-length pad

    bool selectingRange = false;
    bool selectingSection = false;
    int rangeAnchor = -1;
    double shiftAnchor = -1.0;      // the beat a Shift-click picks the range from: the last pad tapped

    // A copy of the range being placed: over which pad, and how far into the range it was grabbed.
    bool pickingCopy = false, copying = false;
    int copyOver = -1;
    double copyGrabbedAt = 0.0;
    guitarrero::BeatRange copyTarget() const;

    // A press on a pad: a tap, a level or the pad's takes, as PadPress tells them apart.
    int pressedPad = -1;
    ui::PadPress press;
    void endPress();
    TakeLanes lanes;
    int lanesPad = -1;
    bool settingLevel = false;
    guitarrero::BeatRange levelRange;
    float levelFrom = 1.0f, levelNow = 1.0f;   // pedal positions
    bool wheeling = false;                     // the level comes from a two-finger pan
    juce::uint32 lastWheelAt = 0;

    // What was last painted, to repaint only when something moved.
    int shownPlayingPad = -2, shownPendingPad = -2;
    guitarrero::BeatRange shownRange;
    bool shownLoopEnabled = false;
    int blink = 0;

    std::shared_ptr<const guitarrero::TakePeaks> peaks;    // the take's waveform, as last drawn
    std::uint32_t shownPeaksVersion = 0;
    bool shownRecording = false;

    // The pass of a loop being recorded, drawn over the loop's pads as it comes.
    std::shared_ptr<const guitarrero::TakePeaks> passPeaks;
    std::uint32_t shownPassVersion = 0;
    int shownPass = -1;

    guitarrero::BeatRange flashed;
    juce::uint32 flashedAt = 0;
    float flashLeft = 0.0f;
};

/// The mod strip: slide a finger along it as on a mod wheel to move the live
/// tone's mod control. An expression pedal moves the same control, and the
/// strip follows it.
class ModStrip final : public juce::Component
{
public:
    explicit ModStrip (Tones& tonesToUse) : tones (tonesToUse) {}

    /// Follows the live tone and whatever else moves its control; call regularly.
    void tick();

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent&) override;

private:
    Tones& tones;
    Tones::Mod shown;
};

/// The colours a range can be given: Bitwig's, as GroupCtl lights the Launchpad with
/// them, three rows of nine as Bitwig's own picker has them. The range's colour, when
/// it is all one, is marked.
class RangeColours final : public juce::Component
{
public:
    explicit RangeColours (const Arranger& arrangerToUse) : arranger (arrangerToUse) {}

    /// The size it wants with swatches of a height.
    static juce::Rectangle<int> sizeFor (int swatchHeight);

    /// Marks the range's colour again.
    void refresh();

    std::function<void (std::uint32_t colour)> onPick;

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::Rectangle<float> swatchBounds (int index) const;

    const Arranger& arranger;
    std::uint32_t shown = guitarrero::noColour;
};

/// A button drawn as an empty pad, with a sign on it: + adds bars to the song, - takes them away.
class TileButton final : public juce::Button
{
public:
    explicit TileButton (const juce::String& sign) : juce::Button (sign) {}
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

/// The screen to play from: the song as pads, transport, and the song's tones.
class PerformScreen final : public juce::Component, private juce::ChangeListener
{
public:
    PerformScreen (Controller& controllerToUse, std::function<void()> openMix);
    ~PerformScreen() override;

    /// Follows the playhead and the meters; called by the owner about 30 times a second.
    void tick();

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    /// Backspace or Delete silences the recorded guitar across the range.
    bool keyPressed (const juce::KeyPress&) override;
    void resized() override;

    /// Shows the range's lanes to draw on, with one in focus when given; with no range
    /// picked, the four bars around the playhead become the range.
    void drawLanes (const Arranger::Lane* lane = nullptr);

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    /// A tone dragged from one slot button to another: moved there, or with Cmd copied;
    /// dragged up off the buttons, taken out of the song.
    void slotDragged (int from, const juce::MouseEvent&);
    void slotDropped (int from);
    int slotButtonAt (juce::Point<float> point) const;
    void refresh();
    void setEditing (bool shouldEdit);
    void setDrawing (bool shouldDraw);
    juce::String statusLine() const;

    /// Shows a line in place of the status for a few seconds.
    void notify (const juce::String& message);
    void clearRange();
    void giveRangeTo (int slot);

    /// Held with a range picked: fades the guitar that way across it, or, if it
    /// already fades that way, puts it back at full.
    void fadeRange (Arranger::Fade fade);

    /// Asks, then settles the takes in a stretch as they sound.
    void commitTakes (guitarrero::BeatRange stretch);

    /// Copies the range onto the bars that start at a beat, asking first when loops
    /// with takes there would be committed.
    void copyRange (double startBeat);

    /// A pad's worth of bars added at the end of the song, or the last pad taken away.
    void addTile();
    void removeTile();

    Controller& controller;
    std::function<void()> showMix;

    PadGrid grid;
    juce::Viewport gridView;            // zoomed in, the pads scroll up and down
    ModStrip modStrip;
    SlotToneHost editedSlot;
    ToneBuilder editor;
    CurveEditor curves;
    Segmented modeSwitch { { "Practice", "Playback", "Live" } };
    LevelMeter inputMeter, outputMeter;
    juce::TextButton previousButton { "<" }, nextButton { ">" };
    juce::TextButton playButton { "Play" }, loopButton { "Loop" }, recordButton { "Rec" };
    juce::TextButton zoomOutButton { "-" }, zoomInButton { "+" };
    juce::TextButton sectionButton { "Section" };
    /// With the range on a whole section, its name, top left; tapped, it renames the section.
    juce::TextButton sectionNameButton;
    int selectedSection() const;
    HoldButton rangeButton;                     // tapped, picks a range; held, lets go of it
    juce::TextButton clearRangeButton { "Clear range" };   // with the colours, while a range is picked
    RangeColours rangeColours;
    TileButton addTileButton { "+" }, removeTileButton { "-" };
    juce::TextButton editButton { "Edit" }, mixButton { "Mix" };
    std::array<HoldButton, (size_t) guitarrero::ToneRack::numSlots> slotButtons;
    HoldButton fadeInButton, fadeOutButton;     // shown while a range is picked
    juce::TextButton commitButton { "Commit" }; // shown while the range has takes in it
    juce::TextButton copyButton { "Copy" };     // shown while a range is picked
    juce::TextButton curvesButton { "Curves" }; // shown while a range is picked

    bool editing = false, drawing = false;
    std::string shownTakesSong;
    int shownTakeCount = 0;
    juce::String shownStatus, notice;
    juce::uint32 noticeUntil = 0;

    int dragFrom = -1, dragOver = -1;
    bool dragCopy = false, dragRemove = false;
    juce::Point<float> dragAt;
    juce::Rectangle<int> headerArea;
};
