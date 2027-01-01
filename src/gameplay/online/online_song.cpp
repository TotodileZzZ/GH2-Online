// online_song: a song both online PCs play.
//
// Each PC judges its own player as ever, on the frame, and takes down all
// that judging took: each frame's song time, whammy bar and tilt, and each
// fret and swing between them, in order. The other PC's copy of that player
// is given those and nothing else. Its PlayerMatcher is polled for the same
// times with the same frets between, each judged at the ms it was judged at
// there (gameplay/engine/press_time.h), a little behind that PC's own song: the
// same calls with the same arguments in the same order, so every hit, miss,
// point and star comes out the same there, to the bit, however late the link
// brings them. Their highway is drawn as far behind, so they hit their notes
// on its line.
//
// Both PCs start the song at one moment. The loading screen stays up until
// it is loaded on both (GamePanel::IsLoaded, retail 0x106510); then the intro
// (GamePanel::StartIntro, 0x1071c0), due again each frame until it is done,
// waits at the line for the moment the two agree on (net/online.h's
// startLine). Nobody on stage moves before it, so nothing is drawn for that
// little.
//
// Face-Off ends once both have played all of it, where retail ends it as
// player 1 has (Player::CanGameOver, 0x112890). Its TIME IN LEAD, which
// retail adds up by the clock of whoever is looking (Stats::SetLeadState,
// 0x11f3f0), goes by the song's time too. Co-op's score, which the two share,
// is coop_order.h's.
//
// With the other player gone, at the line or later, the song goes on alone:
// nothing more is judged of theirs, which in co-op costs the band nothing.
// It is this PC's to its end then, whoever comes back meanwhile
// (net/online.h's playAlone).

#include "gameplay/online/online_song.h"

