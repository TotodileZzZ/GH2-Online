// The launcher's Controls page, over two pipes: the Controllers screen's own
// engine (device_screen.h) with no game around it. A line each way, its
// fields between tabs.
//
// Said, whenever it changes:
//   device <id> <kind> <pad|guitar> <label> <number> <changed> <controls x11>
//                       one a device, the keyboard last; `changed` has a 1 for
//                       each action input.ini has of its own, and controls are
//                       an action's own, between " / "
//   end                 that was all of them
//   held <id> <x11>     each action's amount, 0 to 100
//   binding <0|1>       whether a control is waited for
// Asked:
//   bind <id> <action>, clear <id> <action>, reset <id>, mode <id>, cancel
//   key <scancode> <0|1>   the launcher's window has the keyboard, not this

#include "host/controls_pipe.h"

#include "host/capture.h"
#include "host/device.h"
#include "host/device_screen.h"
#include "host/devices.h"
#include "host/input.h"
#include "host/layouts.h"
#include "host/profiles.h"
#include "host/scripted_devices.h"
#include "host/sdl_devices.h"
#include "host/seats.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace gh2
{
    namespace
    {
        using namespace input;

        std::mutex s_mutex;
        std::vector<std::string> s_asked;
        bool s_closed = false;

        std::vector<std::string> fields(const std::string &line)
        {
            std::vector<std::string> out;
            std::istringstream in(line);
            for (std::string field; std::getline(in, field, '\t');)
                out.push_back(field);
            return out;
        }

        std::string plain(std::string text)
        {
            std::replace_if(text.begin(), text.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
            return text;
        }

        // Which actions input.ini has of this device's, not its built-in
        // layout.
        std::string changed(const DeviceId &id)
        {
            const Device *d = deviceById(id);
            const Section *own = d ? sectionOf(d->sectionName, d->sectionGuid) : sectionOf("", "");
            std::string out;
            for (int a = 0; a < kActionCount; ++a)
                out += own && own->count(static_cast<Action>(a)) ? '1' : '0';
            return out;
        }

        std::string listed(const std::vector<DeviceView> &views)
        {
            std::ostringstream out;
            for (const DeviceView &v : views)
            {
                const bool pad = v.kind == DeviceKind::kKeyboard ? keyboardPlaysPad() : v.kind == DeviceKind::kGamepad;
                out << "device\t" << plain(v.id.text()) << '\t' << kindName(v.kind) << '\t' << (pad ? "pad" : "guitar") << '\t'
                    << plain(v.label) << '\t' << v.number << '\t' << changed(v.id);
                for (const std::vector<std::string> &controls : v.bound)
                {
                    out << '\t';
                    for (size_t i = 0; i < controls.size(); ++i)
                        out << (i ? " / " : "") << plain(controls[i]);
                }
                out << '\n';
            }
            out << "end\n";
            return out.str();
        }

        void answer(const std::vector<std::string> &ask, std::array<bool, SDL_SCANCODE_COUNT> &keys)
        {
            if (ask.empty())
                return;
            const std::string &what = ask[0];
            if (what == "key" && ask.size() == 3)
            {
                const int key = std::atoi(ask[1].c_str());
                if (key > 0 && key < SDL_SCANCODE_COUNT)
                    keys[static_cast<size_t>(key)] = ask[2] == "1";
                return;
            }
            if (what == "cancel")
                return cancelRebind();
#ifndef GHC_PLAYER_BUILD
            // A test's controller: plug <name> <vendor> <product> <type>, and
            // hold <name> <control>...
            if (what == "plug" && ask.size() == 5)
                return addVirtualController(ask[1], static_cast<uint16_t>(std::strtoul(ask[2].c_str(), nullptr, 16)),
                                            static_cast<uint16_t>(std::strtoul(ask[3].c_str(), nullptr, 16)),
                                            std::atoi(ask[4].c_str()));
            if (what == "unplug" && ask.size() == 2)
                return removeVirtualController(ask[1]);
            if (what == "hold" && ask.size() >= 2)
                return setVirtualController(ask[1], {ask.begin() + 2, ask.end()});
#endif
            if (ask.size() < 2)
                return;
            for (const DeviceView &v : deviceViews())
            {
                if (plain(v.id.text()) != ask[1])
                    continue;
                if (what == "reset")
                    return resetBindings(v.id);
                if (what == "mode")
                    return swapMode(v.id);
                for (int a = 0; ask.size() == 3 && a < kActionCount; ++a)
                    if (ask[2] == kActions[a].name)
                    {
                        if (what == "bind")
                            return startRebind(v.id, static_cast<Action>(a));
                        if (what == "clear")
                            return clearBinding(v.id, static_cast<Action>(a));
                    }
            }
        }
    }

    int runControlsPipe()
    {
        // As the game opens them, its window aside, so a controller has the
        // same name and GUID here as there.
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        {
            std::cerr << "[controls] init: " << SDL_GetError() << std::endl;
            return 1;
        }
        loadLayouts();
        openDevices();
        setControllersScreen(true);

        // Left at a read when the launcher goes: the exit ends it.
        std::thread([] {
            for (std::string line; std::getline(std::cin, line);)
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                const std::lock_guard<std::mutex> lock(s_mutex);
                s_asked.push_back(line);
            }
            const std::lock_guard<std::mutex> lock(s_mutex);
            s_closed = true;
        }).detach();

        const Seats seats;
        std::array<bool, SDL_SCANCODE_COUNT> keys{};
        std::string list;
        std::map<std::string, std::string> held;
        int waiting = -1;
        for (bool opened = true;; opened = false)
        {
            bool came = false;
            for (SDL_Event e; SDL_PollEvent(&e);)
                came |= e.type == SDL_EVENT_JOYSTICK_ADDED || e.type == SDL_EVENT_JOYSTICK_REMOVED;
            if (syncVirtualControllers() || came)
                openDevices();
            std::vector<std::string> asked;
            {
                const std::lock_guard<std::mutex> lock(s_mutex);
                if (s_closed)
                    break;
                asked.swap(s_asked);
            }
            for (const std::string &line : asked)
            {
                // One pressed at once is bound before the next look: said all
                // the same.
                if (line.starts_with("bind\t"))
                    waiting = -1;
                answer(fields(line), keys);
            }

            readSdlDevices();
            std::vector<Read> reads;
            for (Device &d : devices())
            {
                Read r{d.id, d.name, d.kind, d.label};
                play(d.profile, d.now, keys.data(), r.held);
                reads.push_back(r);
            }
            Read r{DeviceId::keyboard(), "keyboard", DeviceKind::kKeyboard, "keyboard"};
            play(keyboardLayout(), Snapshot{}, keys.data(), r.held);
            reads.push_back(r);
            screenPoll(reads, keys.data(), opened, seats, SDL_GetTicks());

            const std::vector<DeviceView> views = deviceViews();
            std::string out;
            if (const std::string now = listed(views); now != list)
                out += list = now;
            for (const DeviceView &v : views)
            {
                std::string line = "held\t" + plain(v.id.text());
                for (const float amount : v.amount)
                    line += "\t" + std::to_string(std::lround(std::clamp(amount, 0.0f, 1.0f) * 20.0f) * 5);
                if (std::string &was = held[v.id.text()]; was != line)
                    out += (was = line) + "\n";
            }
            if (const int now = rebinding() ? 1 : 0; now != waiting)
            {
                waiting = now;
                out += "binding\t" + std::to_string(now) + "\n";
            }
            if (!out.empty())
                std::cout << out << std::flush;
            if (!std::cout)
                break;
            SDL_Delay(8);
        }
        closeDevices();
        SDL_Quit();
        std::_Exit(0);
    }
}
