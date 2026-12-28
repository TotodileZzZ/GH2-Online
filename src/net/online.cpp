#include "net/online.h"

#include "host/input.h"
#include "net/presses.h"
#include "net/rooms.h"
#include "net/udp.h"
#include "runtime/host_clock.h"
#include "settings/settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <iterator>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <utility>

namespace gh2::online
{
    namespace
    {
        // The network device's name, as the log and the seats know it.
        const char *const kDeviceName = "online_p2";

        // Every packet starts with a Header; what follows is by its kind.
        // Both PCs hold it in memory the same way round (x86 and ARM alike).
        constexpr uint32_t kMagic = 0x3248474Fu;      // 'O','G','H','2'
        constexpr uint32_t kFirstMagic = 0x3148474Fu; // 'O','G','H','1', the first version's
        constexpr uint8_t kVersion = 5u;
        enum Kind : uint8_t
        {
            kStatus, // a Status, then `count` presses
            kSong,   // a SongHead, then `count` records
            kAsk,    // an Ask
            kBlock,  // a BlockHead, then `count` bytes
            kLook,   // nothing: who is hosting?
            kHosting, // a Hosting, to one who asks that
        };
        struct Header
        {
            uint32_t magic;
            uint8_t version, kind;
            uint16_t count;
            uint32_t session;     // the sender's run of the game
            uint32_t peerSession; // and the one it hears, 0 for none yet
        };
        enum Flag : uint8_t
        {
            kEngaged = 1u << 0, // in the lobby
            kPad = 1u << 1,     // its player's controller is a gamepad
            kLeaving = 1u << 2, // the game is closing
            kInSong = 1u << 3,  // on a song's own screen, played or paused
            kGetting = 1u << 4, // what the other's player picked, before it takes that
            kSecond = 1u << 5,  // its player is P2 in the lobby, not P1,
            kReady = 1u << 6,   // and sits there, in no song of their own (share)
            kGaveUp = 1u << 7,  // turned over each time they give up a song
        };
        // Where the sender is, said again and again, so none has to arrive.
        struct Status
        {
            Header head;
            double sent, echo, held; // PeerClock::answer's: the sender's now, the last it heard, and how long ago
            net::StartLine::Word line;
            Setup setup; // of the song it is on
            uint32_t first, have;    // of the presses: sent before these, and heard;
            uint32_t taken, refused; // and net::Pressed's, once the game had them
            char name[20];           // null-padded, as settings' player_name
            uint8_t flags, why;      // `refused` was, a Refused
            uint16_t screen;         // it is on, 0 as one changes or loads
        };
        static_assert(sizeof(Header) == 16u && sizeof(Status) == 144u);
        struct SongHead
        {
            Header head;
            uint16_t song, peerSong; // StartLine's
            uint32_t first, have;    // of the records
        };
        static_assert(sizeof(SongHead) == 28u);
        // P2's PC wants a song's files: which song's, and what of them has
        // come. Said until all has.
        struct Ask
        {
            Header head;
            uint32_t number; // which of its asks, from 1
            char key[36];    // null-padded
            net::Came came;
        };
        static_assert(sizeof(Ask) == 208u);
        // P1's answer to that: a block of them, or a word.
        enum Word : uint32_t
        {
            kBytes,
            kSoon,      // they are being read
            kNoMore,    // they cannot be had,
            kCancelled, // or P1 would not wait
        };
        struct BlockHead
        {
            Header head;
            uint32_t number, word;
            net::Block block;
        };
        static_assert(sizeof(BlockHead) == 48u);
        // This much of it and of a kLook, the same in every version, so one
        // is known for what it is by any other.
        struct Hosting
        {
            Header head;
            char name[20]; // the host's, null-padded
            uint32_t taken; // 1 with another player there, or in a song
        };
        static_assert(sizeof(Hosting) == 40u);

        // A datagram that crosses any link whole, a VPN's own heads around it
        // too: ZeroTier splits one much longer in two, which some links lose
        // every time.
        constexpr size_t kPacket = 1200u;
        constexpr size_t kPresses = 16u, kRecords = 96u;
        static_assert(sizeof(Status) + kPresses * sizeof(net::Press) <= kPacket);
        static_assert(sizeof(SongHead) + kRecords * sizeof(net::Record) <= kPacket);
        static_assert(sizeof(BlockHead) + net::kBlockBytes <= kPacket);

        // How often each goes with nothing new to say, and with something the
        // peer has yet to say it has, ms.
        constexpr double kStatusEvery = 50.0, kStatusAgain = 15.0, kSongAgain = 15.0;
        // For this long that a press of the peer's was taken is news.
        constexpr double kTakenNews = 200.0;
        // Unheard from this long, the peer is gone.
        constexpr double kSilent = 6000.0;
        // How often who is hosting is asked.
        constexpr double kLookEvery = 500.0;
        // The longest wait for a peer that is there to load a song too and
        // come to its start line, for it may not be on its way at all.
        constexpr double kLongestWait = 45000.0;
        // Nor is one that has been on a menu this long by then.
        constexpr double kStillOnMenu = 5000.0;
        // What the peer last said of its menu is what it is on now.
        constexpr double kFresh = 1000.0;
        // The most blocks one host poll sends, so a frame is not held up.
        constexpr int kBlocks = 512;
        // A song's files are not coming once nothing is said of them for
        // this long, ms; and with all of them there, P2's PC still says so
        // for this long after the last block, which may not know it.
        constexpr double kNoFiles = 10000.0, kAllThere = 1000.0;

