#pragma once

#include <juce_graphics/juce_graphics.h>

namespace ui
{
    /// What the play screen's header has to show, besides what is always there.
    struct HeaderNeeds
    {
        int cornerWidth = 0;          // kept clear on the right for the save and mute buttons
        int controlHeight = 34;
        bool section = false;         // Section, beside Range (on a phone)
        bool rangeTools = false;      // Copy and Curves, while a range is picked
        bool drawing = false;         // drawing curves: the zoom steps aside
        int sectionNameWidth = 0;     // the picked section's name, 0 when none is picked
    };

    /// Where each of the header's controls goes; an empty rectangle is a control left out.
    struct HeaderLayout
    {
        juce::Rectangle<int> previous, next, zoomOut, zoomIn, section, range, copy, curves, sectionName;
        juce::Rectangle<int> mode, inputMeter, outputMeter;
        juce::Rectangle<int> title;   // the title and the status
        int height = 0;               // how much of the top the header takes
    };

    /// Lays out the play screen's header across the top of `area`. Wide, it is one row:
    /// previous and next, the title, the range's buttons, the zoom, the modes and the meters.
    /// Short of room, the title takes a line of its own below. Shorter still, previous and
    /// next and the modes go down to that line with the title, so nothing is left out.
    /// Which of these it is depends on the room alone, not on what is showing, so the pads
    /// below stay put when a range is picked or let go of.
    inline HeaderLayout layoutHeader (juce::Rectangle<int> area, const HeaderNeeds& needs)
    {
        constexpr int rowHeight = 52, gap = 12, near = 4;
        constexpr int stepWidth = 38, zoomWidth = 34, rangeWidth = 70, sectionWidth = 70;
        constexpr int copyWidth = 64, curvesWidth = 76, modeWidth = 234, metersWidth = 56;
        constexpr int narrowestTitle = 240, titleLine = 26;
        const int h = needs.controlHeight;

        HeaderLayout out;
        const int originY = area.getY();
        auto top = area.removeFromTop (rowHeight);

        top.removeFromRight (needs.cornerWidth);
        auto meters = top.removeFromRight (metersWidth).withHeight (h).reduced (0, 9);
        out.inputMeter = meters.removeFromTop (6);
        out.outputMeter = meters.removeFromBottom (6);
        top.removeFromRight (gap);

        // The most the row ever holds, with a range picked.
        constexpr int steps = stepWidth + near + stepWidth + gap;
        constexpr int zoom = zoomWidth + near + zoomWidth + gap;
        const int rangeMost = rangeWidth + gap + (needs.section ? sectionWidth + near : 0) + copyWidth + near + curvesWidth + near;
        const bool downstairs = top.getWidth() < modeWidth + gap + steps + rangeMost + zoom;
        const bool titleBelow = downstairs || top.getWidth() < modeWidth + gap + steps + rangeMost + zoom + narrowestTitle;

        juce::Rectangle<int> below;
        if (titleBelow)
            below = area.removeFromTop (downstairs ? h : titleLine);

        auto stepsRow = downstairs ? &below : &top;
        out.previous = stepsRow->removeFromLeft (stepWidth).withHeight (h);
        stepsRow->removeFromLeft (near);
        out.next = stepsRow->removeFromLeft (stepWidth).withHeight (h);
        stepsRow->removeFromLeft (gap);

        auto modesRow = downstairs ? &below : &top;
        out.mode = modesRow->removeFromRight (modeWidth).withHeight (h);
        modesRow->removeFromRight (gap);

        // Short of room for both, the zoom steps aside for the range's buttons.
        const int rangeNow = rangeWidth + gap + (needs.section ? sectionWidth + near : 0)
                           + (needs.rangeTools ? copyWidth + near + curvesWidth + near : 0);
        if (! needs.drawing && top.getWidth() - rangeNow >= zoom)
        {
            out.zoomIn = top.removeFromRight (zoomWidth).withHeight (h);
            top.removeFromRight (near);
            out.zoomOut = top.removeFromRight (zoomWidth).withHeight (h);
            top.removeFromRight (gap);
        }
        if (needs.rangeTools)
        {
            out.curves = top.removeFromRight (curvesWidth).withHeight (h);
            top.removeFromRight (near);
            out.copy = top.removeFromRight (copyWidth).withHeight (h);
            top.removeFromRight (near);
        }
        out.range = top.removeFromRight (rangeWidth).withHeight (h);
        if (needs.section)
        {
            top.removeFromRight (near);
            out.section = top.removeFromRight (sectionWidth).withHeight (h);
        }
        top.removeFromRight (gap);

        if (needs.sectionNameWidth > 0)
        {
            out.sectionName = top.removeFromLeft (juce::jmin (needs.sectionNameWidth, top.getWidth())).withHeight (h);
            top.removeFromLeft (8);
        }

        out.title = titleBelow ? (downstairs ? below : below.withTrimmedLeft (4)) : top;
        out.height = area.getY() - originY;
        return out;
    }
}
