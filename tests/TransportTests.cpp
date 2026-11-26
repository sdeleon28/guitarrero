#include "TestFramework.h"

#include <atomic>
#include <thread>
#include <vector>

#include "guitarrero/CommandQueue.h"
#include "guitarrero/Transport.h"

using namespace guitarrero;

namespace
{
    // 120 bpm at 48 kHz: a beat is 24000 samples and a 4/4 bar is 96000.
    constexpr double sampleRate = 48000.0;
    constexpr int beat = 24000;
    constexpr int bar = 4 * beat;

    /// Runs one audio block the way the engine does and returns its spans.
    std::vector<Transport::Span> block (Transport& transport, int numSamples)
    {
        std::vector<Transport::Span> spans;
        transport.beginBlock();
        int remaining = numSamples;
        while (remaining > 0)
        {
            const auto span = transport.advance (remaining);
            REQUIRE (span.numSamples > 0);
            REQUIRE (span.numSamples <= remaining);
            spans.push_back (span);
            remaining -= span.numSamples;
        }
        return spans;
    }

    /// A transport loaded with a 16 bar song at 120 bpm.
    void load (Transport& transport, double lengthBeats = 64.0)
    {
        transport.prepare (sampleRate);
        transport.setSong (120.0, 4.0, lengthBeats);
        block (transport, 64);
    }
}

TEST_CASE ("Transport: nothing plays until asked")
{
    Transport transport;
    load (transport);

    const auto spans = block (transport, 512);
    REQUIRE (spans.size() == 1);
    CHECK (! spans[0].playing);
    CHECK (spans[0].numSamples == 512);
    CHECK (! transport.isPlaying());
    CHECK_NEAR (transport.position(), 0.0, 1e-9);
}

TEST_CASE ("Transport: with no song the tempo is 90 bpm")
{
    Transport transport;
    transport.prepare (48000.0);
    transport.beginBlock();
    CHECK_NEAR (transport.bpm(), 90.0, 1e-9);
    CHECK_NEAR (transport.audioBeatsPerSample(), 90.0 / (60.0 * 48000.0), 1e-15);
}

TEST_CASE ("Transport: the playhead moves at the song's tempo")
{
    Transport transport;
    load (transport);
    transport.play (0.0);

    const auto first = block (transport, 512);
    REQUIRE (first.size() == 1);
    CHECK (first[0].playing);
    CHECK_NEAR (first[0].startBeat, 0.0, 1e-12);
    CHECK_NEAR (first[0].beatsPerSample, 1.0 / beat, 1e-15);
    CHECK (transport.isPlaying());

    for (int done = 512; done < 48000; done += 512)
        block (transport, std::min (512, 48000 - done));

    // One second at 120 bpm is two beats.
    CHECK_NEAR (transport.position(), 2.0, 1e-6);
    CHECK_NEAR (transport.bpm(), 120.0, 1e-9);
}

TEST_CASE ("Transport: a tempo with decimals keeps the playhead on the grid through a whole song")
{
    // 95.5 bpm at 44.1 kHz: a beat is no whole number of samples.
    Transport transport;
    transport.prepare (44100.0);
    transport.setSong (95.5, 4.0, 212.0);
    block (transport, 64);
    transport.play (0.0);

    const int total = 120 * 44100;
    for (int done = 0; done < total; done += 512)
        block (transport, std::min (512, total - done));

    // Two minutes in, the playhead is on beat 191 to within a hundredth of a sample.
    CHECK_NEAR (transport.position(), 191.0, 1e-7);
    CHECK_NEAR (transport.bpm(), 95.5, 1e-9);
}

TEST_CASE ("Transport: spans always add up to the block, whatever its size")
{
    Transport transport;
    load (transport, 8.0);
    transport.setLoop ({ 2.0, 3.0 });
    transport.setLoopEnabled (true);
    transport.play (0.0);

    long total = 0;
    for (int size : { 1, 7, 64, 333, 4096, 48000, 100000, 3 })
    {
        long sum = 0;
        for (const auto& span : block (transport, size))
            sum += span.numSamples;
        CHECK (sum == size);
        total += sum;
    }
    CHECK (total > 0);
}

TEST_CASE ("Transport: consecutive spans line up unless marked as a jump")
{
    Transport transport;
    load (transport);
    transport.play (0.0);

    double expected = 0.0;
    for (int i = 0; i < 200; ++i)
        for (const auto& span : block (transport, 257))
        {
            CHECK (span.playing);
            if (i > 0)
                CHECK (! span.discontinuity);
            CHECK_NEAR (span.startBeat, expected, 1e-7);
            expected = span.startBeat + span.numSamples * span.beatsPerSample;
        }
}