#include "content/song_speed.h"
#include "custom/songs.h"
#include "gameplay/engine/note_engine.h"
#include "gameplay/engine/press_time.h"
#include "gameplay/extended/guitar/gem_kinds.h"
#include "gameplay/online/coop_order.h"
#include "gameplay/online/score_check.h"
#include "guest/beatmatch.h"
#include "guest/performer.h"
#include "hook.h"
#include "host/input.h"
#include "net/online.h"
#include "net/presses.h"
#include "net/timeline.h"
#include "runtime/host_clock.h"
#include "settings/settings.h"
#include "ui/hud_messages.h"
#include "ui/online_songs.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <deque>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gh2::online_song
{
    namespace
    {
        // GamePanel: the seconds its intro's clock is ahead of the UI's, and
        // whether an intro is due.
        constexpr uint32_t kTimeOffset = 0x78u, kIntroDue = 0x84u;
        // GameConfig: its players' PlayerConfigs, and its mode and song.
        constexpr uint32_t kPlayers = 0x2cu, kMode = 0x3cu, kSong = 0x268u;
        // PlayerConfig, and its difficulty and Track *.
        constexpr uint32_t kPlayerSize = 0xc4u, kDifficulty = 0x2cu, kTrack = 0xa8u;
        constexpr uint32_t kDurationMs = 0x18u; // SongDB: the song's length
        constexpr uint32_t kBroken = 0xb4u;     // Track: breaking apart, the song over (Track::Explode, 0x151720)

        constexpr uint8_t kFrets = 5u;
        constexpr float kNone = std::numeric_limits<float>::quiet_NaN();

        // The other player gives nothing for this long, or is off this song
        // for this long, with the song playing here: they are gone, ms.
        constexpr double kQuiet = 8000.0, kApart = 3000.0;

        // The screen is black for no more than this of a wait at the start
        // line, ms.
        constexpr double kDark = 2000.0;
        // The most of a frame lost at the start line the intro makes up, ms.
        constexpr double kMostLate = 1000.0;

        // The song both are on, from its players' Restart.
        struct Song
        {
            bool on = false;
            bool started = false; // off the start line
            bool alone = false;   // the other player is gone
            bool coop = false;
            bool ended = false; // Face-Off, by endFaceOff
            bool told = false;  // how it went, in the log
            size_t ours = 0;   // this PC's player, 0 or 1
            std::array<uint32_t, 2> matchers{};
            std::array<bool, 2> done{}; // each has been polled past its end
            net::Lead lead;             // Face-Off's

            // This PC's player.
            float bar = 0.0f;                // their whammy bar, as last read
            std::optional<net::Record> sync; // the last kSync told
            std::vector<net::Record> during; // frets and swings from inside a poll
            float known = kNone;             // how far their presses were, this poll

            // The other's.
            float ms = 0.0f;                 // the song's, their last time polled here
            std::deque<net::Record> records; // arrived, and not yet given
            std::optional<float> newest;     // the last frame to arrive, ms
            std::optional<float> given;      // and to be given
            std::optional<net::Record> theirSync;
            float theirBar = 0.0f;
            bool theirTilt = false;
            float theirKnown = kNone;
            std::deque<float> theirPress; // the ms the input being given is judged at, and any it makes
            net::Delay delay;
            bool heard = false; // something arrived since this PC's last frame
            double polled = 0.0, quiet = 0.0, apart = 0.0; // the host's ms

            // For the log.
            double behind = 0.0;
            float mostBehind = 0.0f;
            int frames = 0;
        };
        Song s_song;

        const Addresses *s_addresses = nullptr;
        std::array<uint32_t, kNonStrum + 1u> s_input{};
        std::array<PS2Runtime::RecompiledFunction, kNonStrum + 1u> s_inputWas{};
        PS2Runtime::RecompiledFunction s_restart = nullptr, s_poll = nullptr, s_getBar = nullptr, s_setOffset = nullptr,
                                       s_winGame = nullptr, s_isLoaded = nullptr;
        bool s_polling = false; // inside this PC's player's poll
        bool s_giving = false;  // inside a call the other's records make
        int s_depth = 0;        // inside an input of this PC's player's, however many deep
        double s_late = 0.0;    // for the intro's clock, ms
        double s_dark = 0.0;    // since when nothing is drawn, 0 if it is

        size_t theirs() { return 1u - s_song.ours; }

        guest::PlayerMatcher matcher(uint8_t *rdram, size_t p) { return {rdram, s_song.matchers[p]}; }

        // Which player that PlayerMatcher, BeatMatcher or Player is of, the
        // song on; else -1.
        int matcherOf(uint32_t address)
        {
            return !s_song.on                       ? -1
                   : address == s_song.matchers[0] ? 0
                   : address == s_song.matchers[1] ? 1
                                                   : -1;
        }
        int beatsOf(uint8_t *rdram, uint32_t address)
        {
            for (size_t p = 0; s_song.on && p < 2u; ++p)
                if (matcher(rdram, p).beats().address == address)
                    return static_cast<int>(p);
            return -1;
        }
        int playerOf(uint8_t *rdram, uint32_t address)
        {
            for (size_t p = 0; s_song.on && p < 2u; ++p)
                if (matcher(rdram, p).player() == address)
                    return static_cast<int>(p);
            return -1;
        }

        uint32_t playerConfig(uint8_t *rdram, size_t p)
        {
            const uint32_t config = load<uint32_t>(rdram, s_addresses->theGameConfig);
            return load<uint32_t>(rdram, config + kPlayers) + static_cast<uint32_t>(p) * kPlayerSize;
        }

        float duration(uint8_t *rdram)
        {
            return load<float>(rdram, load<uint32_t>(rdram, s_addresses->theSongDb) + kDurationMs);
        }

        double hostMs()
        {
            return std::chrono::duration<double, std::milli>(ps2x::host_clock::now().time_since_epoch()).count();
        }

        // The song by what is the same of it on both PCs: a custom one's
        // chart, and how its song.ini has that read.
        std::string songName(const std::string &song)
        {
            const auto custom = custom::catalog().find(song);
            if (!custom)
                return song;
            const custom::Options read = custom::options(custom->tags);
            return online_songs::shared(song) + " " + std::to_string(read.hopoFrequency.value_or(0u)) + " " +
                   std::to_string(read.eighthNoteHopo) + " " + std::to_string(read.starPowerOn103);
        }

        online::Setup setup(uint8_t *rdram)
        {
            const uint32_t config = load<uint32_t>(rdram, s_addresses->theGameConfig);
            const auto text = [&](uint32_t offset)
            {
                const uint32_t symbol = load<uint32_t>(rdram, config + offset);
                return std::string(symbol != 0u ? reinterpret_cast<const char *>(getMemPtr(rdram, symbol)) : "");
            };
            online::Setup s{};
            s[online::kSetupSong] = net::screenId(songName(text(kSong)));
            s[online::kSetupMode] = net::screenId(text(kMode));
            s[online::kSetupDifficulty1] = load<int32_t>(rdram, playerConfig(rdram, 0) + kDifficulty);
            s[online::kSetupDifficulty2] = load<int32_t>(rdram, playerConfig(rdram, 1) + kDifficulty);
            s[online::kSetupPad1] = hostPad(0).padMode;
            s[online::kSetupPad2] = hostPad(1).padMode;
            s[online::kSetupSpeed] = song_speed::percent();
            s[online::kSetupEngine] = static_cast<int32_t>(noteEngine());
            s[online::kSetupStrumLimit] = settings::get(settings::kStrumLimit);
            s[online::kSetupWhammyHold] = settings::get(settings::kWhammyHold);
            s[online::kSetupOverlap] = settings::get(settings::kStarPowerOverlap);
            s[online::kSetupSustainRelease] = settings::get(settings::kSustainReleaseMs);
            return s;
        }

        // The frets a guitar's watcher has held; none for a gamepad's, which
        // keeps none.
        std::optional<guest::GuitarTrackWatcherImpl> frets(uint8_t *rdram, size_t p)
        {
            const guest::GuitarTrackWatcherImpl watcher(rdram, matcher(rdram, p).beats().swingWatcher());
            if (watcher.address == 0u || watcher.vtable() != s_addresses->guitarWatcherVtable)
                return std::nullopt;
            return watcher;
        }

        // How the song went, for the log, once it is over or left.
        void tell()
        {
            if (!s_song.on || std::exchange(s_song.told, true))
                return;
            score_check::end();
            if (s_song.frames > 0)
                std::cerr << "[online] song: the other player ran " << std::lround(s_song.behind / s_song.frames)
                          << " ms behind, " << std::lround(s_song.mostBehind) << " at most" << std::endl;
        }

        void end()
        {
            tell();
            coop_order::end();
            online::endSong();
            s_song = {};
            s_late = s_dark = 0.0;
        }

        void begin(uint8_t *rdram)
        {
            const int ours = online::songPlayer();
            if (ours < 0)
                return;
            s_song.on = true;
            s_song.ours = static_cast<size_t>(ours);
            s_song.delay.begin(static_cast<float>(settings::get(settings::kOnlineDelayMs)));
            s_song.coop = guest::Player(rdram, matcher(rdram, 0).player()).vtable() == s_addresses->bandPlayerVtable;
            online::beginSong(setup(rdram));
            // Started over, a song may start with a fret held that it was
            // left with, and the other PC's copy with others.
            if (const auto held = frets(rdram, s_song.ours))
                online::record({kHeld, static_cast<uint8_t>(held->held())});
            // A custom song's sustains are scored through its Player as they
            // are judged (extended/guitar/sustain_hold.cpp), so that cannot
            // wait: co-op there is scored as it comes, not alike on both PCs.
            const bool ordered = s_song.coop && !guitar::playingCustom();
            if (ordered)
                coop_order::begin(rdram, s_song.matchers);
            if (ordered || !s_song.coop)
                score_check::begin(ours, s_song.coop);
        }

        // PlayerMatcher::Restart(Player *), by BeatMatch::Restart (0x122660)
        // for player 1 and then for player 2 as a song starts or starts over.
        void onRestart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t self = GPR_U32(ctx, 4);
            const int p = guest::PlayerMatcher(rdram, self).index();
            if (p == 0)
                end();
            callOriginal(rdram, ctx, runtime, s_addresses->playerMatcherRestart, s_restart);
            if (p == 0 || p == 1)
                s_song.matchers[static_cast<size_t>(p)] = self;
            if (p == 1)
                begin(rdram);
        }

        // GamePanel::Exit: its BeatMatch goes, and its players with it.
        struct ExitTag;
        void onExit(uint8_t *, R5900Context *, PS2Runtime *) { end(); }

        void goAlone(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);

        void onIsLoaded(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            callOriginal(rdram, ctx, runtime, s_addresses->gamePanelIsLoaded, s_isLoaded);
            if (GPR_U32(ctx, 2) != 0u && !online::bothLoaded())
                SET_GPR_U32(ctx, 2, 0u);
        }

        // UIManager::Draw, all of the picture.
        struct DrawTag;
        bool onDraw(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            if (!s_song.on || s_song.started)
                return false;
            if (s_dark == 0.0)
                s_dark = hostMs();
            if (hostMs() - s_dark > kDark)
                return false;
            leave(ctx);
            return true;
        }

        // GamePanel::StartIntro. Not called, all it starts stands still: the
        // song loaded, its clock not begun.
        struct IntroTag;
        bool onStartIntro(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!s_song.on || s_song.started)
                return false;
            double late = 0.0;
            const online::Line line = online::startLine(late);
            if (line == online::Line::kWait)
            {
                // Not by GamePanel::Poll alone: StartSongNow (0x107ff8)
                // calls it with none due.
                store<uint32_t>(rdram, GPR_U32(ctx, 4) + kIntroDue, 1u);
                leave(ctx);
                return true;
            }
            s_song.started = true;
            s_late = std::min(late, kMostLate);
            if (line == online::Line::kAlone)
            {
                const EntryArgs args(ctx);
                goAlone(rdram, ctx, runtime);
                args.restore(ctx);
            }
            return false;
        }

        // GamePanel::SetTimeOffset, by StartIntro last of all: the intro's
        // clock is put on by however far into this frame the moment to start
        // was, so the two PCs' are together and not a frame apart.
        void onSetTimeOffset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t offset = GPR_U32(ctx, 4) + kTimeOffset;
            callOriginal(rdram, ctx, runtime, s_addresses->gamePanelSetTimeOffset, s_setOffset);
            store<float>(rdram, offset, load<float>(rdram, offset) + static_cast<float>(s_late / 1000.0));
            s_late = 0.0;
        }

        // BeatMatcher's FretButtonDown and Up, Swing and NonStrumSwing.
        template <uint8_t Type>
        void onInput(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const int p = beatsOf(rdram, GPR_U32(ctx, 4));
            const bool our = p >= 0 && static_cast<size_t>(p) == s_song.ours;
            if (p >= 0 && !our && !s_giving)
            {
                leave(ctx); // the other player's device here plays nothing itself
                return;
            }
            if (our && s_depth == 0)
            {
                const net::Record input{Type, static_cast<uint8_t>(GPR_U32(ctx, 5)),
                                        static_cast<uint8_t>(GPR_U32(ctx, 6))};
                // From inside the poll (GuitarController::ReconcileFretState,
                // 0x236a48, for a fret held since before the song or a
                // pause), it waits for the end of it, for the other PC to
                // have it at the same place.
                if (s_polling)
                {
                    s_song.during.push_back(input);
                    leave(ctx);
                    return;
                }
                if (!s_song.alone)
                    online::record(input);
            }
            ++s_depth;
            callOriginal(rdram, ctx, runtime, s_input[Type], s_inputWas[Type]);
            --s_depth;
        }

        void input(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, size_t p, const net::Record &r)
        {
            // The slot is -1 for a strum with no fret held.
            runtime->callGuestFunction(
                rdram, ctx, s_input[r.type],
                {matcher(rdram, p).beats().address, static_cast<uint32_t>(static_cast<int8_t>(r.a)), r.b});
        }

        // What a press of a player's is judged at (press_time::pressBy): this
        // PC's told, after the input it is of, and the other's as told.
        float pressBy(uint8_t *rdram, uint32_t beats, float ms)
        {
            const int p = beatsOf(rdram, beats);
            if (p < 0)
                return ms;
            if (static_cast<size_t>(p) == s_song.ours)
            {
                if (!s_song.alone)
                    online::record({kPress, 0u, 0u, 0u, ms});
                return ms;
            }
            if (s_song.theirPress.empty())
                return kNone;
            const float theirs = s_song.theirPress.front();
            s_song.theirPress.pop_front();
            return theirs;
        }

        // And how far their presses were known, as their notes went by.
        float knownBy(int player, float ms)
        {
            if (!s_song.on || (player != 0 && player != 1))
                return ms;
            if (static_cast<size_t>(player) == s_song.ours)
                return s_song.known = ms;
            return s_song.theirKnown;
        }

        void goAlone(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            std::cerr << "[online] song: on without the other player" << std::endl;
            s_song.alone = true;
            online::playAlone();
            s_song.records.clear();
            s_song.lead.alone();
            coop_order::release(rdram, ctx, runtime);
            // A note they were holding would burn on for good.
            s_giving = true;
            for (uint8_t slot = 0; slot < kFrets; ++slot)
                input(rdram, ctx, runtime, theirs(), {kUp, slot});
            s_giving = false;
            askHudMessage(s_song.coop ? kHudBand : static_cast<int>(theirs()), "ghc_online_lost");
        }

        // The whammy bar of a player's controller, which BeatMatcher::Poll
        // asks (0x235cb8).
        void onGetWhammyBar(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const int p = beatsOf(rdram, GPR_U32(ctx, 4));
            if (p >= 0 && static_cast<size_t>(p) != s_song.ours)
            {
                ctx->f[0] = s_song.theirBar;
                leave(ctx);
                return;
            }
            callOriginal(rdram, ctx, runtime, s_addresses->beatMatcherGetWhammyBar, s_getBar);
            if (p >= 0)
                s_song.bar = ctx->f[0];
        }

        // BeatMatcher::CheckMercurySwitch, which reads the controller's tilt
        // and tells of it as it changes.
        struct TiltTag;
        bool onCheckMercurySwitch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t self = GPR_U32(ctx, 4);
            const int p = beatsOf(rdram, self);
            if (p < 0 || static_cast<size_t>(p) == s_song.ours)
                return false;
            const guest::BeatMatcher beats(rdram, self);
            if (beats.tilted() != s_song.theirTilt)
            {
                beats.setTilted(s_song.theirTilt);
                runtime->callGuestFunction(rdram, ctx, s_addresses->beatMatcherSendMercurySwitch, {self});
            }
            leave(ctx);
            return true;
        }

        // How late this PC's player hears and sees, by its own settings, which
        // its notes are judged by (settings/latency.cpp).
        void tellSync(uint8_t *rdram)
        {
            const guest::PlayerMatcher our = matcher(rdram, s_song.ours);
            const net::Record now{kSync, 0u, 0u, 0u, our.beats().sync(), guest::Player(rdram, our.player()).sync()};
            if (s_song.sync && s_song.sync->x == now.x && s_song.sync->y == now.y)
                return;
            s_song.sync = now;
            online::record(now);
        }

        // Options::SetSyncOffset (0x10ded8) puts this PC's on every player,
        // so the other's is put back whenever it is not theirs.
        void keepTheirSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (!s_song.theirSync)
                return;
            const guest::PlayerMatcher their = matcher(rdram, theirs());
            if (their.beats().sync() != s_song.theirSync->x)
            {
                ctx->f[12] = s_song.theirSync->x;
                runtime->callGuestFunction(rdram, ctx, s_addresses->playerMatcherSetSyncOffset, {their.address});
            }
            const guest::Player player(rdram, their.player());
            if (player.sync() != s_song.theirSync->y)
                player.setSync(s_song.theirSync->y);
        }

        // Player `p` has played the frame at `ms` of a Face-Off.
        void played(uint8_t *rdram, size_t p, float ms)
        {
            const guest::Player player(rdram, matcher(rdram, p).player());
            s_song.lead.frame(static_cast<int>(p), ms, static_cast<int32_t>(player.score()));
            score_check::polled(rdram, static_cast<int>(p), player.address, ms);
        }

        void give(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, const net::Record &r)
        {
            const guest::PlayerMatcher their = matcher(rdram, theirs());
            if (r.type == kHeld)
            {
                if (const auto held = frets(rdram, theirs()))
                    held->setHeld(r.a);
                return;
            }
            if (r.type == kSync)
            {
                s_song.theirSync = r;
                return;
            }
            if (r.type == kKnown)
            {
                s_song.theirKnown = r.x;
                return;
            }
            if (r.type == kScore)
            {
                score_check::told(rdram, r, their.player());
                return;
            }
            keepTheirSync(rdram, ctx, runtime);
            s_giving = true;
            if (r.type == kPoll)
            {
                s_song.theirBar = r.y;
                s_song.theirTilt = r.a != 0u;
                // BeatMatcher::Poll makes its own SongPos of the ms, before
                // the Player is polled with it: the frame's, as BeatMatch's is.
                ctx->f[12] = r.x;
                runtime->callGuestFunction(rdram, ctx, s_addresses->playerMatcherPoll,
                                           {their.address, their.beats().songPos()}, s_poll);
                s_song.theirKnown = kNone;
                s_song.given = r.x;
                if (!s_song.coop)
                    played(rdram, theirs(), r.x);
            }
            else
            {
                input(rdram, ctx, runtime, theirs(), r);
                s_song.theirPress.clear();
            }
            s_giving = false;
        }

        bool isInput(const net::Record &r) { return r.type <= kNonStrum; }

        // The other player's frame: whatever they did up to a little before
        // `ms`, or, with this PC's player done with the song, all there is.
        void pollTheirs(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, float ms)
        {
            const size_t had = s_song.records.size();
            online::receive(s_song.records);
            for (size_t i = s_song.records.size(); i > had; --i)
                if (s_song.records[i - 1u].type == kPoll)
                {
                    s_song.newest = s_song.records[i - 1u].x;
                    break;
                }
            s_song.heard = s_song.heard || s_song.records.size() > had;
            const float frame = std::clamp(ms - std::exchange(s_song.ms, ms), 0.0f, 100.0f);
            if (s_song.newest)
                s_song.delay.step(ms, *s_song.newest, frame);
            const float until =
                ms > duration(rdram) ? std::numeric_limits<float>::infinity() : ms - s_song.delay.ms();
            while (!s_song.records.empty())
            {
                const net::Record r = s_song.records.front();
                if (r.type == kPoll && r.x > until)
                    break;
                if (isInput(r))
                {
                    // Not before all it was judged at is here, which what
                    // comes after it shows.
                    const auto after = std::find_if(s_song.records.begin() + 1, s_song.records.end(), [](const net::Record &next) { return next.type != kPress; });
                    if (after == s_song.records.end())
                        break;
                    for (auto at = s_song.records.begin() + 1; at != after; ++at)
                        s_song.theirPress.push_back(at->x);
                    s_song.records.erase(s_song.records.begin() + 1, after);
                }
                s_song.records.pop_front();
                give(rdram, ctx, runtime, r);
            }
            if (s_song.given && ms < duration(rdram))
            {
                const float behind = ms - *s_song.given;
                s_song.behind += behind;
                s_song.mostBehind = std::max(s_song.mostBehind, behind);
                ++s_song.frames;
            }
        }

        // The song won or lost here; and before that in Face-Off, this PC's
        // player past the end of it, when nothing they do counts any more.
        bool isOver(uint8_t *rdram)
        {
            return s_song.coop ? guest::Player(rdram, matcher(rdram, s_song.ours).player()).band().over()
                               : s_song.ended;
        }
        bool isDone(uint8_t *rdram) { return s_song.done[s_song.ours] || isOver(rdram); }

        // Whether the other player is still playing, asked each frame of
        // this PC's own, so a pause of both is no time at all.
        bool isGone()
        {
            const double now = hostMs();
            const double passed = std::clamp(now - s_song.polled, 0.0, 100.0);
            s_song.polled = now;
            s_song.quiet = std::exchange(s_song.heard, false) ? 0.0 : s_song.quiet + passed;
            s_song.apart = online::peerPlaying() ? 0.0 : s_song.apart + passed;
            return s_song.quiet > kQuiet || s_song.apart > kApart;
        }

        void pollOurs(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, float ms)
        {
            const bool done = isDone(rdram), telling = !s_song.alone && !done;
            if (telling)
                tellSync(rdram);
            s_song.known = kNone;
            s_polling = true;
            callOriginal(rdram, ctx, runtime, s_addresses->playerMatcherPoll, s_poll);
            s_polling = false;
            if (telling && !std::isnan(s_song.known))
                online::record({kKnown, 0u, 0u, 0u, s_song.known});
            if (telling)
                online::record({kPoll, matcher(rdram, s_song.ours).beats().tilted(), 0u, 0u, ms, s_song.bar});
            if (!s_song.coop && !done)
                played(rdram, s_song.ours, ms);
            for (const net::Record &r : std::exchange(s_song.during, {}))
                input(rdram, ctx, runtime, s_song.ours, r);
            if (telling)
                online::sendSong();
            if (!s_song.alone && !isOver(rdram) && isGone())
                goAlone(rdram, ctx, runtime);
        }

        // Player::Poll in Face-Off, once past the song's end: no more of
        // them, so what each player ends with is that frame's on both PCs.
        struct PlayerPollTag;
        bool onPlayerPoll(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
        {
            const int p = s_song.coop ? -1 : playerOf(rdram, GPR_U32(ctx, 4));
            if (p < 0)
                return false;
            bool &done = s_song.done[static_cast<size_t>(p)];
            if (done)
            {
                leave(ctx);
                return true;
            }
            done = ctx->f[12] > duration(rdram);
            return false;
        }

        // Performer::WinGame, which its Poll (0x10f910) calls each frame past
        // the song's end.
        void onWinGame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (s_song.on && !s_song.coop && (s_polling || s_giving))
                leave(ctx); // endFaceOff's to call
            else
                s_winGame(rdram, ctx, runtime);
        }

        void endFaceOff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (s_song.coop || s_song.ended || !s_song.done[s_song.ours] || !(s_song.alone || s_song.done[theirs()]))
                return;
            s_song.ended = true;
            s_song.lead.alone();
            for (size_t p = 0; p < 2u; ++p)
                guest::Player(rdram, matcher(rdram, p).player()).setLed(s_song.lead.seconds(static_cast<int>(p)));
            runtime->callGuestFunction(rdram, ctx, s_addresses->performerWinGame, {matcher(rdram, 0).player(), 0u},
                                       s_winGame);
        }

        // PlayerMatcher::Poll(float ms, const SongPos &), by BeatMatch::Poll
        // (0x121928) for player 1 and then for player 2.
        void onPoll(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t returnTo = GPR_U32(ctx, 31);
            const int p = matcherOf(GPR_U32(ctx, 4));
            if (p < 0)
            {
                s_poll(rdram, ctx, runtime);
                return;
            }
            const float ms = ctx->f[12];
            if (static_cast<size_t>(p) == s_song.ours)
                pollOurs(rdram, ctx, runtime, ms);
            else if (!s_song.alone)
                pollTheirs(rdram, ctx, runtime, ms);
            if (p == 1)
            {
                coop_order::run(rdram, ctx, runtime);
                endFaceOff(rdram, ctx, runtime);
                if (isOver(rdram))
                    tell();
            }
            SET_GPR_U32(ctx, 31, returnTo);
            ctx->pc = returnTo;
        }

        // Track::Poll(float ms), by TrackPanel::Poll (0x153e68) with the
        // song's time, the intro's before it. A player who is gone has theirs
        // go by as this one's does. So has either once the highways break
        // apart: that is one animation, which each of the two sets in turn.
        struct TrackTag;
        void onTrackPoll(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
        {
            const uint32_t track = GPR_U32(ctx, 4);
            if (s_song.on && !s_song.alone && track == load<uint32_t>(rdram, playerConfig(rdram, theirs()) + kTrack) &&
                load<uint32_t>(rdram, track + kBroken) == 0u)
                ctx->f[12] = s_song.delay.shown(ctx->f[12], s_song.given);
        }

        template <uint8_t Type>
        void hookInput(PS2Runtime &runtime, uint32_t address)
        {
            s_input[Type] = address;
            replaceKeeping(runtime, address, &onInput<Type>, s_inputWas[Type]);
        }
    }

    bool playing() { return s_song.on && !s_song.told; }

    void install(PS2Runtime &runtime, const Addresses &addresses)
    {
        if (settings::get(settings::kOnlineMode) == 0)
            return;
        s_addresses = &addresses;
        replaceKeeping(runtime, addresses.playerMatcherRestart, &onRestart, s_restart);
        replaceKeeping(runtime, addresses.playerMatcherPoll, &onPoll, s_poll);
        replaceKeeping(runtime, addresses.beatMatcherGetWhammyBar, &onGetWhammyBar, s_getBar);
        Override<TiltTag>::install(runtime, addresses.beatMatcherCheckMercurySwitch, onCheckMercurySwitch);
        replaceKeeping(runtime, addresses.gamePanelIsLoaded, &onIsLoaded, s_isLoaded);
        Override<IntroTag>::install(runtime, addresses.gamePanelStartIntro, onStartIntro);
        Override<DrawTag>::install(runtime, addresses.uiManagerDraw, onDraw);
        replaceKeeping(runtime, addresses.gamePanelSetTimeOffset, &onSetTimeOffset, s_setOffset);
        EntryHook<ExitTag>::install(runtime, addresses.gamePanelExit, onExit);
        Override<PlayerPollTag>::install(runtime, addresses.playerPoll, onPlayerPoll);
        replaceKeeping(runtime, addresses.performerWinGame, &onWinGame, s_winGame);
        EntryHook<TrackTag>::install(runtime, addresses.trackPoll, onTrackPoll);
        coop_order::install(runtime, addresses);
        press_time::pressBy = pressBy;
        press_time::knownBy = knownBy;
    }

    void installInputs(PS2Runtime &runtime, const Addresses &addresses)
    {
        if (settings::get(settings::kOnlineMode) == 0)
            return;
        hookInput<kDown>(runtime, addresses.beatMatcherFretButtonDown);
        hookInput<kUp>(runtime, addresses.beatMatcherFretButtonUp);
        hookInput<kSwing>(runtime, addresses.beatMatcherSwing);
        hookInput<kNonStrum>(runtime, addresses.beatMatcherNonStrumSwing);
    }
}
