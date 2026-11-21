#pragma once

#include <cstdint>

namespace guitarrero::lfo
{

/// The shapes an LFO moves in. Each starts its cycle at rest, where the controls it moves
/// stand where they are set, except Ramp down, which starts with them pushed furthest.
enum Shape
{
    sine = 0,
    triangle,
    square,
    rampUp,
    rampDown,
    random,         // a new place each cycle, jumped to
    drift,          // a new place each cycle, glided to
    numShapes
};

const char* shapeName (int shape) noexcept;

/// How far the LFO pushes, 0..1, at a point of its cycles: the whole part counts the
/// cycles (which the random shapes take a new place from), the fraction is how far into one.
float wave (int shape, double cycles) noexcept;

/// A wave the player draws: this many points spread evenly over a cycle, each 0..1,
/// joined by straight lines and coming back round to the first.
constexpr int numPoints = 16;
float drawnWave (const float* points, double cycles) noexcept;

/// Where a drawn wave's points start: a sine, as an LFO starts.
float defaultPoint (int point) noexcept;

/// The note lengths an LFO's cycle can be tied to, in beats; 0 for the first, Free, where
/// the cycle runs at a rate in Hz instead.
constexpr int numLengths = 10;
const char* lengthName (int length) noexcept;
double lengthBeats (int length) noexcept;

/// An LFO's free rate in Hz for its Rate control, 0.05 to 20.
float rateHz (float value) noexcept;

} // namespace guitarrero::lfo
