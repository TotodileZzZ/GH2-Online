// track_names: each online player's nick on their own highway, under its
// frets, white and leaning, as Clone Hero has it (ui/dta/track_names.dta).
// Script makes them and puts them in place as each song's HUD enters, and
// they show while its meters do: from those sliding in, the highways out by
// then, to the song's being won or lost.

#include "ui/track_names.h"

#include "dta.h"
#include "guest.h"
#include "hook.h"
#include "milo/layout.h"
#include "script.h"
#include "ui/players.h"

#include "ps2_runtime_macros.h"

namespace gh2
{
    namespace
    {
        const Addresses *s_addresses = nullptr;

        // {ghc_track_names of <seat>}: the nick that player's highway bears,
        //   "" for none, as off an online song.
        // {ghc_track_names letters <Text> <label> <lean>}: a Text in that
        //   BandLabel's font, the top of each letter leaning that share of
        //   its height to the right.
        script::Node command(const script::Call &call)
        {
            const std::string op = call.symbol(1);
            if (op == "of")
                return call.word(onlineName(static_cast<int>(call.number(2))));
            if (op == "letters")
            {
                const uint32_t text = call.object(2), label = call.object(3);
                const uint32_t like =
                    label ? load<uint32_t>(call.rdram, label - ::milo::band_label::kObjectBase + ::milo::band_label::kText) : 0u;
                const uint32_t font = like ? load<uint32_t>(call.rdram, like + ::milo::text::kFont) : 0u;
                if (!text || !font)
                    return {};
                const uint32_t mine = text - ::milo::text::kObjectBase;
                call.runtime->callGuestFunction(call.rdram, call.ctx, s_addresses->rndTextSetFont, {mine, font});
                call.ctx->f[12] = call.number(4);
                call.runtime->callGuestFunction(call.rdram, call.ctx, s_addresses->rndTextSetItalics, {mine});
            }
            return {};
        }

        struct HudEnterTag;
        void onHudEnter(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const EntryArgs args(ctx);
            script::run(rdram, ctx, runtime, "{track_names_enter}");
            args.restore(ctx);
        }

        struct SetMetersShowingTag;
        void onSetMetersShowing(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const EntryArgs args(ctx);
            script::run(rdram, ctx, runtime, GPR_U32(ctx, 5) != 0u ? "{track_names_show TRUE}" : "{track_names_show FALSE}");
            args.restore(ctx);
        }
    }

    void installTrackNames(PS2Runtime &runtime, const Addresses &addresses)
    {
        s_addresses = &addresses;
        script::runWhenUiReady(kTrackNamesDta);
        script::addCommand("ghc_track_names", command);
        EntryHook<HudEnterTag>::install(runtime, addresses.hudPanelEnter, onHudEnter);
        EntryHook<SetMetersShowingTag>::install(runtime, addresses.hudPanelSetMetersShowing, onSetMetersShowing);
    }
}
