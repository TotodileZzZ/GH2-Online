#pragma once

// A player's name as the console has it (UTF-8), in the letters a nick has
// here (ui/nick_text.h), with no game in it, so a test can run it: capitals,
// one with an accent as the same without, and a space for whatever has none.

#include "ui/nick_text.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gh2::nick
{
    inline std::string inLetters(std::string_view name)
    {
        const auto byte = [&](size_t at) { return static_cast<unsigned char>(name[at]); };
        std::string out;
        for (size_t i = 0; i < name.size();)
        {
            const unsigned char lead = byte(i++);
            const int more = lead < 0xc0 ? 0 : lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
            uint32_t code = more == 0 ? lead : lead & (0x3fu >> more);
            for (int n = 0; n < more && i < name.size() && (byte(i) & 0xc0) == 0x80; ++n)
                code = code << 6 | (byte(i++) & 0x3fu);
            // Latin-1's capitals, to its small letters, which keys are.
            if ((code >= 'A' && code <= 'Z') || (code >= 0xc0u && code <= 0xdeu))
                code += 0x20u;
            const char letter = code > ' ' ? typedBy(code, false) : kNothing;
            out += letter > ' ' ? letter : ' ';
        }
        return tidy(std::string_view(tidy(out)).substr(0, kLongest));
    }
}
