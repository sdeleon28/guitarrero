#pragma once

#include <cmath>
#include <cstdint>

namespace ui
{

/// What a press on a pad turns into as it goes on. With a mouse, dragged up or down it
/// sets the guitar's level at once. With a finger, a drag scrolls the pads instead, so
/// the level waits for the finger to be held still a moment first: then the pad is armed,
/// and dragging up or down past a little more than a wobble sets the level. Held and let
/// go without that drag, it shows the pad's takes; let go before the hold, it is a tap.
class PadPress
{
public:
    enum class State { idle, pressing, moved, armed, levelling };
    enum class Outcome { none, tap, takes, level };

    static constexpr std::uint32_t holdMilliseconds = 400;
    static constexpr float wobble = 8.0f;       // pixels a still finger may still drift
    static constexpr float deadZone = 14.0f;    // pixels up or down, once armed, before the level moves

    void begin (std::uint32_t now, bool byTouch)
    {
        state = State::pressing;
        touch = byTouch;
        pressedAt = now;
        travel = 0.0f;
    }

    /// Called as time passes; true just as the hold arms the pad.
    bool tick (std::uint32_t now)
    {
        if (state != State::pressing || now - pressedAt < holdMilliseconds)
            return false;
        state = State::armed;
        return true;
    }

    /// The press has moved this far from where it went down; true while it sets the level.
    bool drag (float dx, float dy)
    {
        const bool beyondWobble = std::abs (dx) > wobble || std::abs (dy) > wobble;
        const bool upOrDown = std::abs (dy) >= std::abs (dx);

        switch (state)
        {
            case State::pressing:
                if (! touch && std::abs (dy) > wobble && upOrDown)
                {
                    state = State::levelling;
                    zeroAt = 0.0f;
                }
                else if (beyondWobble)
                {
                    state = State::moved;    // a finger scrolling, or a mouse going sideways
                }
                break;

            case State::armed:
                if (std::abs (dy) > deadZone && upOrDown)
                {
                    state = State::levelling;
                    zeroAt = dy > 0.0f ? deadZone : -deadZone;
                }
                break;

            case State::moved:
                if (! touch && std::abs (dy) > wobble && upOrDown)
                {
                    state = State::levelling;
                    zeroAt = 0.0f;
                }
                break;

            case State::idle:
            case State::levelling:
                break;
        }

        if (state == State::levelling)
            travel = dy - zeroAt;
        return state == State::levelling;
    }

    /// Pixels moved up or down since the level started following; down is positive.
    float levelTravel() const noexcept { return travel; }

    Outcome end()
    {
        const auto was = state;
        state = State::idle;
        switch (was)
        {
            case State::pressing:  return Outcome::tap;
            case State::armed:     return Outcome::takes;
            case State::levelling: return Outcome::level;
            case State::idle:
            case State::moved:     break;
        }
        return Outcome::none;
    }

    void cancel() noexcept { state = State::idle; }

    State current() const noexcept { return state; }
    bool isArmed() const noexcept { return state == State::armed || state == State::levelling; }
    bool isLevelling() const noexcept { return state == State::levelling; }

private:
    State state = State::idle;
    bool touch = false;
    std::uint32_t pressedAt = 0;
    float zeroAt = 0.0f, travel = 0.0f;
};

}
