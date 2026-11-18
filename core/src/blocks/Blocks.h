#pragma once

// The kinds of block that exist. Each is defined in its own file in this folder.

#include <map>
#include <string>

#include "guitarrero/Block.h"

namespace guitarrero::blocks
{
    const BlockType& gate();
    const BlockType& transpose();
    const BlockType& compressor();
    const BlockType& soften();
    const BlockType& wah();
    const BlockType& boost();
    const BlockType& amp();
    const BlockType& cabinet();
    const BlockType& graphicEqualiser();
    const BlockType& equaliser();       // retired: the three-move EQ that tones made before the graphic one have
    const BlockType& downtuner();       // retired: an octave down, before Transpose could be set in semitones
    const BlockType& uptuner();         // retired: an octave up, likewise
    const BlockType& stutter();
    const BlockType& chorus();
    const BlockType& delay();
    const BlockType& reverb();
    const BlockType& volume();
    const BlockType& lfo();
    const BlockType& filter();
    const BlockType& phaser();
    const BlockType& pan();

    /// The graphic EQ's settings whose curve comes closest to that of the EQ before it
    /// with the given settings (controls left out being at their defaults).
    std::map<std::string, float> graphicEqMatching (const std::map<std::string, float>& oldEqParams);

    /// The graphic EQ's fader nearest to where the old EQ's mid control sat, as a control id.
    std::string graphicEqFaderNearMid (const std::map<std::string, float>& oldEqParams);

    /// The settings of the gate's closing level, hold, release and depth at which it does
    /// what it did before they could be set, for tones saved without them.
    std::map<std::string, float> gateTimingsOfOld();
}