        // The host's thread polls and the game's plays, so all of what
        // follows is under this. Taken before input's and the scripted
        // devices' own, never inside them.
        std::mutex s_mutex;
        net::UdpSocket s_sock;
        std::atomic<bool> s_active{false};
        std::atomic<bool> s_sharing{false}; // both in the lobby
        int s_localSeat = 0; // this PC's player's in the lobby, 0 for P1,
        int s_pinSeat = 1;   // and the remote's, the other
        // Where the peer is: the last PC this one's player had to do with, or
        // settings' own to begin with, if it has one.
        net::Address s_to;
        std::optional<net::Address> s_known; // settings'
        uint16_t s_port = 0u;                // where any other PC listens
        uint64_t s_in = 0, s_out = 0;
        uint32_t s_session = 0u;
        // The lobby is on while a PC is in Multiplayer (host, join). Only then
        // is the remote pinned to a seat, and only once the peer is in it too
        // does it play there: so each PC drives its own menu until both are.
        std::atomic<bool> s_engaged{false};
        net::Rooms s_rooms; // to join
        bool s_looking = false;
        double s_lookedAt = 0.0;
        bool s_first = false;   // on Multiplayer's first screen, or on the way there
        bool s_alone = false;   // in a song the other is not in
        bool s_ready = false;   // to share the menus, as share() has it
        bool s_gaveUp = false;  // Flag's, as this PC says it
        bool s_theyGaveUp = false; // the other player, the song the two are on
        std::string s_localName; // this PC's player's, for the peer to show
        bool s_localPad = false;
        bool s_otherVersion = false; // the peer's, said once

        // The peer, as it last told: nothing of it holds once its game has
        // been started over, which its session tells.
        struct Peer
        {
            uint32_t session = 0u, before = 0u; // this run, and the last one
            double heard = 0.0;                 // when anything last came from it
            double sent = 0.0, sentAt = 0.0;    // its newest Status: on its clock, and here
            std::string name;
            bool engaged = false, pad = false, leaving = false;
            bool ours = false;  // what it says is to this PC, not to another it was with
            int seat = 0;       // its player's in the lobby
            bool ready = false; // as this PC's s_ready
            uint16_t screen = 0u;   // it is on, 0 as one changes or loads
            bool inSong = false;    // a song's own
            double menuSince = 0.0; // since when on menus, 0 for not
            uint32_t taken = 0u, refused = 0u; // of this PC's presses
            bool getting = false; // what this PC's player picked
            bool gaveUp = false;  // Flag's
            Setup setup{};
        };
        Peer s_peer;
        net::PeerClock s_clock;

        // The song on its way: P2's PC's nth ask, or P1's of that number.
        struct Moving
        {
            uint32_t number = 0u;
            Parcel is;
            double heard = 0.0; // when the other PC last said anything of it
            std::shared_ptr<net::ParcelIn> in; // P2's
            std::unique_ptr<net::ParcelOut> out; // P1's
        };
        Moving s_moving;
        uint32_t s_asks = 0u; // this PC's so far
        // The peer's pick: this PC is getting it, it is to be refused for
        // that, and why the last one was. And why the peer's PC refused this
        // PC's player's, until told.
        bool s_getting = false;
        Refused s_refusing = Refused::kNoWord, s_refusedWhy = Refused::kNoWord, s_pickRefused = Refused::kNoWord;

        // What each player holds in the menus (net/presses.h).
        net::Pressing s_pressing;
        net::Sending<net::Press> s_pressesOut;
        net::Receiving<net::Press> s_pressesIn;
        net::Pressed s_pressed;
        uint16_t s_deviceHolds = 0u;
        double s_takenAt = -1e9; // when the peer's last was, which it may wait to hear
        uint16_t s_screen = 0u;  // the one this PC is on, 0 as one changes or loads
        bool s_inSong = false;   // a song's own
        net::Apart s_apart, s_menusApart;
        double s_apartFor = 0.0; // on another than the peer
        double s_outSince = 0.0; // on Multiplayer's with the peer out (menusApart)

        // The song.
        net::StartLine s_line;
        net::Sending<net::Record> s_songOut;
        net::Receiving<net::Record> s_songIn;
        Setup s_setup{};
        uint32_t s_songSession = 0u; // the peer it began with
        double s_loadedSince = 0.0;  // with it loaded, waiting for the peer's, 0 if not
        double s_waited = 0.0;       // that long there, for nothing
        double s_waitSince = 0.0;    // at the start line, 0 before it
        double s_statusAt = 0.0, s_songAt = 0.0; // when each last went
        uint32_t s_songHave = 0u;    // what the last one said has come

