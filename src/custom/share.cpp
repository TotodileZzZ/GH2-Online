#include "custom/share.h"

#include "custom/text.h"
#include "formats/md5.h"
#include "formats/sng.h"
#include "settings/ini.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <set>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace gh2::custom
{
    namespace
    {
        namespace fs = std::filesystem;

        // What starts the bytes, and then: how many files, each one's name's
        // length, name, length and md5, and last each one's own. Numbers as
        // they are in memory, the same way round on every PC the game is on.
        constexpr std::string_view kMagic = "GHCSONG1";
        constexpr size_t kMd5 = 32u;
        // More than any song's.
        constexpr uint32_t kMostFiles = 64u, kLongestName = 64u;

        struct File
        {
            std::string name; // lowercase
            std::string bytes;
        };

        template <typename T>
        void put(std::string &out, T value)
        {
            char bytes[sizeof(T)];
            std::memcpy(bytes, &value, sizeof(T));
            out.append(bytes, sizeof(T));
        }

        // Off the wire: every read is of what is there, or nothing.
        struct Reader
        {
            std::string_view rest;

            std::optional<std::string_view> take(uint64_t size)
            {
                if (size > rest.size())
                    return std::nullopt;
                const std::string_view out = rest.substr(0u, static_cast<size_t>(size));
                rest.remove_prefix(static_cast<size_t>(size));
                return out;
            }
            template <typename T>
            std::optional<T> number()
            {
                const auto bytes = take(sizeof(T));
                if (!bytes)
                    return std::nullopt;
                T value;
                std::memcpy(&value, bytes->data(), sizeof(T));
                return value;
            }
        };

        // A package's tags as a song.ini.
        std::string iniOf(const std::map<std::string, std::string> &tags)
        {
            std::string out = "[song]\n";
            for (const auto &[key, value] : tags)
            {
                std::string line = key + " = " + value;
                std::replace_if(line.begin(), line.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
                out += line + "\n";
            }
            return out;
        }

        // Its folder's name, as chart sites give them, Artist - Name
        // (Charter): in letters any disk takes, and no longer than a path
        // has room for.
        std::string folderName(const Tags &tags, const std::string &chartMd5)
        {
            constexpr size_t kLongest = 100u;
            const auto part = [&](const char *key) { return ini::trim(plain(tag(tags, key).value_or(""))); };
            const std::string artist = part("artist"), name = part("name"), charter = part("charter");
            std::string text = name; // in Latin-1, a letter each
            if (!name.empty() && !artist.empty())
                text = artist + " - " + text;
            if (!name.empty() && !charter.empty())
                text += " (" + charter + ")";
            text.resize(std::min(text.size(), kLongest));
            // Windows takes no dot or space at the end, nor its devices'
            // names, whatever follows a dot.
            while (!text.empty() && (text.back() == '.' || text.back() == ' '))
                text.pop_back();
            static const std::set<std::string> kDevices = {
                "con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4", "com5", "com6", "com7",
                "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
            if (text.empty() || kDevices.count(ini::trim(lower(text.substr(0u, text.find('.'))))) != 0u)
                return "Song " + chartMd5.substr(0u, 8u);
            std::string out; // in UTF-8
            for (const unsigned char c : text)
            {
                if (c < 0x20u || c == 0x7fu || std::strchr("<>:\"/\\|?*", c) != nullptr)
                    out += '_';
                else if (c < 0x80u)
                    out += static_cast<char>(c);
                else
                {
                    out += static_cast<char>(0xc0u | c >> 6);
                    out += static_cast<char>(0x80u | (c & 0x3fu));
                }
            }
            return out;
        }

        // Tried again for a while: on Windows a file just written may still
        // be open, as an antivirus reads it.
        std::error_code moved(const fs::path &from, const fs::path &to)
        {
            std::error_code error;
            for (int tries = 0; tries < 30; ++tries)
            {
                fs::rename(from, to, error);
                if (!error)
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            return error;
        }

        std::optional<std::vector<File>> filesIn(std::string_view bytes, std::string &why)
        {
            Reader in{bytes};
            why = "not a song's files";
            if (in.take(kMagic.size()) != kMagic)
                return std::nullopt;
            const auto count = in.number<uint32_t>();
            if (!count || *count > kMostFiles)
                return std::nullopt;
            struct Head
            {
                std::string name, md5;
                uint64_t size;
            };
            std::vector<Head> heads;
            for (uint32_t i = 0u; i < *count; ++i)
            {
                const auto length = in.number<uint32_t>();
                const auto name = length && *length <= kLongestName ? in.take(*length) : std::nullopt;
                const auto size = in.number<uint64_t>();
                const auto md5 = in.take(kMd5);
                // By these names alone, none twice: never a path.
                if (!name || !size || !md5 || !readsFile(std::string(*name)) ||
                    std::any_of(heads.begin(), heads.end(), [&](const Head &h) { return h.name == *name; }))
                    return std::nullopt;
                heads.push_back({std::string(*name), std::string(*md5), *size});
            }
            std::vector<File> files;
            for (const Head &head : heads)
            {
                const auto own = in.take(head.size);
                if (!own)
                    return std::nullopt;
                files.push_back({head.name, std::string(*own)});
                if (md5::hex(files.back().bytes) != head.md5)
                {
                    why = head.name + " did not come whole";
                    return std::nullopt;
                }
            }
            why.clear();
            return files;
        }
    }

    std::optional<std::string> packed(const Song &song, size_t most, std::string &why)
    {
        std::optional<sng::Package> package;
        if (isPackage(song.dir) && !(package = sng::read(song.dir, why)))
            return std::nullopt;
        // Its song.ini as it is spelled there; a package has it as tags.
        std::string ini;
        if (package)
            ini = iniOf(package->tags);
        else
        {
            std::error_code error;
            for (fs::directory_iterator it(song.dir, error), end; !error && it != end; it.increment(error))
                if (lower(utf8(it->path().filename())) == "song.ini")
                    ini = songFile(it->path());
        }
        std::vector<File> files{{"song.ini", std::move(ini)}};
        size_t size = files[0].bytes.size();

        std::vector<std::string> names{song.chart};
        names.insert(names.end(), song.stems.begin(), song.stems.end());
        if (!song.art.empty())
            names.push_back(song.art);
        for (const std::string &name : names)
        {
            uint64_t length = 0u;
            std::error_code error;
            if (!package)
                length = fs::file_size(songPath(song, name), error);
            else if (const auto it = package->files.find(lower(name)); it != package->files.end())
                length = it->second.size;
            if (error)
                length = 0u;
            if (length > most || size + length > most)
            {
                why = "over " + std::to_string(most >> 20) + " MB";
                return std::nullopt;
            }
            std::string bytes = package ? sng::unpack(song.dir, *package, name) : songFile(songPath(song, name));
            if (bytes.empty() || bytes.size() != length)
            {
                // It plays as well without its art.
                if (name == song.art)
                    continue;
                why = "can't read " + name;
                return std::nullopt;
            }
            size += bytes.size();
            files.push_back({lower(name), std::move(bytes)});
        }

        std::string out(kMagic);
        put(out, static_cast<uint32_t>(files.size()));
        for (const File &file : files)
        {
            put(out, static_cast<uint32_t>(file.name.size()));
            out += file.name;
            put(out, static_cast<uint64_t>(file.bytes.size()));
            out += md5::hex(file.bytes);
        }
        out.reserve(out.size() + size);
        for (File &file : files)
        {
            out += file.bytes;
            file.bytes = {};
        }
        return out;
    }

    std::optional<Song> unpacked(std::string_view bytes, const std::string &chartMd5, const fs::path &folder,
                                 std::string &why)
    {
        const auto files = filesIn(bytes, why);
        if (!files)
            return std::nullopt;
        const auto named = [&](const std::string &name)
        { return std::find_if(files->begin(), files->end(), [&](const File &f) { return f.name == name; }); };
        const auto ini = named("song.ini");
        const std::string chart = named("notes.mid") != files->end() ? "notes.mid" : "notes.chart";
        if (ini == files->end() || named(chart) == files->end() || md5::hex(named(chart)->bytes) != chartMd5)
        {
            why = "not the song asked for";
            return std::nullopt;
        }

        // Made in a folder of its own, no song to a scan until its song.ini
        // has that name, which it has once the rest is in its place.
        constexpr const char *kPart = "song.part";
        const fs::path making = folder / "_incoming";
        std::error_code error;
        fs::remove_all(making, error); // of a game closed half way through one
        fs::create_directories(making, error);
        const auto fail = [&](const fs::path &made, const std::string &reason)
        {
            why = reason;
            fs::remove_all(made, error);
            return std::nullopt;
        };
        if (error)
            return fail(making, "can't make " + utf8(making) + ": " + error.message());
        for (const File &file : *files)
        {
            std::ofstream out(making / (file.name == "song.ini" ? kPart : file.name), std::ios::binary);
            out.write(file.bytes.data(), static_cast<std::streamsize>(file.bytes.size()));
            out.close();
            if (!out)
                return fail(making, "can't write " + file.name);
        }
        const std::string name = folderName(parseIni(ini->bytes), chartMd5);
        fs::path to = folder / fromUtf8(name);
        for (int n = 2; fs::exists(to, error); ++n)
            to = folder / fromUtf8(name + " (" + std::to_string(n) + ")");
        if (const auto failed = moved(making, to))
            return fail(making, "can't make " + utf8(to) + ": " + failed.message());
        if (const auto failed = moved(to / kPart, to / "song.ini"))
            return fail(to, "can't write its song.ini: " + failed.message());
        Song song = read(to, chart);
        if (!song.why.empty() || song.chartMd5 != chartMd5)
            return fail(to, "does not play: " + song.why);
        return song;
    }
}
