#include "TestFramework.h"
#include "TestHelpers.h"

#include "guitarrero/ChainCache.h"

using namespace guitarrero;
using namespace helpers;

namespace
{
    constexpr ChainCache::Target at48k { 48000.0, true };

    Tone toneWithId (const std::string& id)
    {
        Tone tone = defaultTone (ampCatalogue().front().id);
        tone.id = id;
        return tone;
    }

    /// The key of the first control of the tone's first block that has one.
    std::string someControl (const Tone& tone)
    {
        for (const auto& block : tone.chain)
            if (! block.params.empty())
                return makeKey (block.id, block.params.begin()->first);
        return {};
    }
}

TEST_CASE ("ChainCache: a tone is built once for each use and shared after that")
{
    ChainCache cache;
    const Tone tone = toneWithId ("lead");

    const auto first = cache.chainFor (tone, "0", resources(), at48k);
    REQUIRE (first != nullptr);
    CHECK (cache.chainFor (tone, "0", resources(), at48k) == first);
    CHECK (cache.find ("lead", "0") == first);

    const auto second = cache.chainFor (tone, "1", resources(), at48k);
    CHECK (second != first);
    CHECK (cache.find ("lead", "audition") == nullptr);
    CHECK (cache.size() == 2);
}

TEST_CASE ("ChainCache: a new setting is taken up by the chains there are, a new block rebuilds them")
{
    ChainCache cache;
    const Tone before = toneWithId ("lead");
    const auto chain = cache.chainFor (before, "0", resources(), at48k);
    const auto key = someControl (before);
    REQUIRE (! key.empty());

    Tone retuned = before;
    retuned.set (key, 0.123f);
    CHECK (! cache.toneEdited (before, retuned, resources()));
    CHECK (cache.find ("lead", "0") == chain);
    CHECK (std::abs (chain->get (key) - 0.123f) < 1.0e-6f);

    Tone reshaped = retuned;
    reshaped.chain.pop_back();
    CHECK (cache.toneEdited (retuned, reshaped, resources()));
    const auto rebuilt = cache.find ("lead", "0");
    REQUIRE (rebuilt != nullptr);
    CHECK (rebuilt != chain);
    CHECK (rebuilt->numBlocks() == (int) reshaped.chain.size());

    // Asked again for the tone as it is now, the cache has it already.
    CHECK (cache.chainFor (reshaped, "0", resources(), at48k) == rebuilt);
}

TEST_CASE ("ChainCache: chains built on other terms go, and a tone's chains go with it")
{
    ChainCache cache;
    const Tone lead = toneWithId ("lead"), rhythm = toneWithId ("rhythm");
    CHECK (cache.isStale (at48k));

    const auto chain = cache.chainFor (lead, "0", resources(), at48k);
    cache.chainFor (rhythm, "0", resources(), at48k);
    CHECK (! cache.isStale (at48k));
    CHECK (cache.isStale ({ 44100.0, true }));
    CHECK (cache.isStale ({ 48000.0, false }));

    cache.forget ("lead");
    CHECK (cache.find ("lead", "0") == nullptr);
    CHECK (cache.find ("rhythm", "0") != nullptr);

    // Without the captures and cabinets, everything built with them goes.
    const auto bare = cache.chainFor (lead, "0", resources(), { 48000.0, false });
    CHECK (bare != chain);
    CHECK (cache.find ("rhythm", "0") == nullptr);
    CHECK (cache.size() == 1);
}
