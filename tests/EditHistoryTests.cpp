#include "TestFramework.h"

#include "guitarrero/EditHistory.h"

using namespace guitarrero;

namespace
{
    /// A state told apart by the program change in its data.
    SongState stateNumber (int n, std::shared_ptr<AudioClip> take = nullptr)
    {
        SongState state;
        state.data.programChange = n;
        state.take = std::move (take);
        return state;
    }

    int numberOf (const SongState& state) { return state.data.programChange; }
}

TEST_CASE ("EditHistory: an edit is undone to the state before it and redone to the state after it")
{
    EditHistory history;
    CHECK (! history.canUndo());
    CHECK (history.isEmpty());

    CHECK (history.checkpoint ([] { return stateNumber (1); }, {}, 0));
    CHECK (history.checkpoint ([] { return stateNumber (2); }, {}, 10));
    CHECK (history.canUndo());
    CHECK (! history.canRedo());

    CHECK (numberOf (history.undo (stateNumber (3))) == 2);
    CHECK (history.canRedo());
    CHECK (numberOf (history.undo (stateNumber (2))) == 1);
    CHECK (! history.canUndo());

    CHECK (numberOf (history.redo (stateNumber (1))) == 2);
    CHECK (numberOf (history.redo (stateNumber (2))) == 3);
    CHECK (! history.canRedo());

    // A new edit after an undo lets the steps to redo go.
    history.undo (stateNumber (3));
    history.push (stateNumber (4));
    CHECK (! history.canRedo());
}

TEST_CASE ("EditHistory: moving the same control again straight away is still the same step")
{
    EditHistory history;
    int asked = 0;
    const auto current = [&asked] { ++asked; return stateNumber (asked); };

    CHECK (history.checkpoint (current, "fader 0", 0));
    CHECK (! history.checkpoint (current, "fader 0", 1000));
    CHECK (! history.checkpoint (current, "fader 0", 2000));     // each move keeps the step going
    CHECK (asked == 1);

    CHECK (history.checkpoint (current, "fader 0", 2000 + EditHistory::mergeMs));
    CHECK (history.checkpoint (current, "fader 1", 2000 + EditHistory::mergeMs + 10));
    CHECK (history.checkpoint (current, {}, 2000 + EditHistory::mergeMs + 20));
    CHECK (history.checkpoint (current, {}, 2000 + EditHistory::mergeMs + 30));      // edits without a key never merge
    CHECK (asked == 5);

    // After an undo the next move is a step of its own.
    history.undo (stateNumber (99));
    CHECK (history.checkpoint (current, "fader 1", 2000 + EditHistory::mergeMs + 40));
}

TEST_CASE ("EditHistory: the oldest steps go past so many, or once they hold too many takes")
{
    EditHistory history;
    for (int i = 0; i < (int) EditHistory::maxSteps + 5; ++i)
        history.push (stateNumber (i));

    int steps = 0, oldest = -1;
    history.forEachState ([&] (const SongState& state) { if (steps++ == 0) oldest = numberOf (state); });
    CHECK (steps == (int) EditHistory::maxSteps);
    CHECK (oldest == 5);

    EditHistory withTakes;
    const auto shared = std::make_shared<AudioClip>();
    withTakes.push (stateNumber (0, shared));
    withTakes.push (stateNumber (1, shared));
    for (int i = 2; i < 2 + (int) EditHistory::maxTakes; ++i)
        withTakes.push (stateNumber (i, std::make_shared<AudioClip>()));

    // Two steps share the first take; one take too many sends both of them.
    std::vector<int> kept;
    withTakes.forEachState ([&] (const SongState& state) { kept.push_back (numberOf (state)); });
    REQUIRE (! kept.empty());
    CHECK (kept.front() == 2);
    CHECK ((int) kept.size() == (int) EditHistory::maxTakes);
}

TEST_CASE ("EditHistory: every state kept is visited, to undo to and to redo to")
{
    EditHistory history;
    history.push (stateNumber (1));
    history.push (stateNumber (2));
    history.undo (stateNumber (3));

    std::vector<int> seen;
    history.forEachState ([&] (const SongState& state) { seen.push_back (numberOf (state)); });
    const std::vector<int> expected { 1, 3 };
    CHECK (seen == expected);
}