        // On the game's clock, which --speed runs faster.
        double nowMs()
        {
            return std::chrono::duration<double, std::milli>(ps2x::host_clock::now().time_since_epoch()).count();
        }

        bool there(double now) { return s_peer.session != 0u && !s_peer.leaving && now - s_peer.heard < kSilent; }

        bool send(const void *packet, size_t size)
        {
            if (s_to.ip == 0u)
                return false;
            ++s_out;
            return s_sock.sendTo(s_to, packet, size);
        }

        Header header(Kind kind, size_t count)
        {
            return {kMagic, kVersion, kind, static_cast<uint16_t>(count), s_session, s_peer.session};
        }

        void sendStatus(double now, bool leaving = false)
        {
            char packet[kPacket];
            net::Press presses[kPresses];
            const size_t count = s_pressesOut.copy(presses, kPresses);
            Status s{};
            s.head = header(kStatus, count);
            s.sent = now;
            s.echo = s_peer.sent;
            s.held = s_peer.sent != 0.0 ? now - s_peer.sentAt : 0.0;
            s.line = s_line.word();
            s.setup = s_setup;
            s.first = s_pressesOut.first();
            s.have = s_pressesIn.count();
            // Not ahead of the presses here that were made by then.
            s.taken = s_pressesOut.next() - s.first > count ? presses[count - 1u].after : s_pressed.taken();
            s.refused = s_pressed.refused();
            s_localName.copy(s.name, sizeof(s.name) - 1u);
            s.flags = static_cast<uint8_t>((s_engaged ? kEngaged : 0) | (s_localPad ? kPad : 0) |
                                           (leaving ? kLeaving : 0) | (s_inSong ? kInSong : 0) |
                                           (s_getting ? kGetting : 0) | (s_localSeat == 1 ? kSecond : 0) |
                                           (s_ready ? kReady : 0) | (s_gaveUp ? kGaveUp : 0));
            s.why = static_cast<uint8_t>(s_refusedWhy);
            s.screen = s_screen;
            std::memcpy(packet, &s, sizeof(s));
            std::memcpy(packet + sizeof(s), presses, count * sizeof(net::Press));
            send(packet, sizeof(s) + count * sizeof(net::Press));
            s_statusAt = now;
        }

        void sendRecords(double now)
        {
            char packet[kPacket];
            net::Record records[kRecords];
            const size_t count = s_songOut.copy(records, kRecords);
            const SongHead s{header(kSong, count), s_line.song(), s_line.peerSong(), s_songOut.first(), s_songIn.count()};
            std::memcpy(packet, &s, sizeof(s));
            std::memcpy(packet + sizeof(s), records, count * sizeof(net::Record));
            send(packet, sizeof(s) + count * sizeof(net::Record));
            s_songAt = now;
            s_songHave = s_songIn.count();
        }

        // P2's PC's, whenever there is anything to say of what has come.
        void sendAsk(double now)
        {
            if (!s_moving.in || !s_moving.in->due(now) ||
                (s_moving.is.state == Parcel::kWhole && now - s_moving.heard >= kAllThere))
                return;
            Ask ask{};
            ask.head = header(kAsk, 0u);
            ask.number = s_moving.number;
            s_moving.is.key.copy(ask.key, sizeof(ask.key) - 1u);
            ask.came = s_moving.in->tell(now);
            send(&ask, sizeof(ask));
        }

        bool sendBlock(Word word, const net::Block &block = {}, std::string_view bytes = {})
        {
            char packet[kPacket];
            const BlockHead head{header(kBlock, bytes.size()), s_moving.number, word, block};
            std::memcpy(packet, &head, sizeof(head));
            std::memcpy(packet + sizeof(head), bytes.data(), bytes.size());
            return send(packet, sizeof(head) + bytes.size());
        }

        // P1's PC's, as many as the link takes now.
        void sendBlocks(double now)
        {
            if (s_moving.is.state != Parcel::kMoving || !s_moving.out)
                return;
            for (int n = 0; n < kBlocks; ++n)
            {
                const auto block = s_moving.out->next(now);
                if (!block)
                    return;
                if (!sendBlock(kBytes, *block, s_moving.out->of(*block)))
                {
                    s_moving.out->unsent();
                    return;
                }
            }
        }

        // Nothing more is to come of it, on either PC.
        void giveUp(Refused why)
        {
            s_moving.is.state = Parcel::kRefused;
            s_moving.is.why = why;
            s_moving.in.reset();
            s_moving.out.reset();
        }

        void hearAsk(const Ask &ask, double now)
        {
            if (s_localSeat != 0 || ask.number == 0u || !s_sharing)
                return;
            if (ask.number != s_moving.number)
            {
                // One overtaken by a newer.
                if (ask.number < s_moving.number)
                    return;
                s_moving = {};
                s_moving.number = ask.number;
                s_moving.is.state = Parcel::kAsked;
                s_moving.is.key.assign(ask.key, std::find(std::begin(ask.key), std::end(ask.key), '\0'));
            }
            s_moving.heard = now;
            switch (s_moving.is.state)
            {
            case Parcel::kAsked:
                sendBlock(kSoon);
                break;
            case Parcel::kMoving:
                s_moving.out->hear(now, ask.came);
                if (s_moving.out->whole())
                {
                    s_moving.is.state = Parcel::kWhole;
                    s_moving.out.reset();
                }
                break;
            case Parcel::kRefused:
                sendBlock(s_moving.is.why == Refused::kCancelled ? kCancelled : kNoMore);
                break;
            default:
                break;
            }
        }

