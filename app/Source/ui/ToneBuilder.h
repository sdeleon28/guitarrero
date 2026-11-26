#pragma once

#include "Widgets.h"
#include "guitarrero/Chain.h"
#include "guitarrero/Tone.h"

/// What a tone builder edits. The app implements it for a slot of the current
/// song and for a tone of the library; the plugin implements it for the tone
/// it holds. The builder itself knows nothing about songs, libraries or hosts.
class ToneHost
{
public:
    virtual ~ToneHost() = default;

    /// The tone being edited, or nullptr when there is none.
    virtual const guitarrero::Tone* tone() const = 0;

    /// Where a control stands right now ("blockId.paramId", or "blockId.on").
    virtual float value (const std::string& key) const = 0;

    /// The player moved a control or flipped a block's switch.
    virtual void setValue (const std::string& key, float value) = 0;

    /// Changes the chain itself: a block added, removed, moved or given another variant.
    virtual void edit (const std::function<void (guitarrero::Tone&)>& change) = 0;

    /// The chain that is playing the tone, for the builder to show what a block is
    /// doing to the guitar; nullptr when the tone is not being played.
    virtual std::shared_ptr<guitarrero::Chain> chain() const { return nullptr; }

    /// Whether a control is automated by the song, which the builder marks.
    virtual bool isAutomated (const std::string& /*key*/) const { return false; }

    /// Whether a control's lane can be drawn in a song from the builder, and drawing it.
    virtual bool canDrawInSong() const { return false; }
    virtual void drawInSong (const std::string& /*key*/) {}

    /// The one control of the tone that the mod strip and an expression pedal
    /// move. A host that has no use for it leaves these alone.
    virtual bool supportsMod() const { return false; }
    virtual void setMod (const guitarrero::ModControl& /*mod*/) {}

    /// Macro knobs a control can be assigned to (the plugin's host-automatable
    /// controls). None in the app.
    virtual int numMacros() const { return 0; }
    virtual int macroFor (const std::string& /*key*/) const { return -1; }
    virtual void assignMacro (const std::string& /*key*/, int /*macro*/) {}
};

/// The tone builder: a bird's-eye view of the chain, with every block as a tile
/// along the signal path. Drag a tile to move it, drag it off the chain to
/// remove it, drag a kind of block up from the palette to add one. Tap a tile
/// and the chain shrinks to a strip along the top, with that block's controls
/// underneath.
class ToneBuilder final : public juce::Component, private juce::Timer
{
public:
    explicit ToneBuilder (ToneHost& hostToUse);
    ~ToneBuilder() override;

    /// Call after the tone was swapped for another one or changed from outside.
    void refresh();

    /// Opens a block's controls, as tapping its tile does; an empty id closes them.
    void select (const std::string& blockId);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    class Panel;

    struct Tile
    {
        std::string blockId;
        juce::String name, detail;
        bool on = true;
        int row = 0;
        juce::Rectangle<float> bounds;
    };

    struct Chip
    {
        const guitarrero::BlockType* type = nullptr;
        juce::Rectangle<float> bounds;
    };

    void timerCallback() override;
    void layout();
    void chooseMod();
    juce::String describeMod() const;
    juce::String shapeOf (const guitarrero::Tone& tone) const;
    int tileAt (juce::Point<float> point) const;
    int chipAt (juce::Point<float> point) const;
    int insertionIndexAt (juce::Point<float> point) const;
    int rowAt (float y) const;
    bool isOffChain (juce::Point<float> point) const;
    void drawTile (juce::Graphics&, juce::Rectangle<float> bounds, const juce::String& name, const juce::String& detail,
                   bool on, bool selected, float alpha) const;

    ToneHost& host;
    std::vector<Tile> tiles;
    std::vector<Chip> chips;
    std::string selected;
    std::unique_ptr<Panel> panel;
    juce::TextButton modButton;
    juce::Rectangle<float> chainArea, paletteArea;
    int numRows = 1;
    juce::String shownShape;

    // A drag in progress: an existing tile being moved, or a new block coming from the palette.
    int draggedTile = -1;
    const guitarrero::BlockType* draggedType = nullptr;
    bool dragging = false;
    juce::Point<float> dragPosition;
};
