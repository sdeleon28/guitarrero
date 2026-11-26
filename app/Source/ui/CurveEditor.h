#pragma once

#include "../Controller.h"
#include "Widgets.h"

/// Draws the song's automation across the range, which fills its width: a phrase of
/// four or eight bars at a time, at a resolution a finger can work with. One lane is
/// in focus, the control of a slot's tone or the guitar's volume, and the chips along
/// the top pick it. Draw sweeps a value across the cells of the grid, Line draws a
/// straight line, Points moves the points one by one and a segment between two of
/// them up or down. Each gesture is one undo step, and the song plays it at once.
class CurveEditor final : public juce::Component
{
public:
    explicit CurveEditor (Controller& controllerToUse);

    /// Takes up the current range, song and lanes again.
    void refresh();

    /// Puts a lane in focus.
    void focus (const Controller::Lane& lane);
    const Controller::Lane& focusedLane() const noexcept { return lane; }

    /// Follows the playhead; call regularly while shown.
    void tick();

    std::function<void()> onDone;
    std::function<void (const juce::String&)> onHint;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /// The grids a lane can be drawn on, in beats; 0 is none.
    struct GridChoice { const char* name; double beats; };
    static const std::vector<GridChoice>& gridChoices();

private:
    enum class Tool { draw = 0, line, points };
    enum class Gesture { none, stroke, line, point, segment };

    void rebuildChips();
    void chooseLaneToAdd();
    void chooseGrid();
    void chooseShape();
    void applyShape (int shape);

    /// The grid in use, in beats: the one chosen, or the finest whose cells a finger can tell apart.
    double grid() const;
    juce::String gridName() const;

    juce::String chipName (const Controller::Lane& shown) const;
    juce::Colour laneColour (const Controller::Lane& shown) const;

    // Where things are: the beats shown and the value range, mapped onto the lane area.
    double viewEnd() const noexcept;
    float xOf (double beat) const noexcept;
    double beatAt (float x) const noexcept;
    float yOf (float value, juce::Rectangle<float> area) const noexcept;
    float valueAt (float y) const noexcept;
    double snapped (double beat) const noexcept;
    float shaped (float value) const noexcept;          // to the nearest choice of a stepped lane

    /// The lane as drawn from its points: (beat, value) corners from one side of the view to the other.
    juce::Path curvePath (const std::vector<guitarrero::AutomationPoint>& points, float base, bool stepped,
                          juce::Rectangle<float> area) const;
    void paintStrip (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintToneBand (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintLane (juce::Graphics&) const;
    void paintMiniLanes (juce::Graphics&) const;

    int pointNear (juce::Point<float> where) const;
    void audition (float value);
    void endAudition();

    Controller& controller;
    Controller::Lane lane;
    std::vector<Controller::Lane> shownLanes;           // the chips, in order
    guitarrero::BeatRange range;
    Tool tool = Tool::draw;

    juce::Viewport chipView;
    juce::Component chipHolder;
    juce::OwnedArray<juce::TextButton> chips;
    juce::TextButton addButton { "+" }, gridButton, shapeButton { "Shape" }, doneButton { "Done" };
    Segmented tools { { "Draw", "Line", "Points" } };

    juce::Rectangle<float> stripArea, laneArea, bandArea;
    std::vector<std::pair<Controller::Lane, juce::Rectangle<float>>> miniLanes;

    // A gesture in progress, drawn in place of the lane until the finger comes up.
    Gesture gesture = Gesture::none;
    std::vector<guitarrero::AutomationPoint> stroke, working, preview;
    bool previewing = false;
    int heldPoint = -1;
    float segmentFrom = 0.0f;
    guitarrero::AutomationPoint lineFrom, lineTo;
    juce::Point<float> finger;
    float fingerValue = 0.0f;
    bool moved = false;

    // While stopped, the control follows the finger so it can be heard, and goes back after.
    bool auditioning = false;
    float auditionWas = 0.0f;

    double shownPlayhead = -1.0;
};