        void hearBlock(const BlockHead &head, const char *bytes, double now)
        {
            const bool wants = s_moving.is.state == Parcel::kAsked || s_moving.is.state == Parcel::kMoving;
            if (s_localSeat != 1 || head.number != s_moving.number || !s_moving.in ||
                (!wants && s_moving.is.state != Parcel::kWhole))
                return;
            s_moving.heard = now;
            if (head.word == kNoMore || head.word == kCancelled)
            {
                if (wants)
                    giveUp(head.word == kCancelled ? Refused::kCancelled : Refused::kFailed);
                return;
            }
            if (head.word != kBytes)
                return;
            s_moving.in->take(now, head.block, bytes, head.head.count);
            if (wants && s_moving.in->begun())
                s_moving.is.state = s_moving.in->whole() ? Parcel::kWhole : Parcel::kMoving;
        }

        // The remote's device holding `buttons` from the next host poll.
        void hold(uint16_t buttons)
        {
            if (buttons == s_deviceHolds)
                return;
            s_deviceHolds = buttons;
            setScriptedDevice(kDeviceName, buttons);
        }

        // Whether both are in the lobby now, each player in a seat of their
        // own. A PC says it is ready once the remote's device is in its seat
        // there (host/input.cpp), and so its own player in theirs: whatever
        // is pressed before is nobody's. What either held as it began or
        // ended does nothing on the other's PC.
        void share(double now)
        {
            const bool ready = s_engaged && !s_alone && seatHas(s_pinSeat, kDeviceName);
            if (std::exchange(s_ready, ready) != ready)
                s_statusAt = -1e9; // news
            const bool on = s_ready && there(now) && s_peer.ready && s_peer.ours && s_peer.seat == s_pinSeat;
            if (on == s_sharing)
                return;
            s_sharing = on;
            s_pressesOut.blank();
            s_pressing.begin(s_pressesOut.next());
            s_pressed.begin(s_pressesIn.popped());
            s_moving = {};
            s_getting = s_theyGaveUp = false;
            s_refusing = s_refusedWhy = s_pickRefused = Refused::kNoWord;
            hold(0u);
            std::cerr << "[online] " << (on ? "both players in" : "the other player is out") << std::endl;
        }

        // Another peer, at `at`, or another run of its game: nothing of the
        // last one holds.
        void meet(const net::Address &at, uint32_t session, double now)
        {
            Peer peer;
            peer.session = session;
            peer.before = at == s_to ? s_peer.session : 0u;
            peer.heard = now;
            s_peer = peer;
            s_to = at;
            s_clock.clear();
            s_line.begin(s_session > session); // one of the two, whoever is P1
            s_pressesOut.clear();
            s_pressesIn.clear();
            s_songOut.clear();
            s_songIn.clear();
            share(now); // out, until it says it is in
        }

        void hearStatus(const Status &s, const net::Press *presses, double now)
        {
            // It has heard from this run, not only from the one before.
            const bool toUs = s.head.peerSession == s_session;
            if (toUs && s.echo != 0.0)
                s_clock.answer(now, s.echo, s.held, s.sent);
            // One overtaken on the way has nothing new to say.
            if (s.sent > s_peer.sent)
            {
                // Its first word says only how that stands to begin with.
                const bool gaveUp = (s.flags & kGaveUp) != 0;
                if (std::exchange(s_peer.gaveUp, gaveUp) != gaveUp && s_peer.sent != 0.0 && s_sharing)
                    s_theyGaveUp = true;
                s_peer.sent = s.sent;
                s_peer.sentAt = now;
                s_peer.ours = toUs;
                s_peer.engaged = (s.flags & kEngaged) != 0;
                s_peer.seat = (s.flags & kSecond) != 0 ? 1 : 0;
                s_peer.ready = (s.flags & kReady) != 0;
                s_peer.pad = (s.flags & kPad) != 0;
                if ((s.flags & kLeaving) != 0 && !s_peer.leaving)
                    std::cerr << "[online] the peer closed its game" << std::endl;
                s_peer.leaving = (s.flags & kLeaving) != 0;
                s_peer.name.assign(s.name, std::find(std::begin(s.name), std::end(s.name), '\0'));
                s_peer.setup = s.setup;
                s_peer.screen = s.screen;
                s_peer.inSong = (s.flags & kInSong) != 0;
                s_peer.getting = (s.flags & kGetting) != 0;
                if (s_peer.screen == 0u || s_peer.inSong)
                    s_peer.menuSince = 0.0;
                else if (s_peer.menuSince == 0.0)
                    s_peer.menuSince = now;
                if (toUs)
                    s_line.hear(s.line);
                share(now);
            }
            if (toUs)
            {
                s_pressesOut.acknowledged(s.have);
                s_pressesIn.take(s.first, presses, s.head.count);
                for (; !s_pressesIn.empty(); s_pressesIn.pop())
                    if (s_sharing)
                        s_pressed.arrived(s_pressesIn.front(), s_pressesIn.popped());
                s_peer.taken = std::max(s_peer.taken, s.taken);
                // Told of the one that waits here, not of one long gone.
                if (s.refused > s_peer.refused && s.refused == s_pressing.asked() + 1u &&
                    s.why <= static_cast<uint8_t>(Refused::kFailed))
                    s_pickRefused = static_cast<Refused>(s.why);
                s_peer.refused = std::max(s_peer.refused, s.refused);
            }
        }

