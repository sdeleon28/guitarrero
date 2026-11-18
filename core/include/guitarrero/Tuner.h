#pragma once

#include <atomic>
#include <vector>

namespace guitarrero
{

/// Works out which note the guitar is playing.
///
/// The audio thread pushes the input as it arrives; a control thread asks for a
/// reading whenever it wants to refresh the display. The analysis runs on the
/// asking thread, so it costs the audio thread nothing but a copy.
class Tuner
{
public:
    struct Reading
    {
        bool valid = false;        // false when there is no clear note
        double frequency = 0.0;    // Hz
        int midiNote = 0;          // the nearest note
        double cents = 0.0;        // how far from it, -50..+50
        const char* name = "";     // "E", "F#", ...
        int octave = 0;            // scientific pitch: the guitar's low E is E2
    };

    /// Not real-time safe. Call before the audio starts and when the device changes.
    void prepare (double sampleRate);

    /// The pitch of A above middle C, 440 Hz unless the band tunes otherwise.
    void setReference (double a4Hz) noexcept { reference.store (a4Hz, std::memory_order_relaxed); }
    double getReference() const noexcept { return reference.load (std::memory_order_relaxed); }

    /// Feeds the tuner. Real-time safe; audio thread only.
    void push (const float* input, int numSamples) noexcept;

    /// Analyses the most recent audio. Control thread only.
    Reading read();

    /// The note a frequency is nearest to, against a reference A.
    static Reading describe (double frequency, double a4Hz) noexcept;

private:
    static constexpr int decimation = 2;       // analysis runs at half the device rate
    static constexpr int windowSize = 4096;    // analysed samples, after decimation: several periods of a bass's low B
    static constexpr int ringSize = 16384;     // must exceed the window with room to spare

    std::atomic<double> reference { 440.0 };
    double analysisRate = 24000.0;

    // Written by the audio thread
    std::vector<float> ring;
    std::atomic<int> writeIndex { 0 };
    float decimateSum = 0.0f;
    int decimateCount = 0;

    // Used by the reading thread
    std::vector<float> window, difference;
};

} // namespace guitarrero