TEST_CASE ("Transport: seeking while stopped moves the playhead at once")
{
    Transport transport;
    load (transport);
    transport.seek (10.0);

    const auto spans = block (transport, 64);
    CHECK (! spans[0].playing);
    CHECK (spans[0].discontinuity);
    CHECK_NEAR (spans[0].startBeat, 10.0, 1e-9);
    CHECK_NEAR (transport.position(), 10.0, 1e-9);
    CHECK (! transport.hasPendingSeek());

    // The jump is only reported once.
    CHECK (! block (transport, 64)[0].discontinuity);
}

TEST_CASE ("Transport: seeking while playing waits for the next bar line")
{
    Transport transport;
    load (transport);
    transport.play (0.0);
    block (transport, beat); // one beat into bar 1

    transport.seek (32.0);
    const auto spans = block (transport, bar);

    // Three more beats of bar 1, then the jump, then one beat of the target.
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].numSamples == 3 * beat);
    CHECK (! spans[0].discontinuity);
    CHECK_NEAR (spans[0].startBeat, 1.0, 1e-9);
    CHECK (spans[1].discontinuity);
    CHECK_NEAR (spans[1].startBeat, 32.0, 1e-9);
    CHECK (spans[1].numSamples == beat);
    CHECK_NEAR (transport.position(), 33.0, 1e-6);
    CHECK (! transport.hasPendingSeek());
}

TEST_CASE ("Transport: a waiting seek is visible and a newer one replaces it")
{
    Transport transport;
    load (transport);
    transport.play (0.0);
    block (transport, beat);

    transport.seek (32.0);
    block (transport, beat);
    CHECK (transport.hasPendingSeek());
    CHECK_NEAR (transport.pendingSeek(), 32.0, 1e-9);

    transport.seek (48.0);
    block (transport, beat);
    CHECK_NEAR (transport.pendingSeek(), 48.0, 1e-9);

    const auto spans = block (transport, 2 * beat);
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].numSamples == beat); // still jumps at the first bar line
    CHECK_NEAR (spans[1].startBeat, 48.0, 1e-9);
}

TEST_CASE ("Transport: a seek on the bar line waits a whole bar")
{
    Transport transport;
    load (transport);
    transport.play (4.0);
    transport.seek (40.0);

    const auto spans = block (transport, bar + 10);
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].numSamples == bar);
    CHECK_NEAR (spans[1].startBeat, 40.0, 1e-9);
}

TEST_CASE ("Transport: seeks are kept inside the song")
{
    Transport transport;
    load (transport);

    transport.seek (-5.0);
    block (transport, 64);
    CHECK_NEAR (transport.position(), 0.0, 1e-9);

    transport.seek (1000.0);
    block (transport, 64);
    CHECK_NEAR (transport.position(), 64.0, 1e-9);
}

TEST_CASE ("Transport: stopping keeps the playhead and play resumes from it")
{
    Transport transport;
    load (transport);
    transport.play (8.0);
    block (transport, beat);
    transport.stop();
    block (transport, beat);

    CHECK (! transport.isPlaying());
    CHECK_NEAR (transport.position(), 9.0, 1e-6);

    transport.play();
    const auto spans = block (transport, beat);
    CHECK (spans[0].playing);
    CHECK_NEAR (spans[0].startBeat, 9.0, 1e-6);
}

TEST_CASE ("Transport: stopping cancels a waiting seek")
{
    Transport transport;
    load (transport);
    transport.play (0.0);
    block (transport, beat);
    transport.seek (32.0);
    block (transport, 64);
    transport.stop();
    block (transport, 64);
    CHECK (! transport.hasPendingSeek());

    transport.play();
    block (transport, bar);
    CHECK (transport.position() < 8.0);
}

TEST_CASE ("Transport: the loop returns to its start when its end is reached")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 8.0, 12.0 });
    transport.setLoopEnabled (true);
    transport.play (8.0);

    const auto spans = block (transport, bar + beat);
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].numSamples == bar);
    CHECK (spans[1].discontinuity);
    CHECK_NEAR (spans[1].startBeat, 8.0, 1e-9);
    CHECK_NEAR (transport.position(), 9.0, 1e-6);
    CHECK (transport.isLoopEnabled());
    CHECK_NEAR (transport.loop().start, 8.0, 1e-9);
    CHECK_NEAR (transport.loop().end, 12.0, 1e-9);
}