        // This PC's player hosts, and nobody is there with them.
        bool open(double now)
        {
            const bool joined = there(now) && s_peer.ours && s_peer.engaged && s_peer.seat == 1;
            return s_engaged && s_localSeat == 0 && s_first && !s_sharing && !joined;
        }

        // One looks for hosts: this PC says so if it is one.
        void answer(const net::Address &from, double now)
        {
            if (!s_engaged || s_localSeat != 0)
                return;
            Hosting hosting{header(kHosting, 0u), {}, open(now) ? 0u : 1u};
            s_localName.copy(hosting.name, sizeof(hosting.name) - 1u);
            s_sock.sendTo(from, &hosting, sizeof(hosting));
        }

        void hearHosting(const net::Address &from, const Hosting &hosting, double now)
        {
            net::Room room;
            room.name.assign(hosting.name, std::find(std::begin(hosting.name), std::end(hosting.name), '\0'));
            room.state = hosting.head.version != kVersion ? net::Room::kUnlike
                         : hosting.taken != 0u            ? net::Room::kTaken
                                                          : net::Room::kOpen;
            room.session = hosting.head.session;
            room.at = from;
            s_rooms.heard(now, std::move(room));
        }

        // Whether that is another PC's player joining this one's.
        bool joins(const Header &head, const char *data, size_t size, double now)
        {
            if (head.magic != kMagic || head.version != kVersion || head.kind != kStatus || size < sizeof(Status) ||
                head.peerSession != s_session || !open(now))
                return false;
            Status s;
            std::memcpy(&s, data, sizeof(s));
            return (s.flags & kEngaged) != 0 && (s.flags & kSecond) != 0;
        }

        void hear(const net::Address &from, const char *data, size_t size, double now)
        {
            uint32_t magic = 0u;
            if (size >= sizeof(magic))
                std::memcpy(&magic, data, sizeof(magic));
            Header head{};
            if (magic == kMagic && size >= sizeof(head))
                std::memcpy(&head, data, sizeof(head));
            // What a PC asks everyone comes back to it too.
            if (head.magic == kMagic && head.session == s_session)
                return;
            if (head.magic == kMagic && (head.kind == kLook || head.kind == kHosting))
            {
                if (head.kind == kLook)
                    answer(from, now);
                else if (Hosting hosting; s_looking && size >= sizeof(hosting))
                {
                    std::memcpy(&hosting, data, sizeof(hosting));
                    hearHosting(from, hosting, now);
                }
                return;
            }
            const bool another = from != s_to;
            if (another && !joins(head, data, size, now))
                return;
            if (magic == kFirstMagic || (head.magic == kMagic && head.version != kVersion))
            {
                if (!s_otherVersion)
                    std::cerr << "[online] the peer runs another version of the game" << std::endl;
                s_otherVersion = true;
                return;
            }
            if (head.magic != kMagic || head.session == 0u || (!another && head.session == s_peer.before))
                return;
            if (another || head.session != s_peer.session)
            {
                meet(from, head.session, now);
                std::cerr << "[online] first packet from " << from.text() << std::endl;
            }
            s_peer.heard = now;
            if (head.kind == kStatus && head.count <= kPresses &&
                size == sizeof(Status) + head.count * sizeof(net::Press))
            {
                Status s;
                net::Press presses[kPresses];
                std::memcpy(&s, data, sizeof(s));
                std::memcpy(presses, data + sizeof(s), head.count * sizeof(net::Press));
                hearStatus(s, presses, now);
            }
            else if (head.kind == kSong && head.count <= kRecords &&
                     size == sizeof(SongHead) + head.count * sizeof(net::Record))
            {
                SongHead s;
                net::Record records[kRecords];
                std::memcpy(&s, data, sizeof(s));
                std::memcpy(records, data + sizeof(s), head.count * sizeof(net::Record));
                // Of the song this PC is on with it, not one before.
                if (head.peerSession == s_session && s.song != 0u && s.song == s_line.peerSong() &&
                    s.peerSong == s_line.song())
                {
                    s_songOut.acknowledged(s.have);
                    s_songIn.take(s.first, records, head.count);
                }
            }
            else if (head.kind == kAsk && size == sizeof(Ask) && head.peerSession == s_session)
            {
                Ask ask;
                std::memcpy(&ask, data, sizeof(ask));
                hearAsk(ask, now);
            }
            else if (head.kind == kBlock && head.count <= net::kBlockBytes && size == sizeof(BlockHead) + head.count &&
                     head.peerSession == s_session)
            {
                BlockHead block;
                std::memcpy(&block, data, sizeof(block));
                hearBlock(block, data + sizeof(block), now);
            }
        }

