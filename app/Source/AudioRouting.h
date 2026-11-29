#pragma once

#include <string>
#include <vector>

/// iOS audio session routing: which hardware port the app records from.
/// JUCE exposes a single "iOS Audio" device, so port selection has to go through AVAudioSession.
namespace routing
{
    struct Input
    {
        std::string id, name;
        int channels = 0;      // 0 when iOS does not report it (ports that are not currently routed)
        bool selected = false; // part of the current route
        bool builtIn = false;  // the phone's own microphone
        bool external = false; // USB or other wired interface
    };

    std::vector<Input> availableInputs();

    /// Asks iOS to route input from the given port. Returns an empty string on success.
    std::string selectInput (const std::string& id);

    /// "input port > output port" for the current route.
    std::string describeRoute();

    /// Keeps Bluetooth headphones and car stereos playing in full quality (A2DP). JUCE lets
    /// them in as a headset too (HFP), and iOS then plays through them as a phone call does:
    /// mono and narrowband, like AM radio. Their microphone is no use to a guitar rig, so
    /// that is no longer allowed. Call once, before the audio device opens.
    void keepBluetoothInFullQuality();
}
