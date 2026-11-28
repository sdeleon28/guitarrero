#include "guitarrero/SongEdits.h"

namespace guitarrero
{

std::vector<std::string> SongEdits::clipsNoLongerWanted() const
{
    std::set<std::string> wanted;
    const auto want = [&wanted] (const SongTakes& songTakes)
    {
        for (const auto& group : songTakes.groups)
            wanted.insert (group.takes.begin(), group.takes.end());
    };
    want (takes);
    history.forEachState ([&want] (const SongState& state) { want (state.takes); });

    std::vector<std::string> gone;
    for (const auto& file : knownClips)
        if (wanted.count (file) == 0)
            gone.push_back (file);
    return gone;
}

void SongEdits::forgetClips (const std::vector<std::string>& files)
{
    for (const auto& file : files)
    {
        knownClips.erase (file);
        clips.erase (file);
        peaks.erase (file);
    }
}

} // namespace guitarrero
