#pragma once

// The kinds of block that exist. Each is defined in its own file in this folder.

#include "divague/Block.h"

namespace divague::blocks
{
    const BlockType& gate();
    const BlockType& compressor();
    const BlockType& boost();
    const BlockType& amp();
    const BlockType& cabinet();
    const BlockType& graphicEqualiser();
    const BlockType& equaliser();       // retired: the three-move EQ that tones made before the graphic one have
    const BlockType& stutter();
    const BlockType& delay();
    const BlockType& reverb();
    const BlockType& volume();
}
