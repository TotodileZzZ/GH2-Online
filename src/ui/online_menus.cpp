#include "ui/online_menus.h"

#include "dta.h"
#include "gameplay/online/online_song.h"
#include "guest.h"
#include "guest/data_array.h"
#include "hook.h"
#include "milo/layout.h"
#include "net/online.h"
#include "runtime/host_clock.h"
#include "script.h"
#include "settings/settings.h"
#include "ui/hud_messages.h"
#include "ui/online_songs.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace gh2::online_menus
{
    namespace
    {
        const Addresses *s_addresses = nullptr;
        uint32_t s_ui = 0u;                       // the UIManager, once it polls
        constexpr uint32_t kUiTransition = 0x28u; // 0 but while a screen changes
        constexpr uint32_t kUiScreen = 0x40u;     // the UIScreen up
        constexpr uint32_t kScreenPanel = 0x34u;  // its focused UIPanel
        constexpr uint32_t kPanelDir = 0x04u;     // that one's PanelDir
        constexpr uint32_t kDirFocus = 0x210u;    // and its focused UIComponent
        constexpr uint32_t kConfigMode = 0x3cu;   // GameConfig's mode, a Symbol

        struct UiPollTag;
        void onUiPoll(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            s_ui = GPR_U32(ctx, 4);
        }

        std::string text(uint8_t *rdram, uint32_t symbol)
        {
            return symbol != 0u ? reinterpret_cast<const char *>(getMemPtr(rdram, symbol)) : "";
        }

        // The game's mode, as gamecfg has it: multi_coop, multi_vs, multi_fo.
        std::string mode(uint8_t *rdram)
        {
            const uint32_t config = load<uint32_t>(rdram, s_addresses->theGameConfig);
            return config != 0u ? text(rdram, load<uint32_t>(rdram, config + kConfigMode)) : "";
        }

        // Multiplayer's menus, from its mode to its song: what kind of thing
        // is chosen on each (dta/online_menus.dta), and whether P1 chooses it
        // alone.
        struct Menu
        {
            const char *screen, *kind;
            bool p1s;
        };
        constexpr Menu kMenus[] = {
            {"multi_screen", "button", true},
            {"multi_coop_venue_screen", "venue", true},
            {"multi_vs_venue_screen", "venue", true},
            {"multi_fo_venue_screen", "venue", true},
            {"multi_coop_selsong_screen", "song", true},
            {"multi_vs_selsong_screen", "song", true},
            {"multi_fo_selsong_screen", "song", true},
            {"multi_fo_seldiff_screen", "button", true},
            {"selpart_screen", "part", false},
            {"multi_coop_seldiff_screen", "difficulty", false},
            {"multi_vs_seldiff_screen", "difficulty", false},
            {"multi_sel_character_screen", "character", false},
            {"multi_sel_guitar_screen", "guitar", false},
        };
        // The song, and a song's own screens: it, or its pause and what that
        // opens.
        constexpr const char *kPlaying = "game_screen";
        constexpr const char *kPauses[] = {"multi_pause_controller_screen", "lefty_restart_screen",
                                           "ghc_pause_controllers_screen", "photo_screen"};
        bool songs(const std::string &screen)
        {
            return screen == kPlaying || screen.starts_with("pause_") ||
                   std::find(std::begin(kPauses), std::end(kPauses), screen) != std::end(kPauses);
        }
        // Multiplayer's first, where a host waits, and the one it is opened
        // from; and red, of HostPad::menu.
        constexpr const char *kFirst = "multi_screen", *kMain = "main_screen";
        constexpr uint16_t kRed = 0x2000u;
        // Where nothing is chosen.
        bool loads(const std::string &screen) { return screen == "loading_screen" || screen == "meta_loading_screen"; }

        // The screen up. The venue's and the song's take turns with a second,
        // for another game's map or setlist (dta/multiplayer.dta): the PCs
        // may be on either of the two, which is one menu.
        std::string screenUp(uint8_t *rdram)
        {
            const uint32_t screen = load<uint32_t>(rdram, s_ui + kUiScreen);
            const std::string name = screen != 0u ? text(rdram, load<uint32_t>(rdram, screen + milo::object::kName)) : "";
            const char *step = name == "ghc_qp_venue_twin_screen"        ? "_venue_screen"
                               : name == "ghc_multi_selsong_twin_screen" ? "_selsong_screen"
                                                                         : nullptr;
            return step ? mode(rdram) + step : name;
        }

        // Whether the screen's panel has anything focused.
        bool focused(uint8_t *rdram)
        {
            uint32_t at = load<uint32_t>(rdram, s_ui + kUiScreen);
            for (const uint32_t next : {kScreenPanel, kPanelDir, kDirFocus})
                at = at != 0u ? load<uint32_t>(rdram, at + next) : 0u;
            return at != 0u;
        }

        // What passes between here and dta/online_menus.dta: what it finds
        // under a cursor, and the words of what it is to put there.
        std::string s_at;
        std::vector<std::string> s_want;

        std::string under(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, const std::string &menu)
        {
            s_at.clear();
            script::runKept(rdram, ctx, runtime, "{ghc_online_is {ghc_online_at " + menu + "}}");
            // A custom song, last of its words, by a name both PCs have.
            const size_t last = s_at.find_last_of(' ') + 1u;
            return s_at.substr(0u, last) + online_songs::shared(s_at.substr(last));
        }

        void put(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, const std::string &menu, const std::string &at)
        {
            std::istringstream words(at);
            s_want.clear();
            for (std::string word; words >> word;)
                s_want.push_back(online_songs::here(word));
            script::runKept(rdram, ctx, runtime, "{ghc_online_put " + menu + "}");
        }

        script::Node want(const script::Call &call)
        {
            const size_t n = call.index(1);
            const std::string word = n < s_want.size() ? s_want[n] : "";
            if (!word.empty() && word.find_first_not_of("0123456789") == std::string::npos)
                return {static_cast<uint32_t>(std::strtoul(word.c_str(), nullptr, 10)), script::kInt};
            return call.word(word);
        }

        // MultiCharSelPanel's list of characters (+0x74) and each player's
        // place in it (+0x54, a vector), which a strum goes on from
        // (CharNavigate, 0x1364e0). Its Hmx::Object, as script finds it, is a
        // virtual base 0x7c in.
        script::Node browse(const script::Call &call)
        {
            const uint32_t object = call.object(1), player = static_cast<uint32_t>(call.index(2));
            const std::string character = call.symbol(3);
            if (object == 0u || player > 1u)
                return {};
            const uint32_t panel = object - 0x7cu;
            const guest::DataArray list(call.rdram, load<uint32_t>(call.rdram, panel + 0x74u));
            for (int i = 0; i < list.size(); ++i)
                if (list.node(i).type() == script::kSymbol && text(call.rdram, list.node(i).value()) == character)
                    store<uint32_t>(call.rdram, load<uint32_t>(call.rdram, panel + 0x54u) + player * 4u,
                                    static_cast<uint32_t>(i));
            return {};
        }

        // GuitarSelectPanel's guitar and finish for each player (+0x40, a
        // vector of 16 bytes each, the two Symbols last), which its script
        // can only read. Its Hmx::Object is 0x50 in.
        script::Node hold(const script::Call &call)
        {
            const uint32_t object = call.object(1), player = static_cast<uint32_t>(call.index(2));
            const script::Node guitar = call.arg(3), finish = call.arg(4);
            if (object == 0u || player > 1u || guitar.type != script::kSymbol || finish.type != script::kSymbol)
                return {};
            const uint32_t data = load<uint32_t>(call.rdram, object - 0x50u + 0x40u) + player * 0x10u;
            store<uint32_t>(call.rdram, data + 0x8u, guitar.value);
            store<uint32_t>(call.rdram, data + 0xcu, finish.value);
            return {};
        }

        // How long the PCs are on different menus before they are brought
        // together: longer than one takes to follow the other.
        constexpr double kApartMs = 4000.0;
        // How long P2 is told the host is gone for, with nothing to press,
        // before they are out of the lobby too.
        constexpr double kGoneMs = 3000.0;
        constexpr const char *kHostGone = "HOST VAZOU, VOLTANDO AO MENU";
        // How long Start is held in a song before its player is told what
        // that does, and before it is done. A tap is nothing: the song does
        // not stop on one PC for the other's player to pause it.
        constexpr double kHoldTold = 600.0, kHoldDone = 2500.0;

        double nowMs()
        {
            return std::chrono::duration<double, std::milli>(ps2x::host_clock::now().time_since_epoch()).count();
        }

        // What P2 holds since a menu where P1 chooses, which does nothing on
        // either PC, nor as a menu of their own comes up next.
        uint16_t s_kept = 0u;
        HostPad s_held; // held()'s
        // What this PC's player holds, whoever's choice it is; and what the
        // other's has picked that is not under the cursor here.
        uint16_t s_own = 0u;
        std::string s_picked;
        bool s_plugged = true; // their controller, in the song
        double s_startSince = 0.0; // Start held there since then, 0 for not
        bool s_startTold = false;  // and what it does, said
        // The lobby: whether the other player is in it now, and has been, and
        // whether this PC's is P2, in a host's. P2 on their way out of it was
        // told why, or knows, it being their own red.
        bool s_with = false, s_met = false, s_guest = false, s_told = false;
        // When P2 is out of it, the host being gone, 0 for not at all; and
        // what is to be said once both are back where they choose the mode.
        double s_outAt = 0.0;
        std::string s_later;

        std::string other() { return online::peerName().empty() ? "PLAYER 2" : online::peerName(); }

        // The screen up as the game reads a pad.
        struct Up
        {
            std::string name;
            const Menu *menu = nullptr; // Multiplayer's, if it is one of those
            bool still = false;         // not changing
            bool taking = false;        // presses
        };

        // Whether this PC's player gives the song up, Start `held` or not:
        // `pressed` as it goes down. Once it is won or lost there is nothing
        // to give up.
        bool givesUp(bool held, bool pressed, int place)
        {
            if (!held || !online_song::playing())
                s_startSince = 0.0;
            else if (pressed)
                s_startSince = nowMs();
            if (s_startSince == 0.0)
            {
                s_startTold = false;
                return false;
            }
            const double ms = nowMs() - s_startSince;
            if (ms >= kHoldTold && !std::exchange(s_startTold, true))
                askHudMessage(place, "ghc_online_hold");
            if (ms < kHoldDone)
                return false;
            s_startSince = 0.0;
            return true;
        }

        // A song's screen with both players in the lobby: nothing pressed
        // there is the other PC's. Whether this one's player gives it up.
        bool songRead(uint8_t *rdram, int port, HostPad &pad, const Up &up)
        {
            online::padRead(port, 0u, {0.0, net::screenId(up.name), !up.still, up.taking, "", false}, false);
            if (port != online::songPlayer())
            {
                pad.holdMenu(0u);
                return false;
            }
            const uint16_t was = std::exchange(s_own, pad.menu);
            const bool plugged = seatPlugged(port), hadOne = std::exchange(s_plugged, plugged);
            bool gives = false;
            if (up.name == kPlaying)
            {
                const int place = mode(rdram) == "multi_coop" ? kHudBand : port;
                if (hadOne && !plugged)
                    askHudMessage(place, "ghc_online_unplugged");
                gives = givesUp((s_own & pad::kStart) != 0u, (s_own & ~was & pad::kStart) != 0u, place) && up.still;
                pad.holdMenu(static_cast<uint16_t>(pad.menu & ~pad::kStart));
            }
            s_held = pad;
            return gives;
        }

        // Any other.
        void menuRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, int port, HostPad &pad, const Up &up)
        {
            const bool p1s = up.menu ? up.menu->p1s : !loads(up.name);
            const bool ours = port == online::songPlayer();
            if (ours)
            {
                s_own = pad.menu;
                s_plugged = true;
            }
            if (port == 1)
            {
                s_kept = static_cast<uint16_t>((s_kept | (p1s ? 0xffffu : 0u)) & pad.menu);
                pad.holdMenu(static_cast<uint16_t>(pad.menu & ~s_kept));
            }
            // What a song ends on may have nothing under a cursor, as its
            // breakdown, which a strum held scrolls.
            const std::string kind = up.menu ? up.menu->kind : "button", which = kind + " " + std::to_string(port);
            const bool any = kind != "button" || focused(rdram);
            const bool theirs = up.menu ? port == 0 || !p1s : port == 0 && p1s && any;
            const std::string at = theirs && any && up.taking ? under(rdram, ctx, runtime, which) : "";
            const online::Reading reading =
                online::padRead(port, pad.menu, {0.0, net::screenId(up.name), !up.still, up.taking, at, theirs}, p1s);
            pad.holdMenu(reading.held);
            if (port == 0)
                s_held = pad;
            if (!reading.put.empty())
                put(rdram, ctx, runtime, which, reading.put);
            if (!ours)
                s_picked = reading.picks;
            if (port == 1)
                online_songs::poll(s_own, s_picked);
        }
    }

    HostPad held(const HostPad &now) { return online::inLobby() ? s_held : now; }

    void padRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, int port, HostPad &pad)
    {
        if (s_ui == 0u || !online::inLobby())
        {
            s_kept = 0u;
            if (port == 0)
                s_held = pad;
            if (std::exchange(s_guest, false) && !s_told)
                online_songs::say("HOST VAZOU");
            s_with = s_met = s_told = false;
            s_outAt = s_startSince = 0.0;
            s_later.clear();
            return;
        }
        const EntryArgs args(ctx);
        Up up;
        up.name = screenUp(rdram);
        const auto found = std::find_if(std::begin(kMenus), std::end(kMenus), [&](const Menu &m) { return up.name == m.screen; });
        up.menu = found != std::end(kMenus) ? &*found : nullptr;
        // UIManager::Handle (0x215660) drops a press while a screen changes
        // and while a picked button flashes.
        up.still = !up.name.empty() && load<uint32_t>(rdram, s_ui + kUiTransition) == 0u;
        up.taking = up.still && static_cast<uint32_t>(runtime->callGuestFunction(
                                    rdram, ctx, s_addresses->uiManagerInComponentSelect, {s_ui})) == 0u;
        const online::Where where = up.menu          ? online::Where::kChoosing
                                    : songs(up.name) ? online::Where::kSong
                                                     : online::Where::kElsewhere;
        const double apart =
            port == 0 ? online::menusApart(up.still && !loads(up.name) ? up.name : "", where) : 0.0;
        const bool with = online::sharing(), ours = port == online::songPlayer();
        s_guest = online::songPlayer() == 1;
        s_met = s_met || with;
        if (up.name == kFirst && up.still && !s_later.empty())
            online_songs::say(std::exchange(s_later, {}));
        // P2 is told once they are there: the two may find each other while
        // the main menu is still up.
        if (up.name != kMain && std::exchange(s_with, with) != with && up.name == kFirst && (with || !s_guest))
            online_songs::say(s_guest ? "CONECTADO!" : other() + (with ? " ENTROU" : " SAIU"));
        // Where P1 chooses, P2's red is theirs all the same on the first.
        const uint16_t pressed = ours ? static_cast<uint16_t>(pad.menu & ~s_own) : uint16_t(0);
        const bool leaves = s_guest && up.name == kFirst && up.taking && (pressed & kRed) != 0u;
        bool gives = false;
        if (!with)
        {
            s_kept = 0u;
            if (ours)
                s_held = pad;
            s_own = ours ? pad.menu : s_own;
        }
        else if (where == online::Where::kSong)
        {
            gives = songRead(rdram, port, pad, up);
        }
        else
        {
            menuRead(rdram, ctx, runtime, port, pad, up);
            // P1's red there is off the lobby, and takes only P1: P2 is told
            // the host is gone, and follows.
            if (s_guest && port == 0 && up.name == kFirst)
                pad.holdMenu(static_cast<uint16_t>(pad.menu & ~kRed));
        }

        // A host P2 had, gone from a menu: they may be back in a moment, but
        // not for long.
        if (with && std::exchange(s_outAt, 0.0) != 0.0)
            online_songs::unsay(kHostGone);
        else if (!with && s_guest && s_met && s_outAt == 0.0 && where == online::Where::kChoosing && up.taking)
        {
            std::cerr << "[online] menus: the host is gone, on " << up.name << std::endl;
            s_outAt = nowMs() + kGoneMs;
            online_songs::say(kHostGone, 2.0 * kGoneMs);
        }
        if (s_outAt != 0.0)
            pad.holdMenu(0u);

        const bool parted = apart >= kApartMs && up.taking, out = s_outAt != 0.0 && nowMs() >= s_outAt && up.taking;
        if (leaves || out || (parted && s_guest && !with))
        {
            online_songs::unsay(kHostGone);
            if (!leaves && !out)
            {
                std::cerr << "[online] menus: no host here, out from " << up.name << std::endl;
                online_songs::say("O HOST NAO RESPONDEU");
            }
            s_told = true;
            s_outAt = 0.0;
            pad.holdMenu(static_cast<uint16_t>(pad.menu & ~kRed));
            script::runKept(rdram, ctx, runtime, leaves ? "{ghc_back} {ghc_online_out}" : "{ghc_online_out}");
        }
        else if (gives)
        {
            online::giveUpSong();
            s_later = "VOCE DESISTIU DA MUSICA";
            script::runKept(rdram, ctx, runtime, "{ghc_online_give_up}");
        }
        else if (online::gaveUpSong() && where == online::Where::kChoosing)
        {
            online::offSong(); // as they were by themselves
        }
        else if (online::gaveUpSong() && up.taking && !loads(up.name) &&
                 (where != online::Where::kSong || online_song::playing()))
        {
            // Off it with them; one won or lost by then, off its results.
            std::cerr << "[online] song: given up by the other player, off " << up.name << std::endl;
            online::offSong();
            s_later = other() + " DESISTIU DA MUSICA";
            script::runKept(rdram, ctx, runtime,
                            where == online::Where::kSong ? "{ghc_online_give_up}" : "{ghc_online_meet TRUE}");
        }
        else if (parted && up.name != kFirst)
        {
            std::cerr << "[online] menus: without the other PC's, back to Multiplayer's from " << up.name << std::endl;
            if (!with)
                online_songs::say(other() + " SAIU");
            script::runKept(rdram, ctx, runtime, up.menu ? "{ghc_online_meet FALSE}" : "{ghc_online_meet TRUE}");
        }
        args.restore(ctx);
    }

    void install(PS2Runtime &runtime, const Addresses &addresses)
    {
        s_addresses = &addresses;
        EntryHook<UiPollTag>::install(runtime, addresses.uiManagerPoll, onUiPoll);
        // {ghc_online_is <text>}, {ghc_online_want <n>}: s_at, and s_want's
        // nth, a number as one.
        script::addCommand("ghc_online_is", [](const script::Call &call) {
            s_at = call.text(1);
            return script::Node{};
        });
        script::addCommand("ghc_online_want", want);
        // {ghc_online_browse <panel> <player> <character>},
        // {ghc_online_hold <panel> <player> <guitar> <finish>}.
        script::addCommand("ghc_online_browse", browse);
        script::addCommand("ghc_online_hold", hold);
        online_songs::install();
        script::patchUi(kOnlineMenusDta);
        if (settings::get(settings::kOnlineMode) != 0)
            script::patchUi("{ghc_online_notices}");
    }
}
