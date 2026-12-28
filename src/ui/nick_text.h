#pragma once

// What can be in a nick (ui/nick.h), and the keyboard typing one, with no
// game in it, so tests can run it (tests/online_test.cpp): capitals, digits
// and the few marks GH2's naming sheet and its menus both have letters for.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gh2::nick
{
    // The longest one, which fits wherever one shows.
    constexpr size_t kLongest = 14u;

    // What a key does, past typing its letter.
    constexpr char kNothing = '\0', kRubsOut = '\b', kEnds = '\n', kLeaves = '\x1b';

    // What the key of that SDL keycode does: the letter it types, one with an
    // accent as the same without; or one of those. Held down, `again`, it
    // types on, and ends or leaves nothing.
    inline char typedBy(uint32_t key, bool shift, bool again = false)
    {
        constexpr uint32_t kPadEnter = 0x40000058u, kPad1 = 0x40000059u, kPad0 = 0x40000062u; // the number pad's
        if (key == '\r' || key == kPadEnter)
            return again ? kNothing : kEnds;
        if (key == 0x1bu)
            return again ? kNothing : kLeaves;
        if (key >= 'a' && key <= 'z')
            return static_cast<char>(key - 'a' + 'A');
        if (key == '1' && shift)
            return '!';
        if ((key >= '0' && key <= '9') || key == ' ' || key == '.' || key == '!' || key == '\'' || key == '\b')
            return static_cast<char>(key);
        if (key >= kPad1 && key < kPad0)
            return static_cast<char>('1' + (key - kPad1));
        if (key == kPad0)
            return '0';
        // Latin-1's small letters, 0xe0 to 0xff.
        constexpr std::string_view kPlain("AAAAAA\0CEEEEIIII\0NOOOOO\0\0UUUUY\0Y", 32);
        return key >= 0xe0u && key <= 0xffu ? kPlain[key - 0xe0u] : kNothing;
    }

    // What is on a sheet with that many letters, whose own text leaves out the
    // spaces at their end: a name's second word comes after one.
    inline std::string onSheet(std::string text, size_t letters)
    {
        if (letters > text.size())
            text.resize(std::max(text.size(), std::min(letters, kLongest)), ' ');
        return text;
    }

    // `text` with those typed at its end, as many as there is room for.
    inline std::string typedOnto(std::string text, std::string_view letters)
    {
        for (const char c : letters)
            if (c == kRubsOut)
            {
                if (!text.empty())
                    text.pop_back();
            }
            else if (text.size() < kLongest)
                text += c;
        return text;
    }

    // As a nick is kept: no space at either end, nor two in a row.
    inline std::string tidy(std::string_view text)
    {
        std::string out;
        for (const char c : text)
            if (c != ' ' || (!out.empty() && out.back() != ' '))
                out += c;
        if (!out.empty() && out.back() == ' ')
            out.pop_back();
        return out;
    }
}
