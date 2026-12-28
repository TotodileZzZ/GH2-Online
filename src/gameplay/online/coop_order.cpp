// coop_order: co-op's two players scored in one order on both PCs.
//
// Co-op's players share a score, a rock meter and star power, so what a note
// is worth depends on what either did before it. Each PC has its own
// player's notes at once and the other's a little later, an order of its
// own. So what judging tells a Player is not done as it comes: it waits
// until both players have got past it, then is done by the song's time,
// player 1's first where two are at the same one. Both PCs then make the
// same calls in the same order, a moment after the notes. What the player
// sees and hears of a note itself, its highway's and its track's, judging
// tells at once and does not wait.
//
// Once the song is won or lost what is left is dropped, so the results are
// that moment's on both.

#include "gameplay/online/coop_order.h"

#include "gameplay/engine/whammy_hold.h"
#include "gameplay/online/score_check.h"
#include "guest/beatmatch.h"
#include "guest/performer.h"
#include "guest/song_db.h"
#include "hook.h"
#include "settings/settings.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <deque>

namespace gh2::coop_order
{
    namespace
    {
        using guest::StarPower;

        // All that PlayerMatcher calls its Player for (retail 0x115758,
        // 0x115c40, 0x116160, 0x116778, 0x116b90, 0x116bb8, 0x116f28).
        enum Function
        {
            kHit,
            kMiss,
            kPass,
            kRelease,
            kTilt,
            kWhammy,
            kPoll,
            kFunctions,
        };
        using SongPos = std::array<uint32_t, 5>;
        struct Call
        {
            Function function;
            uint32_t player, a1, a2;
            float f12;
            float ms;           // the song's as it came
            SongPos pos;        // a poll's, which a1 points to
            bool held;          // whammy_hold.h's, of a bar
        };

        const Addresses *s_addresses = nullptr;
        std::array<uint32_t, kFunctions> s_function{};
        std::array<PS2Runtime::RecompiledFunction, kFunctions> s_original{};
        bool s_on = false, s_running = false;
        std::array<uint32_t, 2> s_matchers{};
        std::array<std::deque<Call>, 2> s_calls;
        uint32_t s_pos = 0u; // guest memory for a waiting poll's SongPos

        // Each player's StarPower state as it will be once what waits is
        // done. PlayerMatcher::Hit asks it right after telling of the hit
        // (0x115cd0), to light the note by.
        std::array<int32_t, 2> s_phrase{};

        guest::Player playerAt(uint8_t *rdram, int p)
        {
            return guest::Player(rdram, guest::PlayerMatcher(rdram, s_matchers[static_cast<size_t>(p)]).player());
        }

        // Whose Player that is, if what it is told waits, else -1.
        int waits(uint8_t *rdram, uint32_t player)
        {
            if (!s_on || s_running)
                return -1;
            return player == playerAt(rdram, 0).address ? 0 : player == playerAt(rdram, 1).address ? 1 : -1;
        }

        // StarPower::Hit (0x11e2b8) and MissOrPass (0x11e6a8), its state's
        // part alone.
        int32_t nextPhrase(uint8_t *rdram, const StarPower &star, int32_t state, bool hit, int32_t gem)
        {
            if (!star.enabled())
                return state;
            if (gem < 0)
                return state == StarPower::kInPhrase ? StarPower::kPhraseMissed : state;
            using Track = guest::SongDbTrack;
            const uint8_t flags =
                guest::SongDb(rdram, load<uint32_t>(rdram, s_addresses->theSongDb)).track(star.track()).flags(gem);
            if (!(flags & Track::kIn))
                return StarPower::kNone;
            if (!hit)
                return flags & Track::kLast ? StarPower::kNone : StarPower::kPhraseMissed;
            if (star.active() && !settings::get(settings::kStarPowerOverlap))
                return StarPower::kPhraseMissed;
            if (flags & Track::kFirst)
                state = StarPower::kInPhrase;
            return state == StarPower::kInPhrase && (flags & Track::kLast) ? StarPower::kCaptured : state;
        }