        void listen(double now)
        {
            char packet[kPacket];
            net::Address from;
            for (int n; (n = s_sock.recv(packet, sizeof(packet), from)) >= 0;)
            {
                ++s_in;
                hear(from, packet, static_cast<size_t>(n), now);
            }
            share(now);
        }

        // Asked of the one settings know, and of everyone on this PC's
        // networks.
        void ask(double now)
        {
            s_rooms.pass(now);
            if (now - s_lookedAt < kLookEvery)
                return;
            s_lookedAt = now;
            const Header look = header(kLook, 0u);
            if (s_known)
                s_sock.sendTo(*s_known, &look, sizeof(look));
            for (const net::Address &all : s_sock.everyone(s_port))
                s_sock.sendTo(all, &look, sizeof(look));
        }

        // Whatever is due.
        void talk(double now)
        {
            const bool news = !s_pressesOut.empty() || now - s_takenAt < kTakenNews || s_loadedSince != 0.0 ||
                              s_line.waiting();
            if (now - s_statusAt >= (news ? kStatusAgain : kStatusEvery))
                sendStatus(now);
            if (s_line.together() && (!s_songOut.empty() || s_songIn.count() != s_songHave) && now - s_songAt >= kSongAgain)
                sendRecords(now);
            const bool moves = s_moving.is.state == Parcel::kAsked || s_moving.is.state == Parcel::kMoving;
            if (moves && now - s_moving.heard >= kNoFiles)
            {
                std::cerr << "[online] a song's files: nothing more heard of them" << std::endl;
                giveUp(Refused::kFailed);
            }
            sendAsk(now);
            sendBlocks(now);
            if (s_looking)
                ask(now);
        }

        // In the lobby from here on, in that seat, the other player in the
        // other.
        void enter(int seat, double now)
        {
            s_localSeat = seat;
            s_pinSeat = 1 - seat;
            s_engaged = s_first = true;
            s_alone = s_looking = false;
            s_outSince = now;
            addScriptedDevice(kDeviceName);
            setScriptedDevicePad(kDeviceName, s_peer.pad);
            s_deviceHolds = 0u;
            pinOnlineSeat(kDeviceName, s_pinSeat);
            share(now);
            sendStatus(now);
        }

        // The song is one with the peer that is there now.
        bool withPeer() { return s_songSession != 0u && s_songSession == s_peer.session; }

        // What differs between the two PCs that would make a song come out
        // different on each.
        void compareSetups()
        {
            constexpr const char *kNames[kSetupItems] = {
                "song",         "mode",        "player 1's difficulty", "player 2's difficulty",
                "P1's pad",     "P2's pad",    "song speed",            "note engine",
                "strum_limit",  "whammy_hold", "star_power_overlap",    "sustain_release_ms"};
            for (int i = 0; i < kSetupItems; ++i)
                if (s_setup[static_cast<size_t>(i)] != s_peer.setup[static_cast<size_t>(i)])
                    std::cerr << "[online] " << kNames[i] << " is " << s_setup[static_cast<size_t>(i)] << " here and "
                              << s_peer.setup[static_cast<size_t>(i)] << " on the other PC: scores may differ" << std::endl;
        }
    }

    bool active() { return s_active; }

    bool inLobby() { return s_engaged; }

    bool sharing() { return s_sharing; }

