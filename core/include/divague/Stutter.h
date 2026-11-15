#pragma once

namespace divague
{

/// The length of one stutter step in beats for the stutter block's rate control:
/// quarter notes, eighths, eighth triplets, sixteenths, sixteenth triplets, thirty-seconds.
double stutterStepBeats (float rate) noexcept;

} // namespace divague
