#include "TestFramework.h"

#include <algorithm>

#include "guitarrero/SongEdits.h"

using namespace guitarrero;

TEST_CASE ("SongEdits: a song is worth keeping with edits not saved or with steps to undo")
{
    SongEdits edits;
    CHECK (! edits.dirty());
    CHECK (! edits.isWorthKeeping());

    edits.takesDirty = true;
    CHECK (edits.dirty());
    CHECK (edits.isWorthKeeping());

    edits.takesDirty = false;
    edits.history.push ({});
    CHECK (! edits.dirty());
    CHECK (edits.isWorthKeeping());
}

TEST_CASE ("SongEdits: a take file goes once no group has it and no step can bring it back")
{
    SongEdits edits;
    const int group = edits.takes.addTakes ({ 0.0, 8.0 }, 2);
    const auto files = edits.takes.groups[(size_t) group].takes;
    REQUIRE (files.size() == 2);
    for (const auto& file : files)
    {
        edits.knownClips.insert (file);
        edits.clips[file] = std::make_shared<AudioClip>();
    }
    edits.knownClips.insert ("left-over-1.flac");      // a file a save could not delete before
    const std::vector<std::string> leftOver { "left-over-1.flac" };
    CHECK (edits.clipsNoLongerWanted() == leftOver);

    // Committed, the group is only in the step that undoes the commit.
    SongState before;
    before.takes = edits.takes;
    edits.history.push (before);
    edits.takes.groups.clear();
    CHECK (edits.clipsNoLongerWanted() == leftOver);

    // With the step gone too, its files go.
    edits.history = {};
    auto gone = edits.clipsNoLongerWanted();
    std::sort (gone.begin(), gone.end());
    auto expected = files;
    expected.push_back ("left-over-1.flac");
    std::sort (expected.begin(), expected.end());
    CHECK (gone == expected);

    edits.forgetClips (gone);
    CHECK (edits.knownClips.empty());
    CHECK (edits.clips.empty());
    CHECK (edits.clipsNoLongerWanted().empty());
}