    void tellName(const std::string &name)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_localName = name;
    }

    std::string peerName()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_peer.name;
    }

    int localSeat()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_ready ? s_localSeat : -1;
    }

    int remoteSeat()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_sharing ? s_pinSeat : -1;
    }

    int awaitedSeat()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_engaged && !s_sharing ? s_pinSeat : -1;
    }

    void init()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        // Any of the others is on: who hosts is each player's choice, in the
        // game.
        if (settings::get(settings::kOnlineMode) == 0)
            return;
        const std::string ip = settings::text(settings::kOnlinePeerIp);
        const uint16_t port = static_cast<uint16_t>(settings::get(settings::kOnlinePort));
        const int peerPort = settings::get(settings::kOnlinePeerPort);
        s_port = peerPort > 0 ? static_cast<uint16_t>(peerPort) : port;
        s_known = net::Address::of(ip, s_port);
        if (!ip.empty() && !s_known)
            std::cerr << "[online] online_peer_ip is no IP address: " << ip << std::endl;
        if (!s_sock.open(port))
            return;
        s_to = s_known.value_or(net::Address{});
        std::random_device random;
        do
            s_session = random();
        while (s_session == 0u);
        s_peer = {};
        s_localName = settings::text(settings::kPlayerName);
        // The socket runs from here (so the peer shows as reachable), but the
        // seat pin and input only come with the lobby.
        s_active = true;
        std::cerr << "[online] listening on :" << port << ", " << (s_known ? "peer " + s_known->text() : "no peer set")
                  << " (delay " << settings::get(settings::kOnlineDelayMs) << " ms)" << std::endl;
    }

    void host()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_active || s_engaged)
            return;
        std::cerr << "[online] lobby on: hosting, as P1" << std::endl;
        enter(0, nowMs());
    }

    bool join(int number)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const net::Room *room = s_rooms.find(number);
        if (!s_active || s_engaged || !room || room->state != net::Room::kOpen)
            return false;
        const double now = nowMs();
        std::cerr << "[online] lobby on: joining " << room->name << " at " << room->at.text() << ", as P2" << std::endl;
        if (s_to != room->at || s_peer.session != room->session)
            meet(room->at, room->session, now);
        enter(1, now);
        return true;
    }

    void leave()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_engaged)
            return;
        s_engaged = s_alone = false;
        pinOnlineSeat("", s_pinSeat);
        removeScriptedDevice(kDeviceName);
        std::cerr << "[online] lobby off" << std::endl;
        const double now = nowMs();
        share(now);
        sendStatus(now);
    }

    void look(bool on)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_active || s_engaged || on == s_looking)
            return;
        s_looking = on;
        s_rooms.clear();
        s_lookedAt = -1e9;
    }

    std::vector<net::Room> rooms()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_rooms.all();
    }

    void poll()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_active)
            return;
        const double now = nowMs();
        listen(now);
        if (s_engaged)
            setScriptedDevicePad(kDeviceName, s_peer.pad);
        if (s_ready)
            s_localPad = hostPad(s_localSeat).padMode;
        talk(now);
    }

    Reading padRead(int port, uint16_t held, net::Menu menu, bool p1s)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        menu.now = nowMs();
        if (s_sharing)
            listen(menu.now);
        if (!s_sharing || (port != s_localSeat && port != s_pinSeat))
            return {held, {}};
        // One of the two asks the other: P1 where they alone choose.
        const bool asks = p1s == (s_localSeat == 0);
        if (port == s_localSeat)
        {
            const net::Answer answer{s_peer.taken, s_peer.refused, s_pressed.caughtUp(s_pressing.asked()),
                                     s_apartFor >= net::kApart, s_pressed.taken(), s_peer.getting};
            if (const auto press = s_pressing.read(menu, held, asks, answer))
            {
                s_pressesOut.push(*press);
                sendStatus(menu.now);
            }
            return {s_pressing.shown(), s_pressing.takePut(), {}};
        }
        const uint32_t taken = s_pressed.taken(), refused = s_pressed.refused();
        menu.getting = s_getting;
        const uint16_t holds = s_pressed.holds(menu, s_pressing, !asks);
        hold(holds);
        if (s_pressed.refused() != refused)
            s_refusedWhy = std::exchange(s_refusing, Refused::kNoWord);
        if (s_pressed.taken() != taken)
        {
            s_takenAt = menu.now;
            sendStatus(menu.now);
        }
        return {holds, s_pressed.takePut(), s_pressed.picks()};
    }

    void gettingPick(bool on)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (on == s_getting || !s_sharing)
            return;
        s_getting = on;
        sendStatus(nowMs());
    }

    void refusePick(Refused why)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_pressed.picks().empty())
            return;
        s_refusing = why;
        s_pressed.refuse();
    }

    std::string pick()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_sharing && s_pressing.asked() != net::kNoPress ? s_pressing.askedWhat() : "";
    }

    bool peerGetting()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_sharing && s_peer.getting;
    }

    Refused takeRefused()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return std::exchange(s_pickRefused, Refused::kNoWord);
    }

    Parcel parcel()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        Parcel is = s_moving.is;
        is.part = is.state == Parcel::kWhole ? 1.0
                  : s_moving.in              ? s_moving.in->part()
                  : s_moving.out             ? s_moving.out->part()
                                             : 0.0;
        return is;
    }

    void askParcel(const std::string &key)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_localSeat != 1 || !s_sharing)
            return;
        const double now = nowMs();
        s_moving = {};
        s_moving.number = ++s_asks;
        s_moving.is.state = Parcel::kAsked;
        s_moving.is.key = key;
        s_moving.heard = now;
        s_moving.in = std::make_shared<net::ParcelIn>();
        sendAsk(now);
    }

    void giveParcel(std::optional<std::string> bytes)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_localSeat != 0 || s_moving.is.state != Parcel::kAsked)
            return;
        if (!bytes || bytes->empty() || bytes->size() > net::kMostParcel)
        {
            giveUp(Refused::kFailed);
            return;
        }
        s_moving.out = std::make_unique<net::ParcelOut>(std::move(*bytes));
        s_moving.is.state = Parcel::kMoving;
        s_moving.heard = nowMs();
    }

    std::shared_ptr<const net::ParcelIn> takeParcel()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_moving.is.state == Parcel::kWhole ? s_moving.in : nullptr;
    }

    void endParcel()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_moving.is.state == Parcel::kNone || s_moving.is.state == Parcel::kRefused)
            return;
        // P1's PC goes on telling the other, which goes on asking.
        giveUp(Refused::kCancelled);
        if (s_localSeat == 1)
            s_moving.is.state = Parcel::kNone;
    }

    double menusApart(const std::string &screen, Where where)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const double now = nowMs();
        s_screen = screen.empty() ? uint16_t(0) : net::screenId(screen);
        s_inSong = where == Where::kSong;
        if (!screen.empty())
            s_first = screen == "multi_screen";
        if (where == Where::kChoosing && std::exchange(s_alone, false))
            share(now);
        const uint16_t there = s_sharing && now - s_peer.sentAt < kFresh ? s_peer.screen : uint16_t(0);
        s_apartFor = s_apart.by(now, s_screen, there);
        if (s_sharing || (s_first && s_localSeat == 0) || where != Where::kChoosing)
            s_outSince = now;
        return std::max(now - s_outSince, s_menusApart.by(now, s_inSong ? uint16_t(0) : s_screen,
                                                          s_peer.inSong ? uint16_t(0) : there));
    }

    int songPlayer()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_engaged ? s_localSeat : -1;
    }

    bool bothLoaded()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const double now = nowMs();
        if (s_sharing)
            listen(now);
        if (!s_sharing)
        {
            s_loadedSince = 0.0;
            return true;
        }
        if (s_loadedSince == 0.0)
        {
            s_loadedSince = now;
            s_line.loaded();
            sendStatus(now);
        }
        talk(now);
        const double waited = now - s_loadedSince;
        const bool elsewhere =
            s_peer.menuSince != 0.0 && now - std::max(s_peer.menuSince, s_loadedSince) >= kStillOnMenu;
        if (!s_line.peerLoaded() && !elsewhere && waited < kLongestWait)
            return false;
        s_waited = s_line.peerLoaded() ? 0.0 : kLongestWait;
        s_loadedSince = 0.0;
        std::cerr << "[online] loaded: " << (s_line.peerLoaded() ? "both" : "this PC's alone") << ", after waiting "
                  << std::lround(waited) << " ms" << std::endl;
        return true;
    }

    void endSong()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_line.over();
    }

    void giveUpSong()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_sharing)
            return;
        s_gaveUp = !s_gaveUp;
        std::cerr << "[online] song: given up here" << std::endl;
        sendStatus(nowMs());
    }

    bool gaveUpSong()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_theyGaveUp;
    }

    void offSong()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_theyGaveUp = false;
    }

    void playAlone()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_alone = s_engaged;
        share(nowMs());
    }

    void beginSong(const Setup &setup)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_line.next();
        s_songOut.clear();
        s_songIn.clear();
        s_songHave = 0u;
        s_setup = setup;
        s_songSession = s_peer.session;
        s_waitSince = 0.0;
        sendStatus(nowMs());
    }

    Line startLine(double &late)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const double now = nowMs();
        listen(now);
        if (s_waitSince == 0.0)
        {
            s_waitSince = now;
            s_line.wait();
            sendStatus(now);
        }
        talk(now);
        const bool gone = !withPeer() || !s_sharing || s_line.peerLeft();
        const std::optional<double> at = gone ? std::nullopt : s_line.go(now, s_clock);
        if (at && now < *at)
            return Line::kWait;
        if (at)
        {
            late = now - *at;
            s_line.went();
            s_waited = 0.0;
            std::cerr << "[online] start: together after " << std::lround(now - s_waitSince) << " ms, "
                      << std::lround(late) << " ms into the frame; the link " << std::lround(s_clock.roundTrip())
                      << " ms there and back" << std::endl;
            compareSetups();
            return Line::kGo;
        }
        if (!gone && s_waited + now - s_waitSince < kLongestWait)
            return Line::kWait;
        s_line.leave();
        s_waited = 0.0;
        std::cerr << "[online] start: alone, the other player " << (gone ? "is out" : "never came") << std::endl;
        return Line::kAlone;
    }

    void record(const net::Record &what)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (withPeer() && !s_line.left())
            s_songOut.push(what);
    }

    void sendSong()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (withPeer() && s_line.together())
            sendRecords(nowMs());
    }

    void receive(std::deque<net::Record> &into)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        listen(nowMs());
        if (withPeer())
            for (; !s_songIn.empty(); s_songIn.pop())
                into.push_back(s_songIn.front());
    }

    bool peerPlaying()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return withPeer() && s_sharing && s_line.together() && s_line.peerIsOn() == s_line.peerSong();
    }

    void shutdown()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_active)
            return;
        // Said a few times over, since none of them is acknowledged.
        for (int i = 0; i < 3; ++i)
            sendStatus(nowMs(), true);
        s_active = s_sharing = false;
        if (s_engaged)
        {
            pinOnlineSeat("", s_pinSeat);
            removeScriptedDevice(kDeviceName);
            s_engaged = false;
        }
        s_sock.close();
        std::cerr << "[online] closed (packets in " << s_in << ", out " << s_out << ")" << std::endl;
    }
}
