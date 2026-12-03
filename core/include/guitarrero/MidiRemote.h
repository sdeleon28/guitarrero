#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Session.h"

namespace guitarrero
{

/// What arrives over MIDI while the guitar plays: the band's rig launching songs with
/// notes, and the player's expression pedal moving the live tone's mod control.
///
/// programChange() and controller() are called on the MIDI thread: they read only what
/// the message thread prepared for them beforehand, touch no files and build nothing.
/// Everything else is called from the message thread.
class MidiRemote
{
public:
    explicit MidiRemote (Session& sessionToUse) noexcept : session (sessionToUse) {}

    // --- launching songs ---------------------------------------------------------------

    /// The songs of the setlist, ready to play, with the number each was given
    /// (0 for none) and its tempo, all in setlist order.
    struct LaunchList
    {
        std::vector<std::shared_ptr<const PreparedSong>> songs;
        std::vector<int> programs;
        std::vector<double> bpms;
    };

    void setLaunchList (std::shared_ptr<const LaunchList> list);

    /// The note that launches a song of the list: its own number, or its position;
    /// 0 when another song has claimed its position's number.
    int programFor (int indexInList) const;

    /// The channels listened to, bit 0 for channel 1; 0 for every channel.
    /// Channel 16 by default, kept apart from what mixers and pedals listen to.
    static constexpr std::uint32_t defaultChannels = 1u << 15;
    std::uint32_t channels() const noexcept { return channelMask.load(); }
    void setChannels (std::uint32_t mask) noexcept { channelMask.store (mask & 0xffffu); }

    /// How long after the launching note the band's first beat falls, in milliseconds.
    /// Negative when the note arrives after the beat: the song then starts that far in.
    double launchDelayMs() const noexcept { return launchDelay.load(); }
    void setLaunchDelayMs (double ms) noexcept;

    /// A note-on arrived: loads the song whose number is the note into the session and plays
    /// it, counting in for the launch delay. A note is an event, sent only when the master
    /// session's playhead crosses it, unlike a program change, which DAWs send again whenever
    /// playback starts. Note 0 launches nothing and stops nothing. Returns the song's place in
    /// the list, or -1 when nothing was launched. MIDI thread.
    int launch (int channel, int note);

    /// The last launching note received on any channel, whether it launched anything or not; -1 for none yet.
    int lastNote() const noexcept { return lastNoteNumber.load(); }

    /// The beat the last song launched started playing from: negative while it counts in.
    double lastLaunchBeat() const noexcept { return launchBeat.load(); }
    int lastChannel() const noexcept { return lastChannelNumber.load(); }

    // --- the mod control --------------------------------------------------------------

    /// Where a slot's mod control lives in its running chain.
    struct ModTarget
    {
        std::shared_ptr<Chain> chain;       // null for a slot without a mod control
        std::string key;
        int block = 0, param = 0;
        ModControl range;
    };
    using ModTargets = std::array<ModTarget, (size_t) ToneRack::numSlots>;

    /// The mod control of a tone playing through a chain; with no chain when the tone has
    /// none, or its chain has no such control.
    static ModTarget targetFor (const Tone* tone, std::shared_ptr<Chain> chain);

    void setModTargets (const ModTargets& targets);

    /// What a slot's mod control does right now.
    struct ModReading
    {
        bool available = false;
        std::string name;           // "Delay Mix"
        std::string reading;        // "32%"
        float position = 0.0f;      // 0 at the bottom of the strip, 1 at the top
    };

    ModReading mod (int slot) const;

    /// Moves a slot's mod control to a strip position. Heard at once, not written into the tone.
    void setModPosition (int slot, float position);

    /// A controller moved. The expression pedal moves the live slot's mod control. MIDI thread.
    void controller (int number, int value);

    int expressionController() const noexcept { return expressionCc.load(); }
    void setExpressionController (int number) noexcept;

    /// The last controller received and its value; -1 for none yet.
    int lastController() const noexcept { return lastCc.load(); }
    int lastControllerValue() const noexcept { return lastCcValue.load(); }

private:
    std::shared_ptr<const LaunchList> launchList() const;
    std::shared_ptr<const ModTargets> modTargets() const;

    Session& session;

    mutable std::mutex launchLock;
    std::shared_ptr<const LaunchList> launches;
    std::atomic<std::uint32_t> channelMask { defaultChannels };
    std::atomic<double> launchDelay { 0.0 }, launchBeat { 0.0 };
    std::atomic<int> lastNoteNumber { -1 }, lastChannelNumber { 0 };

    mutable std::mutex modLock;
    std::shared_ptr<const ModTargets> targets;
    std::atomic<int> expressionCc { 11 }, lastCc { -1 }, lastCcValue { 0 };
};

} // namespace guitarrero
