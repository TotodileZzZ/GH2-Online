#pragma once

// A custom song as one run of bytes, for a PC that has not got it
// (ui/online_songs.h): its song.ini, chart, audio and art, and nothing else
// its folder or package holds. There it is a song folder like any other,
// named by its tags, in a folder for those that came this way: nothing
// already there is written over.

#include "custom/library.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace gh2::custom
{
    // None, with why, for one that cannot all be read, or whose files are
    // more than `most` bytes together.
    std::optional<std::string> packed(const Song &song, size_t most, std::string &why);

    // Those bytes made a song's folder in `folder`, and read as a scan reads
    // it; none, with why, and nothing left there, if they are not all a song
    // that plays, with that chart (Song::chartMd5). One at a time.
    std::optional<Song> unpacked(std::string_view bytes, const std::string &chartMd5, const std::filesystem::path &folder,
                                 std::string &why);
}
