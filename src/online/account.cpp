#include "online/account.h"

#include "online/http.h"
#include "online/json.h"
#include "save/profiles.h"
#include "save/save.h"
#include "settings/settings.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace gh2::account
{
    namespace
    {
        // Not GHClassic's "online": a session of its service's in a state.ini
        // brought here is never sent to ours.
        constexpr const char *kSection = "gh2online";
        constexpr auto kLookEvery = std::chrono::seconds(20);
        constexpr uint32_t kConfirmMs = 4000;

        std::string key(int profile, const char *field)
        {
            return "p" + std::to_string(profile + 1) + "_" + field;
        }

        // The sign-in being waited on, if any.
        struct Attempt
        {
            int profile = -1;
            bool waiting = false, failed = false;

            // Shared with the polling thread.
            std::mutex lock;
            std::atomic<uint64_t> gen{0}; // the attempt the thread works for; a newer one ends it
            bool ready = false;           // the thread is done, with a session or none
            std::optional<Linked> got;
        };
        Attempt s_attempt;
        uint32_t s_version = 1;
        int s_confirmProfile = -1;
        uint32_t s_confirmAt = 0;

        // The attempt under way ended and its thread told to stop.
        uint64_t nextAttempt()
        {
            std::lock_guard lock(s_attempt.lock);
            s_attempt.ready = false;
            return ++s_attempt.gen;
        }

        void cancel()
        {
            nextAttempt();
            s_attempt.waiting = s_attempt.failed = false;
            ++s_version;
        }

        // Asks the service for a session for `name`: the account `device` made
        // there before, else a new one.
        void signIn(uint64_t gen, std::string url, std::string device, std::string name)
        {
            std::optional<Linked> got;
            const auto reply = online::postForm(url + "/v1/auth/device", {{"device", device, {}}, {"name", name, {}}}, {}, 10);
            if (const auto parsed = json::parse(reply.body); reply.status == 200 && parsed)
                got = Linked{parsed->text("token"), parsed->text("pid"), parsed->num("number"), parsed->text("name")};
            std::lock_guard lock(s_attempt.lock);
            if (s_attempt.gen != gen)
                return;
            s_attempt.ready = true;
            s_attempt.got = std::move(got);
        }

        // The service's addresses (board_url), and the first of them that
        // answered when last looked: the same PC by the LAN or ZeroTier.
        struct Service
        {
            std::vector<std::string> urls;
            std::mutex lock;
            std::string found;
        };

        void look(Service &its)
        {
            for (;; std::this_thread::sleep_for(kLookEvery))
            {
                std::string found;
                for (const std::string &url : its.urls)
                    if (online::get(url + "/v1/hello", {}, 3).body.find("gh2-online") != std::string::npos)
                    {
                        found = url;
                        break;
                    }
                std::lock_guard lock(its.lock);
                if (!found.empty() && found != its.found)
                    std::cerr << "[account] the leaderboards answer at " << found << std::endl;
                if (!found.empty())
                    its.found = found;
            }
        }

        // Never destroyed: its thread may still be running as the game exits.
        Service &service()
        {
            static Service *const its = []
            {
                auto *made = new Service;
                const char *fixed = std::getenv("GHC_BOARD_URL");
                std::istringstream words(fixed && *fixed ? std::string(fixed) : settings::text(settings::kBoardUrl));
                for (std::string url; words >> url;)
                {
                    while (url.ends_with('/'))
                        url.pop_back();
                    made->urls.push_back(url);
                }
                if (!made->urls.empty())
                    made->found = made->urls.front();
                if (made->urls.size() > 1u)
                    std::thread(look, std::ref(*made)).detach();
                return made;
            }();
            return *its;
        }

        void fail(const std::string &why)
        {
            std::cerr << "[account] sign in failed: " << why << std::endl;
            s_attempt.waiting = false;
            s_attempt.failed = true;
            ++s_version;
        }

        // What the thread left, taken in on the game's thread, and a SIGN
        // OUT? nobody pressed again let go.
        void take()
        {
            if (s_confirmProfile >= 0 && SDL_GetTicks() - s_confirmAt > kConfirmMs)
            {
                s_confirmProfile = -1;
                ++s_version;
            }
            std::optional<Linked> got;
            {
                std::lock_guard lock(s_attempt.lock);
                if (!s_attempt.ready)
                    return;
                s_attempt.ready = false;
                got = std::exchange(s_attempt.got, std::nullopt);
            }
            if (!got)
                return fail("no answer");
            if (got->token.empty() || got->pid.empty())
                return fail("the service's answer made no sense");
            const int profile = s_attempt.profile;
            const save::Profiles profiles = save::profiles();
            if (!profiles.here(profile))
                return fail("that profile is gone");
            // An account is one person: it signs in on one profile.
            for (int other = 0; other < save::kProfiles; ++other)
                if (other != profile)
                    if (const auto has = linked(other); has && has->pid == got->pid)
                        return fail("already signed in as " + profiles.names[static_cast<size_t>(other)]);
            save::keepState(kSection, key(profile, "token"), got->token);
            save::keepState(kSection, key(profile, "pid"), got->pid);
            save::keepState(kSection, key(profile, "number"), std::to_string(got->number));
            save::keepState(kSection, key(profile, "name"), got->name);
            setAsk(profile, false);
            // A first sign-in sent this profile's name; one signing in again
            // gets whatever it has had since.
            if (!got->name.empty() && profiles.names[static_cast<size_t>(profile)] != got->name)
                save::nameProfile(profile, got->name);
            s_attempt.waiting = s_attempt.failed = false;
            ++s_version;
        }
    }

    bool hasService() { return !service().urls.empty(); }

    std::string serviceUrl()
    {
        std::lock_guard lock(service().lock);
        return service().found;
    }

    std::optional<Linked> linked(int profile)
    {
        if (!hasService())
            return std::nullopt;
        Linked out;
        out.token = save::state(kSection, key(profile, "token"));
        if (out.token.empty())
            return std::nullopt;
        out.pid = save::state(kSection, key(profile, "pid"));
        out.number = std::atoi(save::state(kSection, key(profile, "number")).c_str());
        out.name = save::state(kSection, key(profile, "name"));
        return out;
    }

    void unlink(int profile)
    {
        std::cerr << "[account] profile " << profile + 1 << " signed out" << std::endl;
        for (const char *field : {"token", "pid", "number", "name"})
            save::keepState(kSection, key(profile, field), "");
        // One under way too: a deleted profile's must not land on the next
        // one made in its place.
        if (s_attempt.profile == profile)
            cancel();
        ++s_version;
    }

    bool ask(int profile)
    {
        return hasService() && !linked(profile) && save::state(kSection, key(profile, "ask")) != "no";
    }

    void setAsk(int profile, bool ask)
    {
        save::keepState(kSection, key(profile, "ask"), ask ? "" : "no");
    }

    bool anySignedIn()
    {
        for (int profile = 0; profile < save::kProfiles; ++profile)
            if (linked(profile))
                return true;
        return false;
    }

    void renew(const std::string &pid, const std::string &token)
    {
        for (int profile = 0; profile < save::kProfiles; ++profile)
            if (const auto has = linked(profile); has && has->pid == pid)
                save::keepState(kSection, key(profile, "token"), token);
    }

    void adoptName(const std::string &pid, const std::string &was, const std::string &name)
    {
        if (name.empty())
            return;
        for (int profile = 0; profile < save::kProfiles; ++profile)
        {
            const auto has = linked(profile);
            if (!has || has->pid != pid)
                continue;
            save::keepState(kSection, key(profile, "name"), name);
            const save::Profiles profiles = save::profiles();
            if (profiles.here(profile) && was != name && profiles.names[static_cast<size_t>(profile)] == was)
            {
                save::nameProfile(profile, name);
                ++s_version;
            }
            return;
        }
    }

    uint32_t version()
    {
        take();
        return s_version;
    }

    std::string rowText(int profile)
    {
        take();
        if (!hasService())
            return "NO SERVER SET";
        if (s_attempt.waiting && s_attempt.profile == profile)
            return "SIGNING IN...";
        if (s_confirmProfile == profile)
            return "SIGN OUT?";
        if (linked(profile))
            return "SIGN OUT";
        if (s_attempt.failed && s_attempt.profile == profile)
            return "SIGN IN FAILED";
        return "SIGN IN";
    }

    void forget(int profile)
    {
        if (linked(profile))
            unlink(profile);
        save::keepState(kSection, key(profile, "device"), "");
    }

    void press(int profile)
    {
        take();
        if (!hasService())
            return;
        if (s_attempt.waiting && s_attempt.profile == profile)
            return cancel();
        if (linked(profile))
        {
            if (s_confirmProfile == profile)
            {
                s_confirmProfile = -1;
                unlink(profile);
                setAsk(profile, false);
            }
            else
            {
                s_confirmProfile = profile;
                s_confirmAt = SDL_GetTicks();
                ++s_version;
            }
            return;
        }
        const save::Profiles profiles = save::profiles();
        if (!profiles.here(profile))
            return;
        const std::string &name = profiles.names[static_cast<size_t>(profile)];
        std::string device = save::state(kSection, key(profile, "device"));
        if (device.empty())
        {
            device = online::randomId();
            save::keepState(kSection, key(profile, "device"), device);
        }
        const uint64_t gen = nextAttempt();
        s_attempt.profile = profile;
        s_attempt.waiting = true;
        s_attempt.failed = false;
        ++s_version;
        std::cerr << "[account] signing in " << name << std::endl;
        std::thread(signIn, gen, serviceUrl(), device, name).detach();
    }
}
