#pragma once

// Two-player online over a LAN or ZeroTier. One player hosts and is P1, on
// both PCs; the other picks them out of who is hosting (net/rooms.h) and is
// P2. Each PC keeps its own player in their seat, and the other's sits in the
// other seat as a network device (host/scripted_devices.cpp), pressing in
// this PC's menus what they press in their own (net/presses.h,
// ui/online_menus.h). A song is not played through that device: what each
// player did, and when in the song, goes over as records (net/timeline.h),
// taken down on one PC and replayed on the other by gameplay/online/. A song
// P1 picks and P2's PC has not goes over too, a block at a time
// (net/parcel.h). Configured from settings.ini's [online] section.

#include "net/parcel.h"
#include "net/presses.h"
#include "net/rooms.h"
#include "net/timeline.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gh2::online
{
    // Read [online]; unless it is off, bind the socket. Call once when input
    // opens.
    void init();
    // Each host poll, before syncScriptedDevices(): whatever the peer has
    // sent, and whatever is due to it.
    void poll();
    void shutdown();
    bool active();
    // The lobby, each PC's by its own player's choice as they open Multiplayer
    // (ui/dta/main_menu.dta): they host, and wait there for whoever joins; or
    // they join a host of rooms(), false for one no longer there to join. The
    // other player is pinned to the seat that leaves, and plays in it once the
    // two PCs have found each other. Out of the lobby each PC drives its own
    // menus again.
    void host();
    bool join(int room);
    void leave();
    bool inLobby();
    // Who is hosting, for as long as this PC looks for them: until told not
    // to, or in the lobby.
    void look(bool on);
    std::vector<net::Room> rooms();
    // This PC's player's seat in the lobby once they sit in it, else -1; and
    // the other's while both are in, else -1.
    int localSeat();
    int remoteSeat();
    // The other's while the lobby is on and they are not in it yet, else -1:
    // no mode starts until they are, or the two PCs would be on different
    // screens.
    int awaitedSeat();
    // Each player goes by one name on both PCs: this PC's by what it shows
    // for them, told to the peer, and the other's by what the peer tells, ""
    // until it has.
    void tellName(const std::string &name);
    std::string peerName();

    // The game's thread, as it reads a player's pad (ui/online_menus.h) while
    // both players are in the lobby: `held` is what that port holds as a menu
    // takes it (HostPad::menu), on the `menu` up (net/presses.h), where P1
    // alone chooses, `p1s`, or both do.
    struct Reading
    {
        uint16_t held = 0; // what the game is to read there instead,
        std::string put;   // and to put under their cursor, "" for nothing
        // What the other player has picked there, while it is not under this
        // PC's cursor: it may not be there to put.
        std::string picks;
    };
    bool sharing();
    Reading padRead(int port, uint16_t held, net::Menu menu, bool p1s);
    // Each frame of the lobby, first of all: this PC is on `screen`, "" as one
    // changes or loads: one of Multiplayer's menus, from its mode to its song;
    // a song's own, played or paused; or any other, as its results. How long
    // the two PCs have been on menus and not the same one, ms; or this one on
    // Multiplayer's with the other player out, but for a host's on the first,
    // which is where they wait.
    enum class Where
    {
        kChoosing,
        kSong,
        kElsewhere,
    };
    double menusApart(const std::string &screen, Where where);

    // ---- What one player picks and the other's PC has not (ui/online_songs.h) ----

    // Why a pick was refused, as the other player's PC says it.
    enum class Refused : uint8_t
    {
        kNoWord,    // it came too late, as any press may
        kLacks,     // that PC has not got it
        kCancelled, // one of the players would not wait for it
        kFailed,    // it never came, or could not be kept
    };
    // Of Reading::picks: this PC is getting it, and the two wait for as long
    // as that takes; or it never will have it.
    void gettingPick(bool on);
    void refusePick(Refused why);
    // What this PC's player has picked, while the other PC is yet to take
    // it, "" for nothing; whether that one is getting it; and, once, why the
    // last pick was refused.
    std::string pick();
    bool peerGetting();
    Refused takeRefused();

    // The song on its way, one at a time: P2's PC asks for it by its key, and
    // P1's gives all its bytes, or none.
    struct Parcel
    {
        enum State : uint8_t
        {
            kNone,
            kAsked,   // for, and not given yet
            kMoving,
            kWhole,   // all there
            kRefused, // it is not to be had, or no more
        };
        State state = kNone;
        std::string key;
        double part = 0.0; // of it that is there, from 0 to 1
        Refused why = Refused::kNoWord;
    };
    Parcel parcel();
    void askParcel(const std::string &key);            // P2's
    void giveParcel(std::optional<std::string> bytes); // P1's, once asked
    std::shared_ptr<const net::ParcelIn> takeParcel(); // P2's, once whole
    void endParcel(); // either's, that its player will not wait for, or is done with

    // ---- A song both PCs play, for the game's thread (gameplay/online/) ----

    // What has to be the same on both PCs for a song to come out the same on
    // both, by index. The names' are hashes.
    enum SetupItem
    {
        kSetupSong,
        kSetupMode,
        kSetupDifficulty1,
        kSetupDifficulty2,
        kSetupPad1, // each player's controller, a gamepad
        kSetupPad2,
        kSetupSpeed,
        kSetupEngine, // whose notes' judging (gameplay/engine/note_engine.h)
        kSetupStrumLimit,
        kSetupWhammyHold,
        kSetupOverlap,
        kSetupSustainRelease,
        kSetupItems,
    };
    using Setup = std::array<int32_t, kSetupItems>;

    // Which player is this PC's, 0 or 1, in the lobby, though the other be
    // gone from it; else -1.
    int songPlayer();
    // Each frame of the loading screen once a song is loaded here: whether it
    // is on the other PC too, or that one is not coming.
    bool bothLoaded();
    // The song's players are set up, or set up again to play it over.
    void beginSong(const Setup &setup);
    // Each frame at its start line, until it answers other than kWait: kGo
    // the moment both PCs agreed on, `late` ms ago; or kAlone, the peer gone
    // or never here.
    enum class Line
    {
        kWait,
        kGo,
        kAlone,
    };
    Line startLine(double &late);
    // What this PC's player does next, kept from beginSong on for the peer to
    // have off the line; all of it so far sent now rather than at the next
    // host poll; and what the peer's has done since last asked, added to
    // `into`.
    void record(const net::Record &what);
    void sendSong();
    void receive(std::deque<net::Record> &into);
    // The peer is still there, on this same song.
    bool peerPlaying();
    // The song is over, or left, or about to start over.
    void endSong();
    // This PC's player gives up the song the two play, for both. And whether
    // the other has, until this PC is off it too, on the way back to where
    // they choose the next, or was off it already.
    void giveUpSong();
    bool gaveUpSong();
    void offSong();
    // The song on here is this PC's alone from now on, the other player gone
    // from it or never in it. The two PCs share nothing until this one is back
    // on Multiplayer's menus: its player has the pause and the results to
    // themselves, and the other, back in the lobby, waits for them there.
    void playAlone();
}
