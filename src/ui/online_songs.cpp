#include "ui/online_songs.h"

#include "custom/install.h"
#include "custom/share.h"
#include "custom/songs.h"
#include "net/online.h"
#include "net/parcel.h"
#include "runtime/host_clock.h"
#include "script.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace gh2::online_songs
{
    namespace
    {
        constexpr uint16_t kRed = 0x2000u;
        constexpr const char *kByChart = "md5_";
        constexpr size_t kMd5 = 32u;

        // A song on no list here for this long is on none: its list may be
        // only turning up. ms.
        constexpr double kLacksMs = 1500.0;

        // What another thread is at, and what came of it once it is done:
        // P1's PC reading a song's files, P2's keeping them.
        struct Packing
        {
            std::string md5;
            std::optional<std::string> bytes;
            std::atomic<bool> done{false};
        };
        struct Keeping
        {
            std::optional<custom::Song> song;
            std::atomic<bool> done{false};
        };
        std::shared_ptr<Packing> s_packing;
        std::shared_ptr<Keeping> s_keeping;

        // P2's PC, with the pick it is getting.
        enum class Step
        {
            kNone,
            kComing,
            kKeeping,
            kHere,    // the pick goes on by itself,
            kRefused, // or is over
        };
        Step s_step = Step::kNone;
        std::string s_md5;     // the song's
        std::string s_lacking; // a pick the scripts found on no list,
        double s_lackingSince = 0.0;
        bool s_lacked = false; // as they just have
        // P1's PC: their last pick.
        std::string s_picked;

        uint16_t s_held = 0u;

        // On the screen: a line, and one under it; for a while, or until it
        // changes.
        std::string s_line, s_under;
        double s_until = 0.0;

        double nowMs()
        {
            return std::chrono::duration<double, std::milli>(ps2x::host_clock::now().time_since_epoch()).count();
        }

        // How it is going: so much of it, while red ends it, and then the
        // moment it takes to be put on the disk.
        void moving(const char *what, double part)
        {
            s_line = std::string(what) + " " + std::to_string(std::min(99, static_cast<int>(part * 100.0))) + "%";
            s_under = "VERMELHO CANCELA";
            s_until = 0.0;
        }
        void keeping()
        {
            s_line = "SALVANDO MUSICA...";
            s_under.clear();
            s_until = 0.0;
        }
        // Nothing is going on.
        void quiet()
        {
            if (s_until == 0.0 || nowMs() >= s_until)
                s_line.clear();
        }

        std::string lastWord(const std::string &text) { return text.substr(text.find_last_of(' ') + 1u); }

        // The chart of the custom song picked, "" for anything else.
        std::string chartOf(const std::string &pick)
        {
            const std::string name = lastWord(pick);
            return name.starts_with(kByChart) ? name.substr(std::string_view(kByChart).size()) : "";
        }
        bool isMd5(const std::string &text)
        {
            return text.size() == kMd5 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
        }

        // What each player is told of a pick that is over: P1, whose it was,
        // or P2.
        std::string over(online::Refused why, const std::string &pick, bool p1)
        {
            // A venue's is its map and its button, a song's has its speed
            // before it (ui/dta/online_menus.dta).
            const bool song = std::count(pick.begin(), pick.end(), ' ') == 2;
            switch (why)
            {
            case online::Refused::kLacks:
                return std::string(p1 ? "O OUTRO JOGADOR NAO TEM " : "VOCE NAO TEM ") + (song ? "ESTA MUSICA" : "ESTE LUGAR");
            case online::Refused::kCancelled:
                return "DOWNLOAD CANCELADO";
            case online::Refused::kFailed:
                return p1 ? "NAO DEU PARA ENVIAR A MUSICA" : "NAO DEU PARA BAIXAR A MUSICA";
            default:
                return {};
            }
        }

        void refuse(online::Refused why, const std::string &picked)
        {
            online::refusePick(why);
            online::gettingPick(false);
            online::endParcel();
            s_step = Step::kRefused;
            say(over(why, picked, false));
        }

        void keep(std::shared_ptr<const net::ParcelIn> parcel)
        {
            s_keeping = std::make_shared<Keeping>();
            std::thread(
                [keeping = s_keeping, parcel = std::move(parcel), md5 = s_md5]
                {
                    std::string why;
                    // As a scan would have it (custom/library.h).
                    const std::filesystem::path folder = custom::ownFolder().lexically_normal() / "Online";
                    keeping->song = custom::unpacked(parcel->bytes(), md5, folder, why);
                    if (keeping->song)
                        std::cerr << "[online] song kept: " << custom::title(*keeping->song) << std::endl;
                    else
                        std::cerr << "[online] song not kept: " << why << std::endl;
                    keeping->done = true;
                })
                .detach();
        }

        void pack(std::shared_ptr<const custom::Song> song)
        {
            s_packing = std::make_shared<Packing>();
            s_packing->md5 = song->chartMd5;
            std::thread(
                [packing = s_packing, song = std::move(song)]
                {
                    std::string why;
                    packing->bytes = custom::packed(*song, net::kMostParcel - 65536u, why); // and its heads
                    if (packing->bytes)
                        std::cerr << "[online] sending the song: " << custom::title(*song) << ", " << packing->bytes->size()
                                  << " bytes" << std::endl;
                    else
                        std::cerr << "[online] not sending the song: " << custom::title(*song) << ", " << why << std::endl;
                    packing->done = true;
                })
                .detach();
        }

        // P2's PC, with P1's pick waiting on it or not.
        void get(bool red, const std::string &picked)
        {
            // One kept is in the list whatever became of its pick.
            bool failed = false;
            if (s_keeping && s_keeping->done)
            {
                if (s_keeping->song)
                {
                    custom::catalog().add(*s_keeping->song);
                    custom::catalog().refresh();
                }
                failed = !s_keeping->song;
                s_keeping.reset();
            }

            const std::string md5 = chartOf(picked);
            if (s_step != Step::kNone && (picked.empty() || md5 != s_md5))
            {
                // Taken here, or given up there.
                online::gettingPick(false);
                online::endParcel();
                s_step = Step::kNone;
            }
            if (std::exchange(s_lacked, false) && !picked.empty() && !isMd5(md5) && s_step == Step::kNone)
            {
                if (picked != s_lacking)
                    s_lackingSince = nowMs();
                s_lacking = picked;
                if (nowMs() - s_lackingSince >= kLacksMs)
                {
                    s_md5 = md5;
                    refuse(online::Refused::kLacks, picked);
                }
            }
            if (picked.empty())
                s_lacking.clear();
            if (s_step == Step::kNone)
            {
                if (!isMd5(md5) || !custom::catalog().withChart(md5).empty())
                    return quiet();
                std::cerr << "[online] the song picked is not on this PC: getting it" << std::endl;
                s_md5 = md5;
                s_step = Step::kComing;
                online::gettingPick(true);
                online::askParcel(md5);
            }
            if (red && s_step == Step::kComing)
                return refuse(online::Refused::kCancelled, picked);

            if (s_step == Step::kComing)
            {
                const online::Parcel parcel = online::parcel();
                if (parcel.state == online::Parcel::kRefused || parcel.state == online::Parcel::kNone)
                    return refuse(parcel.why == online::Refused::kNoWord ? online::Refused::kFailed : parcel.why, picked);
                // The one before it may still be being kept.
                if (parcel.state == online::Parcel::kWhole && !s_keeping)
                {
                    keep(online::takeParcel());
                    s_step = Step::kKeeping;
                }
                else
                {
                    moving("BAIXANDO MUSICA", parcel.part);
                }
            }
            if (s_step == Step::kKeeping)
            {
                if (failed)
                    return refuse(online::Refused::kFailed, picked);
                keeping();
                if (!s_keeping)
                {
                    s_step = Step::kHere;
                    online::gettingPick(false);
                }
            }
            if (s_step == Step::kRefused)
                quiet();
        }

        // P1's PC, whose player's pick the other may have to get.
        void give(bool red)
        {
            const std::string pick = online::pick(), md5 = chartOf(pick);
            const online::Parcel parcel = online::parcel();
            const bool asked = parcel.state == online::Parcel::kAsked;
            if (s_packing && s_packing->done)
            {
                if (asked && parcel.key == s_packing->md5)
                    online::giveParcel(std::move(s_packing->bytes));
                s_packing.reset();
            }
            else if (asked && !s_packing)
            {
                // The song just picked, and no other of this PC's.
                const auto song = isMd5(md5) && parcel.key == md5
                                      ? custom::catalog().find(custom::catalog().withChart(md5))
                                      : nullptr;
                if (song)
                    pack(song);
                else
                    online::giveParcel(std::nullopt);
            }

            const std::string was = std::exchange(s_picked, pick);
            if (const auto why = online::takeRefused(); why != online::Refused::kNoWord)
                return say(over(why, pick.empty() ? was : pick, true));
            if (pick.empty())
            {
                online::endParcel();
                return quiet();
            }
            if (parcel.state == online::Parcel::kWhole)
                return keeping();
            // Once ended here, it is until the other PC says so too.
            if (!online::peerGetting() || parcel.state == online::Parcel::kRefused)
                return;
            moving("ENVIANDO MUSICA", parcel.part);
            if (red)
                online::endParcel();
        }
    }

    std::string shared(const std::string &song)
    {
        const auto custom = song.starts_with("cs_") ? custom::catalog().find(song) : nullptr;
        return custom ? kByChart + custom->chartMd5 : song;
    }

    std::string here(const std::string &name)
    {
        const std::string md5 = chartOf(name);
        const std::string song = isMd5(md5) ? custom::catalog().withChart(md5) : "";
        return song.empty() ? name : song;
    }

    void poll(uint16_t held, const std::string &picked)
    {
        const bool red = (held & ~s_held & kRed) != 0u;
        s_held = held;
        if (online::songPlayer() == 0)
            give(red);
        else
            get(red, picked);
    }

    void say(const std::string &line, double ms)
    {
        s_line = line;
        s_under.clear();
        s_until = nowMs() + ms;
    }

    void unsay(const std::string &line)
    {
        if (s_line == line)
            s_line.clear();
    }

    void install()
    {
        // {ghc_online_lacks}: the other player's pick is on no list here.
        script::addCommand("ghc_online_lacks", [](const script::Call &) {
            s_lacked = true;
            return script::Node{};
        });
        // {ghc_online_note line|under}: the notice up, '' for none.
        script::addCommand("ghc_online_note", [](const script::Call &call) {
            if (s_until != 0.0 ? nowMs() >= s_until : !online::sharing())
                s_line.clear();
            return call.word(s_line.empty() ? "" : call.symbol(1) == "under" ? s_under : s_line);
        });
    }
}