TEST_CASE ("Transport: playing into a loop from before it also wraps")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 8.0, 12.0 });
    transport.setLoopEnabled (true);
    transport.play (4.0);

    block (transport, 2 * bar + beat);
    CHECK_NEAR (transport.position(), 9.0, 1e-6);
}

TEST_CASE ("Transport: starting after the loop plays on to the end")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 8.0, 12.0 });
    transport.setLoopEnabled (true);
    transport.play (16.0);

    block (transport, 2 * bar);
    CHECK_NEAR (transport.position(), 24.0, 1e-6);
}

TEST_CASE ("Transport: a disabled loop is ignored")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 8.0, 12.0 });
    transport.play (8.0);

    block (transport, 2 * bar);
    CHECK_NEAR (transport.position(), 16.0, 1e-6);
    CHECK (! transport.isLoopEnabled());
}

TEST_CASE ("Transport: a loop given backwards is put the right way round and an empty one is dropped")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 12.0, 8.0 });
    block (transport, 64);
    CHECK_NEAR (transport.loop().start, 8.0, 1e-9);
    CHECK_NEAR (transport.loop().end, 12.0, 1e-9);

    transport.setLoopEnabled (true);
    transport.setLoop ({ 5.0, 5.0 });
    block (transport, 64);
    CHECK (transport.loop().isEmpty());
    CHECK (! transport.isLoopEnabled());

    // Enabling without a range does nothing.
    transport.setLoopEnabled (true);
    block (transport, 64);
    CHECK (! transport.isLoopEnabled());
}

TEST_CASE ("Transport: a very short loop keeps producing audio")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 4.0, 4.02 }); // 480 samples
    transport.setLoopEnabled (true);
    transport.play (4.0);

    const auto spans = block (transport, 4800);
    CHECK (spans.size() == 10);
    for (const auto& span : spans)
        CHECK (span.playing);
}

TEST_CASE ("Transport: a seek waiting past the loop end is taken at the loop end")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 8.0, 10.0 }); // half a bar
    transport.setLoopEnabled (true);
    transport.play (8.0);
    block (transport, beat);

    transport.seek (40.0); // next bar line is beat 12, which the loop never reaches
    const auto spans = block (transport, 2 * beat);
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].numSamples == beat);
    CHECK_NEAR (spans[1].startBeat, 40.0, 1e-9);
    CHECK (! transport.hasPendingSeek());
}

TEST_CASE ("Transport: the song stops at its end and returns to the start")
{
    Transport transport;
    load (transport, 8.0);
    transport.play (4.0);
    CHECK (transport.finishedCount() == 0);

    const auto spans = block (transport, bar + 1000);
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].playing);
    CHECK (spans[0].numSamples == bar);
    CHECK (! spans[1].playing);
    CHECK (spans[1].discontinuity);
    CHECK (spans[1].numSamples == 1000);
    CHECK (! transport.isPlaying());
    CHECK_NEAR (transport.position(), 0.0, 1e-9);
    CHECK (transport.finishedCount() == 1);
}

TEST_CASE ("Transport: a song made longer while it plays goes on to its new end")
{
    Transport transport;
    load (transport, 8.0);
    transport.play (4.0);
    block (transport, beat);

    transport.setLength (16.0);
    const auto spans = block (transport, 2 * bar);
    REQUIRE (spans.size() == 1);
    CHECK (spans[0].playing);
    CHECK (! spans[0].discontinuity);                   // the playhead did not move
    CHECK (transport.isPlaying());
    CHECK_NEAR (transport.position(), 13.0, 1e-9);
    CHECK (transport.finishedCount() == 0);

    block (transport, bar);                             // and it stops there
    CHECK (! transport.isPlaying());
    CHECK (transport.finishedCount() == 1);
}

TEST_CASE ("Transport: a song made shorter behind the playhead ends at once")
{
    Transport transport;
    load (transport, 16.0);
    transport.play (12.0);
    block (transport, beat);

    transport.setLength (8.0);
    const auto spans = block (transport, 256);
    REQUIRE (spans.size() == 1);
    CHECK (! spans[0].playing);
    CHECK (transport.finishedCount() == 1);
    CHECK_NEAR (transport.position(), 0.0, 1e-9);
}

