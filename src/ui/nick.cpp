#include "ui/nick.h"

#include "content/locale.h"
#include "dta.h"
#include "guest.h"
#include "host/device_id.h"
#include "host/devices.h"
#include "net/online.h"
#include "save/profiles.h"
#include "script.h"
#include "settings/settings.h"
#include "ui/nick_text.h"
#include "ui/online_songs.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <iostream>
#include <mutex>
#include <string>

namespace gh2::nick
{
    namespace
    {
        // BandTextEntry: how many letters it takes, and whether it is done
        // taking them (its UpdateEntry, retail 0x298f40). Its Hmx::Object, as
        // script finds it, is a virtual base that far in.
        constexpr uint32_t kRoom = 0x168u, kDone = 0x180u, kObject = 0x1c0u;

        std::atomic<bool> s_typing{false};
        std::mutex s_mutex;
        std::string s_keys; // gone down, and yet to do anything
        std::string s_text; // the sheet's, with their letters in
        bool s_known = false; // the nick kept has been gone by this run

        // What the keys gone down since last asked do to the sheet's `text`:
        // letters first, as far as the first that ends it or leaves.
        const char *next(const std::string &text)
        {
            const std::lock_guard lock(s_mutex);
            if (s_keys.empty())
                return "none";
            const size_t end = std::min(s_keys.find_first_of({kEnds, kLeaves}), s_keys.size());
            if (end == 0u)
            {
                const bool ends = s_keys.front() == kEnds;
                s_keys.erase(0, 1);
                return ends ? "end" : "leave";
            }
            s_text = typedOnto(text, std::string_view(s_keys).substr(0, end));
            s_keys.erase(0, end);
            return s_text != text ? "text" : "none";
        }

        // dta/nick.dta's:
        // {ghc_nick known <seat>}: 1 with that seat's player gone by the nick
        //   kept, unasked. Online only once a run: one who goes back to the
        //   splash is asked, for they may be another.
        // {ghc_nick kept}: that nick, "" for none.
        // {ghc_nick take <seat> <nick> <0|1>}: that seat's player goes by it
        //   from now, and it is kept, or not.
        // {ghc_nick type <0|1>}: one is typed in from now, or no more.
        // {ghc_nick next <text> <letters>}: what the keyboard did since last
        //   asked to a sheet with that on it, so many letters: text, it is
        //   {ghc_nick text} now, {ghc_nick length} long; end; leave; or none.
        // {ghc_nick keys}: 1 with the keyboard what the menus were last used
        //   by, as the help bar has it.
        // {ghc_nick tidy <text>}: that as a nick is kept; {ghc_nick longest},
        //   how many letters it can have.
        // {ghc_nick room <entry> <letters>}: that text entry takes as many as
        //   that now; and what it did.
        // {ghc_nick unwheel <entry>}: its letter to pick and the arrows about
        //   it are out of sight, and it takes no press, till its resume_input.
        // {ghc_nick say <text>}: that, on the screen's notice.
        script::Node command(const script::Call &call)
        {
            const std::string op = call.symbol(1);
            const auto number = [](size_t n) { return script::Node{static_cast<uint32_t>(n), script::kInt}; };
            const std::string kept = settings::text(settings::kPlayerName);
            if (op == "known")
            {
                if (kept.empty() || (online::active() && s_known))
                    return number(0u);
                s_known = true;
                save::signInAs(call.index(2), kept);
                return number(1u);
            }
            if (op == "kept")
                return call.word(kept);
            if (op == "take")
            {
                const std::string nick = call.text(3);
                const bool keeps = call.number(4) != 0.0f;
                s_known = true;
                if (keeps)
                {
                    settings::set(settings::kPlayerName, nick);
                    save::signInAs(call.index(2), nick);
                }
                else
                {
                    save::keepSeatGuest(call.index(2), nick);
                }
                std::cerr << "[online] P" << call.index(2) + 1 << " goes by " << nick << (keeps ? ", kept" : " for this run")
                          << std::endl;
                return {};
            }
            if (op == "type")
            {
                const std::lock_guard lock(s_mutex);
                s_keys.clear();
                s_typing = call.number(2) != 0.0f;
                return {};
            }
            if (op == "next")
                return {script::symbol(call.rdram, call.ctx, call.runtime, next(onSheet(call.text(2), call.index(3)))),
                        script::kSymbol};
            if (op == "text")
                return call.word(s_text);
            if (op == "length")
                return number(s_text.size());
            if (op == "keys")
                return number(input::menuControls().kind == input::DeviceKind::kKeyboard ? 1u : 0u);
            if (op == "tidy")
                return call.word(tidy(call.text(2)));
            if (op == "longest")
                return number(kLongest);
            if (op == "say")
                online_songs::say(call.text(2));
            const uint32_t object = op == "room" || op == "unwheel" ? call.object(2) : 0u;
            if (object == 0u)
                return {};
            const uint32_t entry = object - kObject;
            if (op == "unwheel")
            {
                store<uint32_t>(call.rdram, entry + kDone, 1u);
                return {};
            }
            const uint32_t was = load<uint32_t>(call.rdram, entry + kRoom);
            store<uint32_t>(call.rdram, entry + kRoom, static_cast<uint32_t>(call.index(3)));
            return number(was);
        }
    }

    bool typing() { return s_typing; }

    void key(uint32_t keycode, uint16_t mod, bool again)
    {
        if (!s_typing || (mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0)
            return;
        if (const char does = typedBy(keycode, (mod & SDL_KMOD_SHIFT) != 0, again); does != kNothing)
        {
            const std::lock_guard lock(s_mutex);
            s_keys += does;
        }
    }

    void install()
    {
        script::addCommand("ghc_nick", command);
        locale::add("ghc_nick_who", "QUEM VAI JOGAR?");
        locale::add("ghc_nick_type", "COLOCAR MEU NICK");
        locale::add("ghc_nick_other", "COLOCAR OUTRO NICK");
        locale::add("ghc_nick_guest", "JOGAR COMO CONVIDADO");
        locale::add("ghc_nick_title", "DIGITE SEU NICK");
        locale::add("ghc_nick_how", "Digite no teclado e aperte ENTER, ou use o controle e aperte START");
        locale::add("ghc_nick_done", "PRONTO");
        locale::add("ghc_nick_empty", "DIGITE O SEU NICK");
        locale::add("ghc_nick_keep", "MANTER ESTE NICK SALVO PARA AS PROXIMAS VEZES?");
        locale::add("ghc_nick_yes", "SIM");
        locale::add("ghc_nick_no", "NAO");
        locale::add("ghc_nick_change", "TROCAR NICK"); // profiles.dta's
        script::patchUi(kNickDta);
    }
}