        template <Function F>
        void onCall(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t player = GPR_U32(ctx, 4);
            const int p = waits(rdram, player);
            if (p < 0)
            {
                s_original[F](rdram, ctx, runtime);
                return;
            }
            const guest::PlayerMatcher matcher(rdram, s_matchers[static_cast<size_t>(p)]);
            Call call{F,  player, GPR_U32(ctx, 5), GPR_U32(ctx, 6), ctx->f[12], matcher.beats().now(),
                      {}, heldWhammy()};
            if (F == kPoll)
                for (size_t i = 0; i < call.pos.size(); ++i)
                    call.pos[i] = load<uint32_t>(rdram, call.a1 + static_cast<uint32_t>(i) * 4u);
            if (F == kHit || F == kMiss || F == kPass)
            {
                int32_t &phrase = s_phrase[static_cast<size_t>(p)];
                phrase = nextPhrase(rdram, playerAt(rdram, p).star(), phrase, F == kHit, static_cast<int32_t>(call.a1));
            }
            s_calls[static_cast<size_t>(p)].push_back(call);
            leave(ctx);
        }

        // Player::GetStarPhraseState(PhraseState &) const, retail 0x112990.
        struct PhraseTag;
        bool onGetStarPhraseState(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
        {
            const int p = GPR_U32(ctx, 31) == s_addresses->hitAsksStarPhraseState ? waits(rdram, GPR_U32(ctx, 4)) : -1;
            if (p < 0)
                return false;
            store<int32_t>(rdram, GPR_U32(ctx, 5), s_phrase[static_cast<size_t>(p)]);
            leave(ctx);
            return true;
        }

        void make(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, int p, const Call &call)
        {
            uint32_t a1 = call.a1;
            if (call.function == kPoll)
            {
                a1 = s_pos;
                for (size_t i = 0; i < call.pos.size(); ++i)
                    store<uint32_t>(rdram, s_pos + static_cast<uint32_t>(i) * 4u, call.pos[i]);
            }
            const bool held = heldWhammy();
            setHeldWhammy(call.held);
            ctx->f[12] = call.f12;
            runtime->callGuestFunction(rdram, ctx, s_function[call.function], {call.player, a1, call.a2},
                                       s_original[call.function]);
            setHeldWhammy(held);
            if (call.function == kPoll)
                score_check::polled(rdram, p, call.player, call.f12);
        }

        // Whose call is next: the earlier, player 1's where they tie; one
        // player's only once there is one of the other's to tell it by.
        int next(bool both)
        {
            if (s_calls[0].empty() || s_calls[1].empty())
                return both || (s_calls[0].empty() && s_calls[1].empty()) ? -1 : s_calls[0].empty() ? 1 : 0;
            return s_calls[0].front().ms <= s_calls[1].front().ms ? 0 : 1;
        }

        void makeDue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, bool both)
        {
            s_running = true;
            for (int p = next(both); p >= 0; p = next(both))
            {
                const Call call = s_calls[static_cast<size_t>(p)].front();
                s_calls[static_cast<size_t>(p)].pop_front();
                if (!guest::Player(rdram, call.player).band().over())
                    make(rdram, ctx, runtime, p, call);
            }
            s_running = false;
        }

        template <Function F>
        void hook(PS2Runtime &runtime, uint32_t address)
        {
            s_function[F] = address;
            replaceKeeping(runtime, address, &onCall<F>, s_original[F]);
        }
    }

    void install(PS2Runtime &runtime, const Addresses &addresses)
    {
        s_addresses = &addresses;
        s_pos = runtime.guestMalloc(sizeof(SongPos));
        hook<kHit>(runtime, addresses.playerHit);
        hook<kMiss>(runtime, addresses.playerMiss);
        hook<kPass>(runtime, addresses.playerPass);
        hook<kRelease>(runtime, addresses.playerReleaseGem);
        hook<kTilt>(runtime, addresses.playerSetMercurySwitch);
        hook<kWhammy>(runtime, addresses.playerSetWhammyBar);
        hook<kPoll>(runtime, addresses.bandPlayerPoll);
        Override<PhraseTag>::install(runtime, addresses.playerGetStarPhraseState, onGetStarPhraseState);
    }

    void begin(uint8_t *rdram, const std::array<uint32_t, 2> &matchers)
    {
        end();
        s_matchers = matchers;
        s_on = s_pos != 0u;
        for (int p = 0; p < 2; ++p)
            s_phrase[static_cast<size_t>(p)] = playerAt(rdram, p).star().state();
    }

    void run(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (s_on)
            makeDue(rdram, ctx, runtime, true);
    }

    void release(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (s_on)
            makeDue(rdram, ctx, runtime, false);
        s_on = false;
    }

    void end()
    {
        s_on = false;
        for (auto &calls : s_calls)
            calls.clear();
    }
}