TEST_CASE ("Transport: a new length keeps the loop and the stopped playhead inside the song")
{
    Transport transport;
    load (transport, 16.0);
    transport.setLoop ({ 4.0, 12.0 });
    transport.setLoopEnabled (true);
    transport.seek (14.0);
    transport.setLength (8.0);
    block (transport, 64);
    CHECK_NEAR (transport.loop().start, 4.0, 1e-9);
    CHECK_NEAR (transport.loop().end, 8.0, 1e-9);
    CHECK (transport.isLoopEnabled());
    CHECK_NEAR (transport.position(), 8.0, 1e-9);

    transport.setLength (4.0);                          // nothing of the loop is left
    block (transport, 64);
    CHECK (! transport.isLoopEnabled());
    CHECK (transport.loop().isEmpty());

    transport.setLength (32.0);                         // a longer song keeps where things were
    block (transport, 64);
    CHECK_NEAR (transport.position(), 4.0, 1e-9);
    CHECK (! transport.isPlaying());
}

TEST_CASE ("Transport: a song ending exactly on a block boundary stops cleanly")
{
    Transport transport;
    load (transport, 8.0);
    transport.play (4.0);

    const auto last = block (transport, bar);
    REQUIRE (last.size() == 1);
    CHECK (last[0].playing);

    const auto after = block (transport, 256);
    REQUIRE (after.size() == 1);
    CHECK (! after[0].playing);
    CHECK (transport.finishedCount() == 1);
}

TEST_CASE ("Transport: a seek in a cut-short last bar still happens")
{
    Transport transport;
    load (transport, 10.0); // two bars and a half
    transport.play (8.0);
    block (transport, beat);

    transport.seek (0.0);
    const auto spans = block (transport, 2 * beat);
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].numSamples == beat); // up to the end of the song
    CHECK (spans[1].playing);
    CHECK_NEAR (spans[1].startBeat, 0.0, 1e-9);
    CHECK (transport.finishedCount() == 0);
}

TEST_CASE ("Transport: a negative start counts in silently to beat 0")
{
    Transport transport;
    load (transport);
    transport.play (-1.0);

    const auto spans = block (transport, 2 * beat);
    REQUIRE (spans.size() == 1);
    CHECK (spans[0].playing);
    CHECK_NEAR (spans[0].startBeat, -1.0, 1e-9);
    CHECK_NEAR (transport.position(), 1.0, 1e-6);
}

TEST_CASE ("Transport: a seek during the count-in waits for beat 0")
{
    Transport transport;
    load (transport);
    transport.play (-2.0);
    block (transport, beat);

    transport.seek (16.0);
    const auto spans = block (transport, 2 * beat);
    REQUIRE (spans.size() == 2);
    CHECK (spans[0].numSamples == beat);
    CHECK_NEAR (spans[1].startBeat, 16.0, 1e-9);
}

TEST_CASE ("Transport: loading a song resets everything")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 8.0, 12.0 });
    transport.setLoopEnabled (true);
    transport.play (8.0);
    block (transport, beat);
    transport.seek (20.0);
    block (transport, 64);

    transport.setSong (90.0, 3.0, 30.0);
    const auto spans = block (transport, 64);
    CHECK (! spans[0].playing);
    CHECK (spans[0].discontinuity);
    CHECK (! transport.isPlaying());
    CHECK_NEAR (transport.position(), 0.0, 1e-9);
    CHECK (! transport.isLoopEnabled());
    CHECK (transport.loop().isEmpty());
    CHECK (! transport.hasPendingSeek());
    CHECK_NEAR (transport.bpm(), 90.0, 1e-9);

    // The new tempo and bar length are in force: a seek waits for a 3 beat bar.
    transport.play (0.0);
    block (transport, 16000); // half a beat at 90 bpm
    transport.seek (15.0);
    const auto jump = block (transport, 96000);
    REQUIRE (jump.size() == 2);
    CHECK (jump[0].numSamples == 80000); // two and a half beats of 32000 samples
    CHECK_NEAR (jump[1].startBeat, 15.0, 1e-9);
}

TEST_CASE ("Transport: without a song, play does nothing")
{
    Transport transport;
    transport.prepare (sampleRate);
    transport.play (0.0);
    transport.play();

    const auto spans = block (transport, 512);
    REQUIRE (spans.size() == 1);
    CHECK (! spans[0].playing);
    CHECK (! transport.isPlaying());
}

TEST_CASE ("Transport: commands given in one go are applied in order")
{
    Transport transport;
    load (transport);
    transport.play (0.0);
    transport.stop();
    transport.seek (12.0);
    transport.play();

    const auto spans = block (transport, 64);
    CHECK (spans[0].playing);
    CHECK_NEAR (spans[0].startBeat, 12.0, 1e-9);
}

TEST_CASE ("Transport: the sample rate sets how fast samples cover beats")
{
    Transport transport;
    transport.prepare (44100.0);
    transport.setSong (120.0, 4.0, 64.0);
    transport.play (0.0);
    block (transport, 44100);
    CHECK_NEAR (transport.position(), 2.0, 1e-6);
}

TEST_CASE ("Transport: a span can be made to end at a chosen beat")
{
    Transport transport;
    load (transport);
    transport.play (0.0);
    transport.beginBlock();

    CHECK (transport.audioIsPlaying());
    CHECK_NEAR (transport.audioPosition(), 0.0, 1e-12);

    // Ask for a whole bar but split at beat 1.5.
    const auto first = transport.advance (bar, 1.5);
    CHECK (first.numSamples == 36000);
    CHECK (first.playing);
    CHECK_NEAR (transport.audioPosition(), 1.5, 1e-9);

    // The next span carries straight on: no jump was involved.
    const auto second = transport.advance (bar, 1.5);
    CHECK (! second.discontinuity);
    CHECK_NEAR (second.startBeat, 1.5, 1e-9);
    CHECK (second.numSamples == bar);

    // A split behind the playhead, or none at all, is ignored.
    CHECK (transport.advance (1000, 0.5).numSamples == 1000);
    CHECK (transport.advance (1000).numSamples == 1000);
}

TEST_CASE ("Transport: a split between samples lands on the first sample after it")
{
    Transport transport;
    load (transport);
    transport.play (0.0);
    transport.beginBlock();

    const double splitBeat = 1000.5 / beat; // half way between two samples
    const auto first = transport.advance (4096, splitBeat);
    CHECK (first.numSamples == 1001);
    CHECK (transport.audioPosition() >= splitBeat);

    // Asking again for the same split must not stall.
    const auto second = transport.advance (4096, splitBeat);
    CHECK (second.numSamples == 4096);
}

TEST_CASE ("Transport: a jump that comes before the split wins")
{
    Transport transport;
    load (transport);
    transport.setLoop ({ 0.0, 1.0 });
    transport.setLoopEnabled (true);
    transport.play (0.0);
    transport.beginBlock();

    const auto span = transport.advance (bar, 2.0);
    CHECK (span.numSamples == beat);
    CHECK_NEAR (transport.audioPosition(), 0.0, 1e-9);
}

TEST_CASE ("CommandQueue: commands come out in the order they went in")
{
    CommandQueue<int, 8> queue;
    for (int i = 0; i < 5; ++i)
        CHECK (queue.push (i));

    std::vector<int> seen;
    queue.drain ([&seen] (int value) { seen.push_back (value); });
    CHECK (seen == std::vector<int> ({ 0, 1, 2, 3, 4 }));

    seen.clear();
    queue.drain ([&seen] (int value) { seen.push_back (value); });
    CHECK (seen.empty());
}

TEST_CASE ("CommandQueue: a full queue refuses more and recovers once drained")
{
    CommandQueue<int, 4> queue;
    for (int i = 0; i < 4; ++i)
        CHECK (queue.push (i));
    CHECK (! queue.push (99));

    int count = 0;
    queue.drain ([&count] (int) { ++count; });
    CHECK (count == 4);
    CHECK (queue.push (5));
}

TEST_CASE ("CommandQueue: nothing is lost or repeated with several threads pushing")
{
    CommandQueue<int, 64> queue;
    constexpr int perThread = 20000;
    std::atomic<bool> done { false };
    std::atomic<long> pushedSum { 0 };
    long drainedSum = 0;
    long drainedCount = 0;

    const auto producer = [&] (int offset)
    {
        for (int i = 0; i < perThread; ++i)
        {
            const int value = offset + i;
            while (! queue.push (value))
                std::this_thread::yield();
            pushedSum += value;
        }
    };

    std::thread a (producer, 0), b (producer, 1000000);
    std::thread consumer ([&]
    {
        const auto take = [&] (int value) { drainedSum += value; ++drainedCount; };
        while (! done.load())
            queue.drain (take);
        queue.drain (take);
    });

    a.join();
    b.join();
    done = true;
    consumer.join();

    CHECK (drainedCount == 2 * perThread);
    CHECK (drainedSum == pushedSum.load());
}
