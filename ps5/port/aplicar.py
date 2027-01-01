"""Applies the PS5 port to a COPY of the game's source (never to the PC one).

    aplicar.py <src> <deps> <this folder>

Every change is inside __PROSPERO__ / if(PS5), so the copy still reads as the
PC source plus these; but for the menus' and the online play's own, which
testes/ tries in WSL's build of the same copy. Fails loudly when the source
has moved on.
"""
import pathlib, shutil, sys

src, deps, port = map(pathlib.Path, sys.argv[1:4])
MARK = "[ps5]"

def dep(name):
    return next(p for p in deps.iterdir() if p.name.rsplit("-", 1)[0] == name)

def edit(path, *changes):
    text = path.read_text(encoding="utf-8")
    for old, new in changes:
        if new in text:
            continue
        if text.count(old) != 1:
            sys.exit(f"{path}: {text.count(old)} matches for {old[:70]!r}")
        text = text.replace(old, new)
    if text != path.read_text(encoding="utf-8"):
        path.write_text(text, encoding="utf-8", newline="\n")
        print("changed", path.relative_to(path.parents[2]))

def put(a, b):
    """Copied when it differs, so an unchanged file is not compiled again."""
    if not b.exists() or a.read_bytes() != b.read_bytes():
        b.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(a, b)

for f in ("ps5.h", "ps5.cpp", "ps5_http.h", "ps5_libc_mais.c"):
    put(port / "novos/src/host" / f, src / "src/host" / f)
put(port / "ps5_libc_extras.c", src / "src/host/ps5_libc_extras.c")
put(port / "novos/src/ui/console_name.h", src / "src/ui/console_name.h")

edit(src / "CMakeLists.txt",
    ("    set(GHC_GLSLANG \"${GHC_HOST_GLSLANG}\")\n",
     "    set(GHC_GLSLANG \"${GHC_HOST_GLSLANG}\")\n    if(PS5)\n"
     "        target_compile_definitions(vk-bootstrap PRIVATE _DIRECT2DISPLAY)\n"
     "        # Its link-time code would lose the PS5's emulated TLS.\n"
     "        set_property(TARGET ps2_runtime PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE FALSE)\n    endif()\n"),
    ("add_executable(GHClassic\n",
     "if(PS5)\n    # C, apart from the game's C++ precompiled headers.\n    add_library(ps5_libc STATIC src/host/ps5_libc_extras.c src/host/ps5_libc_mais.c)\n"
     "    set_source_files_properties(src/host/ps5_libc_mais.c PROPERTIES COMPILE_OPTIONS -fno-builtin)\n"
     "    list(APPEND GHC_GAME_SOURCES src/host/ps5.cpp)\nendif()\nadd_executable(GHClassic\n"),
    ("# Winsock, for the online play's UDP transport",
     "if(PS5)\n    target_link_options(GHClassic PRIVATE -Wl,--allow-multiple-definition)\n    target_link_libraries(GHClassic PRIVATE ps5_libc SceUserService ScePad SceAudioOut SceSystemService)\nendif()\n"
     "# Winsock, for the online play's UDP transport"),
    # No curl there: src/host/ps5_http.h. GHC_PLAIN_HTTP has it on Linux too,
    # for the tests.
    ("add_library(ghc_curl INTERFACE)\nif(APPLE)\n",
     "add_library(ghc_curl INTERFACE)\nif(PS5 OR GHC_PLAIN_HTTP)\n"
     "    target_compile_definitions(ghc_curl INTERFACE GHC_PLAIN_HTTP)\nelseif(APPLE)\n"),
)

# No Discord there to tell.
edit(src / "src/online/discord_ipc.cpp",
    ("            for (const std::string &folder : folders())\n            {\n                const std::string path",
     "#ifdef __PROSPERO__\n            return -1;\n#endif\n"
     "            for (const std::string &folder : folders())\n            {\n                const std::string path"))

# The leaderboards' requests.
edit(src / "src/online/http.cpp",
    ("#include <curl/curl.h>\n#ifdef __linux__\n#include <dlfcn.h>\n#endif\n",
     '#ifdef GHC_PLAIN_HTTP\n#include "host/ps5_http.h"\n#else\n#include <curl/curl.h>\n#ifdef __linux__\n#include <dlfcn.h>\n#endif\n#endif\n'),
    ("        struct Curl\n        {\n",
     "#ifdef GHC_PLAIN_HTTP\n"
     "        Reply request(const std::string &url, const std::string &type, const std::string *body, const std::string &bearer,\n"
     "                      int seconds)\n        {\n"
     "            plain_http::Answer a = plain_http::request(url, type, body, bearer, seconds, kMostReply);\n"
     "            return {a.status, std::move(a.body)};\n        }\n#else\n"
     "        struct Curl\n        {\n"),
    ("            reply.status = static_cast<int>(status);\n            return reply;\n        }\n",
     "            reply.status = static_cast<int>(status);\n            return reply;\n        }\n#endif\n"))

edit(src / "src/main.cpp",
    ('#include "host/audio.h"\n', '#include "host/audio.h"\n#include "host/ps5.h"\n'),
    ("        std::cerr << message << std::endl;\n        if (!options.hidden)\n",
     "        std::cerr << message << std::endl;\n#ifdef __PROSPERO__\n        gh2::ps5::notify(message.c_str());\n"
     "        std::this_thread::sleep_for(std::chrono::seconds(4));\n        return 1;\n#endif\n        if (!options.hidden)\n"),
    ("#include <string>\n#include <vector>\n\nnamespace\n", "#include <string>\n#include <thread>\n#include <vector>\n\nnamespace\n"),
    ("    // --data, taken out before anything reads the data directory, --bind\n",
     "#ifdef __PROSPERO__\n    gh2::ps5::start();\n#endif\n"
     "    // --data, taken out before anything reads the data directory, --bind\n"),
    ("            if (!hostOptions.hidden)\n                SDL_OpenURL(",
     "#ifndef __PROSPERO__\n            if (!hostOptions.hidden)\n                SDL_OpenURL("),
    ("(gh2::disc::folder()).c_str());\n", "(gh2::disc::folder()).c_str());\n#endif\n"),
    ("    std::cerr.flush();\n    std::_Exit(0);\n",
     "    std::cerr.flush();\n#ifdef __PROSPERO__\n    gh2::ps5::leave();\n#endif\n    std::_Exit(0);\n"),
)

edit(src / "src/disc/made_cache.cpp",
    ("#else\n            std::error_code error;\n            return fs::read_symlink(",
     "#elif defined(__PROSPERO__)\n            return \"/app0/eboot.bin\";\n#else\n            std::error_code error;\n            return fs::read_symlink("))

edit(src / "src/host/owner.cpp",
    ("            return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;\n",
     "#ifdef __PROSPERO__\n            return pid == 0; // one game at a time\n#else\n"
     "            return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;\n#endif\n"))

edit(src / "src/host/update.cpp",
    ("        // An untagged build is no release and asks nothing.\n",
     "#ifdef __PROSPERO__\n        return false; // no curl there\n#endif\n"
     "        // An untagged build is no release and asks nothing.\n"))

edit(src / "src/host/log.cpp",
    ("#include <csignal>\n#include <execinfo.h>\n#include <sys/utsname.h>\n#include <unistd.h>\n",
     "#include <csignal>\n#ifndef __PROSPERO__\n#include <execinfo.h>\n#include <sys/utsname.h>\n#endif\n#include <unistd.h>\n"),
    ("#ifdef __APPLE__\n#include <mach/mach.h>", '#include "host/ps5.h"\n#ifdef __APPLE__\n#include <mach/mach.h>'),
    ("#else\n        void onCrash(int signal)\n", "#elif !defined(__PROSPERO__)\n        void onCrash(int signal)\n"),
    ("        SetUnhandledExceptionFilter(onCrash);\n#else\n",
     "        SetUnhandledExceptionFilter(onCrash);\n#elif defined(__PROSPERO__)\n        gh2::ps5::crashHandlers(crashLine);\n#else\n"),
    ("            cpu = text;\n#else\n        const auto field",
     "            cpu = text;\n#elif defined(__PROSPERO__)\n        os = \"PS5\";\n        cpu = \"Zen 2\";\n#else\n        const auto field"),
    ("                   ? info.resident_size\n                   : 0u;\n#else\n",
     "                   ? info.resident_size\n                   : 0u;\n#elif defined(__PROSPERO__)\n        return 0u;\n#else\n"),
)

edit(src / "src/host/log.cpp",
    # The log takes stderr's stream, and there not its number.
    ("            ::write(STDERR_FILENO, line, static_cast<size_t>(std::max(n, 0)));\n",
     "#ifdef __PROSPERO__\n            ::write(gh2::ps5::logFile(), line, static_cast<size_t>(std::max(n, 0)));\n#else\n"
     "            ::write(STDERR_FILENO, line, static_cast<size_t>(std::max(n, 0)));\n#endif\n"),
    ("        dup2(fileno(stderr), fileno(stdout));\n",
     "#ifndef __PROSPERO__\n        dup2(fileno(stderr), fileno(stdout));\n#endif\n"))

# The console's sockets: BSD's, but for how one does not block and for what
# networks it is on.
edit(src / "src/net/udp.cpp",
    ('#include "net/udp.h"\n', '#include "net/udp.h"\n#ifdef __PROSPERO__\n#include "host/ps5.h"\n#endif\n'),
    ("#else\n        const int flags = ::fcntl(m_fd, F_GETFL, 0);\n",
     "#elif defined(__PROSPERO__)\n        // SO_NBIO: fcntl is refused a socket (measured in FIFA Street 3's port).\n"
     "        const int nonblocking = 1;\n"
     "        if (::setsockopt(m_fd, SOL_SOCKET, 0x1200, &nonblocking, sizeof(nonblocking)) != 0)\n"
     "#else\n        const int flags = ::fcntl(m_fd, F_GETFL, 0);\n"),
    ("            close();\n            return false;\n        }\n        // Room for as many",
     "#ifndef __PROSPERO__ // (where recv() asks not to wait by itself too)\n            close();\n            return false;\n#endif\n"
     "        }\n        // Room for as many"),
    ("static_cast<int>(cap), 0,\n", "static_cast<int>(cap),\n#ifdef __PROSPERO__\n                                      MSG_DONTWAIT,\n#else\n"
     "                                      0,\n#endif\n"),
    ("        close();\n        m_fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);\n",
     "        close();\n#ifdef __PROSPERO__\n        s_port = localPort;\n#endif\n"
     "        m_fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);\n"),
    ("    std::string Address::text() const\n",
     "#ifdef __PROSPERO__\n    // The socket's port, and when it was last lost.\n    static uint16_t s_port = 0;\n"
     "    static std::chrono::steady_clock::time_point s_lost;\n#endif\n\n    std::string Address::text() const\n"),
    ("#include <algorithm>\n", "#include <algorithm>\n#include <chrono>\n"),
    # The console's rest takes a title's sockets from it.
    ("    int UdpSocket::recv(void *buf, size_t cap, Address &from)\n    {\n",
     "    int UdpSocket::recv(void *buf, size_t cap, Address &from)\n    {\n#ifdef __PROSPERO__\n"
     "        const auto now = std::chrono::steady_clock::now();\n"
     "        if (!isOpen() && s_port != 0 && now - s_lost > std::chrono::seconds(2))\n        {\n"
     "            s_lost = now;\n            open(s_port);\n        }\n#endif\n"),
    ("                    std::cerr << \"[online] recv: error \" << e << std::endl;\n",
     "#ifdef __PROSPERO__\n                {\n                    std::cerr << \"[online] recv: error \" << e << \", another socket\" << std::endl;\n"
     "                    close();\n                }\n#else\n"
     "                    std::cerr << \"[online] recv: error \" << e << std::endl;\n#endif\n"),
    ("        // For everyone().\n",
     "#ifdef __PROSPERO__\n        // As much of it as the console gives.\n"
     "        for (const int what : {SO_RCVBUF, SO_SNDBUF})\n"
     "            for (int size = room; size >= 1 << 16; size /= 2)\n"
     "                if (::setsockopt(m_fd, SOL_SOCKET, what, &size, sizeof(size)) == 0)\n"
     "                    break;\n#endif\n        // For everyone().\n"),
    ("#else\n        ifaddrs *found = nullptr;\n",
     "#elif defined(__PROSPERO__)\n        for (const ps5::Network &on : ps5::networks())\n            add(on.ip, on.mask);\n"
     "#else\n        ifaddrs *found = nullptr;\n"))

# A PC may have the game on another port: of the two folders made to play side
# by side on one, the second listens on 7778. The console, whose settings
# nobody opens, finds a host on either and is found from either (26/12: it
# asked on 7777 alone, and never saw the second folder's).
edit(src / "src/net/online.cpp",
    ("        // One looks for hosts: this PC says so if it is one.\n",
     """        // The ports the game is on, on one PC or another; and where other
        // games were heard from, the newest first, each asked by itself too.
        constexpr uint16_t kPorts[] = {7777u, 7778u};
        std::vector<net::Address> s_heardAt;
        void heardAt(const net::Address &from)
        {
            std::erase(s_heardAt, from);
            s_heardAt.insert(s_heardAt.begin(), from);
            if (s_heardAt.size() > 8u)
                s_heardAt.pop_back();
        }

        std::vector<net::Address> everywhere()
        {
            std::vector<net::Address> all;
            const auto add = [&](const net::Address &at)
            {
                if (std::find(all.begin(), all.end(), at) == all.end())
                    all.push_back(at);
            };
            for (const uint16_t port : {s_port, kPorts[0], kPorts[1]})
                for (const net::Address &at : s_sock.everyone(port))
                    add(at);
            for (const net::Address &at : s_heardAt)
                add(at);
            return all;
        }

        // One looks for hosts: this PC says so if it is one.
"""),
    ("            if (head.magic == kMagic && head.session == s_session)\n                return;\n",
     "            if (head.magic == kMagic && head.session == s_session)\n                return;\n"
     "            if (head.magic == kMagic)\n                heardAt(from);\n"),
    ("        // Asked of the one settings know, and of everyone on this PC's\n        // networks.\n",
     """        // Each address of the network by itself, a quarter of them at a
        // time: not every router carries what is for everyone.
        void askEach(const Header &look)
        {
            static uint32_t quarter = 0u;
            for (const net::Address &all : s_sock.everyone(s_port))
                for (uint32_t last = 1u + quarter; (all.ip >> 24) == 255u && all.ip != ~0u && last < 255u; last += 4u)
                    for (const uint16_t port : kPorts)
                        s_sock.sendTo({(all.ip & 0xffffffu) | last << 24, port}, &look, sizeof(look));
            quarter = (quarter + 1u) % 4u;
        }

        // A host nobody has joined says so unasked: a PC on one of those
        // ports may be asking on the other.
        double s_saidAt = 0.0;
        void announce(double now)
        {
            if (!open(now) || now - s_saidAt < kLookEvery)
                return;
            s_saidAt = now;
            for (const net::Address &at : everywhere())
                answer(at, now);
        }

        double s_lookSince = 0.0;
        std::string s_askedAt; // as the log was last told, so many times
        int s_askedTold = 0;

        // Asked of the one settings know, and of everyone on this PC's
        // networks.
"""),
    ("            for (const net::Address &all : s_sock.everyone(s_port))\n                s_sock.sendTo(all, &look, sizeof(look));\n",
     """            std::string asked;
            for (const net::Address &at : everywhere())
                asked += " " + at.text() + (s_sock.sendTo(at, &look, sizeof(look)) ? "" : " (error " + std::to_string(errno) + ")");
            if (std::exchange(s_askedAt, asked) != asked && s_askedTold++ < 20)
                std::cerr << "[online] looking for hosts at" << asked << std::endl;
            if (s_rooms.all().empty() && now - s_lookSince >= 1000.0)
                askEach(look);
"""),
    ("            if (s_looking)\n                ask(now);\n", "            if (s_looking)\n                ask(now);\n            announce(now);\n"),
    ("        s_lookedAt = -1e9;\n", "        s_lookedAt = -1e9;\n        s_lookSince = nowMs();\n"),
    ("            s_rooms.heard(now, std::move(room));\n",
     "            const size_t were = s_rooms.all().size();\n            const std::string who = room.name + \" at \" + from.text();\n"
     "            s_rooms.heard(now, std::move(room));\n            if (s_rooms.all().size() != were)\n"
     "                std::cerr << \"[online] a host: \" << who << std::endl;\n"),
    ("#include <atomic>\n", "#include <atomic>\n#include <cerrno>\n"))

# One who joins goes by their name from the first packet, not from the next
# poll of Multiplayer's screen; and one from a game that does not yet is
# waited on for it. A guest was "PLAYER 2 ENTROU" the first time (26/12).
edit(src / "src/ui/players.cpp",
    ("        script::addCommand(\"ghc_online_host\", [](const script::Call &) {\n",
     "        static const auto named = []\n        {\n            if (const std::string name = holder(0); !name.empty())\n                online::tellName(name);\n        };\n"
     "        script::addCommand(\"ghc_online_host\", [](const script::Call &) {\n            named();\n"),
    ("        script::addCommand(\"ghc_online_join\", [](const script::Call &call) {\n",
     "        script::addCommand(\"ghc_online_join\", [](const script::Call &call) {\n            named();\n"))
edit(src / "src/ui/online_menus.cpp",
    ('return online::peerName().empty() ? "PLAYER 2" : online::peerName(); }\n',
     'return online::peerName().empty() ? "CONVIDADO" : online::peerName(); }\n        double s_namelessAt = 0.0; // P2 is in, and has said no name\n'),
    ("        if (up.name != kMain && std::exchange(s_with, with) != with",
     "        const bool nameless = with && !s_with && !s_guest && online::peerName().empty();\n"
     "        s_namelessAt = !nameless ? 0.0 : s_namelessAt != 0.0 ? s_namelessAt : nowMs();\n"
     "        const bool waits = nameless && nowMs() - s_namelessAt < 1000.0;\n"
     "        if (up.name != kMain && !waits && std::exchange(s_with, with) != with"))

# A title there is closed from the console's own menu, so no Quit: the main
# menu is GH2's own five rows again, as large as they were (asked for 26/12).
edit(src / "src/ui/dta/main_menu.dta",
    ("         {$this add_quit}\n", "         ; No Quit on the console.\n"))

# Online is on there from the start, so Multiplayer asks for the two on this
# console too.
edit(src / "src/ui/dta/main_menu.dta",
    ("(ghc_online_ask_host ghc_online_ask_join) $current}",
     "(ghc_online_ask_host ghc_online_ask_join ghc_online_ask_here) $current}"),
    ("            (TRUE\n               {ghc_select}\n               {ghc_online_rooms look 1}\n",
     "            ; The two players here, off line.\n"
     "            ({== $option ghc_online_ask_here}\n"
     "               {ghc_select}\n               {$this ghc_online_shut}\n               {ui goto_screen multi_screen}\n            )\n"
     "            (TRUE\n               {ghc_select}\n               {ghc_online_rooms look 1}\n"))
edit(src / "src/ui/players.cpp",
    ('locale::add("ghc_online_ask", "MULTIPLAYER ONLINE");', 'locale::add("ghc_online_ask", "MULTIPLAYER");'),
    ('        locale::add("ghc_online_ask_join", "ENTRAR COMO CLIENTE (PLAYER 2)");\n',
     '        locale::add("ghc_online_ask_join", "ENTRAR COMO CLIENTE (PLAYER 2)");\n'
     '        locale::add("ghc_online_ask_here", "MODO LOCAL");\n'),
    ("            else if (online::active() && (!first || online::inLobby()))\n", "            else if (online::inLobby())\n"))
# Who plays, on the console (asked for 26/12): its own player goes by their
# name there, never asked, the profile they had made here before renamed to
# it, once. Only the second of two players here is asked, for a nick or to
# play as a guest, and a nick of theirs is kept apart.
edit(src / "src/ui/nick.h",
    ("    // The scripts' commands and text, before theirs are run.\n",
     """    // Whoever's controller seat `seat` has, by the name the console has them
    // by, in the letters a nick has; "" where it gives none.
    std::string consoleName(int seat);
    // That seat's player signed in by it, unasked; false with none to have.
    bool signInFromConsole(int seat);

    // The scripts' commands and text, before theirs are run.
"""),
    ("#include <cstdint>\n", "#include <cstdint>\n#include <string>\n"))
edit(src / "src/ui/nick.cpp",
    ('#include "host/devices.h"\n', '#include "host/devices.h"\n#include "host/input.h"\n#include "host/ps5.h"\n'),
    ('#include "save/profiles.h"\n', '#include "save/profiles.h"\n#include "save/save.h"\n'),
    ('#include "ui/nick_text.h"\n', '#include "ui/console_name.h"\n#include "ui/nick_text.h"\n'),
    ("#include <algorithm>\n#include <atomic>\n", "#include <algorithm>\n#include <atomic>\n#include <cctype>\n"),
    ("        // dta/nick.dta's:\n",
     """        bool same(const std::string &a, const std::string &b)
        {
            return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                              [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
        }
        // What seat `seat`'s player goes by, a profile's name or a guest's.
        std::string goesBy(int seat)
        {
            const auto profile = save::seatProfile(seat);
            return profile ? save::profiles().names[static_cast<size_t>(*profile)] : save::seatGuest(seat);
        }

        // dta/nick.dta's:
        // {ghc_nick console <seat>}: 1 with that seat's player gone by the
        //   console's name for them, which is not theirs to change here.
"""),
    ("            if (op == \"known\")\n            {\n",
     """            if (op == "console")
            {
                const std::string name = consoleName(call.index(2));
                return number(!name.empty() && same(name, goesBy(call.index(2))) ? 1u : 0u);
            }
            if (op == "known" && signInFromConsole(call.index(2)))
                return number(1u);
            if (op == "known")
            {
"""),
    ("        // {ghc_nick kept}: that nick, \"\" for none.\n",
     "        // {ghc_nick kept <seat>}: that nick, \"\" for none; the second player's\n        //   here is kept apart from the first's.\n"),
    # With no nick kept and none from the console, its first profile is offered.
    ('            if (op == "kept")\n                return call.word(kept);\n',
     """            if (op == "kept" && call.index(2) > 0)
                return call.word(save::state("player 2", "nick"));
            if (op == "kept")
            {
                if (kept.empty())
                    for (const std::string &name : save::profiles().names)
                        if (!name.empty())
                            return call.word(name);
                return call.word(kept);
            }
"""),
    ("                const bool keeps = call.number(4) != 0.0f;\n",
     """                const bool keeps = call.number(4) != 0.0f;
                if (const int seat = call.index(2); seat > 0)
                {
                    if (keeps)
                        save::keepState("player 2", "nick", nick);
                    // The first player's profile stays theirs.
                    if (keeps && !same(nick, goesBy(0)))
                        save::signInAs(seat, nick);
                    else
                        save::keepSeatGuest(seat, nick);
                    std::cerr << "[online] P" << seat + 1 << " goes by " << nick << (keeps ? ", kept" : " for this run")
                              << std::endl;
                    return {};
                }
"""),
    ("    bool typing() { return s_typing; }\n",
     """    std::string consoleName(int seat) { return inLetters(ps5::userName(seatDevice(seat))); }

    bool signInFromConsole(int seat)
    {
        const std::string name = consoleName(seat);
        if (name.empty())
            return false;
        if (save::state("console", "named").empty())
        {
            const save::Profiles had = save::profiles();
            const auto &names = had.names;
            if (had.here(0) && std::none_of(names.begin(), names.end(), [&](const std::string &n) { return same(n, name); }))
            {
                std::cerr << "[ps5] the profile " << names[0] << " is " << name << " now" << std::endl;
                save::nameProfile(0, name);
            }
            save::keepState("console", "named", "1");
        }
        save::signInAs(seat, name);
        std::cerr << "[ps5] P" << seat + 1 << " is the console's " << name << std::endl;
        return true;
    }

    bool typing() { return s_typing; }
"""))
edit(src / "src/ui/players.cpp",
    ('#include "ui/hud_mode.h"\n#include "ui/seat_colors.h"\n', '#include "ui/hud_mode.h"\n#include "ui/nick.h"\n#include "ui/seat_colors.h"\n'),
    ("            if (first && !nick.empty())\n                save::signInAs(seat, nick);\n",
     "            // The console's own player: P1, or whichever seat is theirs online.\n"
     "            const int local = online::localSeat();\n"
     "            if (seat == (local < 0 ? 0 : local) && nick::signInFromConsole(seat))\n                return true;\n"
     "            if (first && !nick.empty())\n                save::signInAs(seat, nick);\n"))
edit(src / "src/ui/dta/nick.dta",
    ("            {if_else {== {ghc_nick kept} \"\"}\n", "            {if_else {== {ghc_nick kept [seat]} \"\"}\n"),
    ("            ({== $option ghc_nick_kept} {ghc_nick kept})\n            ({&& {== $option ghc_nick_type} {!= {ghc_nick kept} \"\"}} {localize ghc_nick_other})\n",
     "            ({== $option ghc_nick_kept} {ghc_nick kept [seat]})\n            ({&& {== $option ghc_nick_type} {!= {ghc_nick kept [seat]} \"\"}} {localize ghc_nick_other})\n"),
    ("               {ghc_nick take [seat] {ghc_nick kept} 1}\n", "               {ghc_nick take [seat] {ghc_nick kept [seat]} 1}\n"))
# The console's player's own menu has no PROFILE page, whose rows are the nick
# and the profile's name: it starts at LEADERBOARDS.
edit(src / "src/ui/dta/profiles.dta",
    ("            [main_rows]\n",
     "            {if_else {ghc_nick console [seat]}\n"
     "               (ghc_profile_board ghc_profile_frets ghc_profile_hud ghc_profile_drop)\n"
     "               [main_rows]}\n"),
    ("                  {$this turn none {switch [page] (ghc_profile_board 1) (ghc_profile_hud 3) 0}}\n",
     "                  {$this turn none\n"
     "                     {'-' {switch [page] (ghc_profile_board 1) (ghc_profile_hud 3) 0}\n"
     "                        {if_else {ghc_nick console [seat]} 1 0}}}\n"))

edit(src / "src/host/input.cpp",
    ('#include "host/owner.h"\n', '#include "host/owner.h"\n#include "host/ps5.h"\n'),
    ("        s_open = true;\n        openDevices();\n",
     "        s_open = true;\n#ifdef __PROSPERO__\n        ps5::pads();\n#endif\n        openDevices();\n"),
    ("        const bool virtualChanged = syncVirtualControllers();\n",
     "#ifdef __PROSPERO__\n        if (s_open)\n            ps5::pads();\n#endif\n"
     "        const bool virtualChanged = syncVirtualControllers();\n"))

edit(src / "src/host/sdl_devices.cpp",
    ('#include "host/profiles.h"\n', '#include "host/profiles.h"\n#include "host/ps5.h"\n'),
    ("            d.isVirtual = SDL_IsJoystickVirtual(joystick);\n",
     "            d.isVirtual = SDL_IsJoystickVirtual(joystick);\n#ifdef __PROSPERO__\n"
     "            d.isVirtual = d.isVirtual && !ps5::isPad(joystick); // a real DualSense\n#endif\n"))

edit(src / "src/host/vulkan_frontend.cpp",
    ('#include "host/perf.h"\n', '#include "host/perf.h"\n#include "host/ps5.h"\n'),
    ("        const int width = settings::get(settings::kWidescreen) ? kWindowWidthWide : kWindowWidth;\n"
     "        s.window = s.hidden ? SDL_CreateWindow(title, width, kWindowHeight, flags)\n"
     "                            : host::window_place::open(title, width, kWindowHeight, flags);\n",
     "#ifdef __PROSPERO__\n        // A stand-in for SDL's events, the TV's size.\n"
     "        s.window = SDL_CreateWindow(title, 3840, 2160, 0);\n#else\n"
     "        const int width = settings::get(settings::kWidescreen) ? kWindowWidthWide : kWindowWidth;\n"
     "        s.window = s.hidden ? SDL_CreateWindow(title, width, kWindowHeight, flags)\n"
     "                            : host::window_place::open(title, width, kWindowHeight, flags);\n#endif\n"),
    ("        if (timing::fullscreen || (!s.hidden && settings::get(settings::kFullscreen)))\n",
     "#ifndef __PROSPERO__\n        if (timing::fullscreen || (!s.hidden && settings::get(settings::kFullscreen)))\n"),
    ("            SDL_SetWindowFullscreen(s.window, true);\n            SDL_SyncWindow(s.window);\n        }\n",
     "            SDL_SetWindowFullscreen(s.window, true);\n            SDL_SyncWindow(s.window);\n        }\n#endif\n"),
    ("        volkInitializeCustom(reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr()));\n"
     "        Uint32 extensionCount = 0;\n"
     "        const char *const *extensions = SDL_Vulkan_GetInstanceExtensions(&extensionCount);\n",
     "#ifdef __PROSPERO__\n        volkInitializeCustom(ps5::vulkanEntry());\n"
     "        // vk-bootstrap adds VK_KHR_surface and VK_KHR_display.\n"
     "        Uint32 extensionCount = 0;\n        const char *const *extensions = nullptr;\n#else\n"
     "        volkInitializeCustom(reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr()));\n"
     "        Uint32 extensionCount = 0;\n"
     "        const char *const *extensions = SDL_Vulkan_GetInstanceExtensions(&extensionCount);\n#endif\n"),
    ("        if (!SDL_Vulkan_CreateSurface(s.window, s.instance.instance, nullptr, &s.surface))\n",
     "#ifdef __PROSPERO__\n        int tvWidth = 0, tvHeight = 0;\n"
     "        if (const VkResult made = ps5::createSurface(s.instance.instance, &s.surface, &tvWidth, &tvHeight);\n"
     "            made != VK_SUCCESS)\n        {\n"
     "            std::cerr << \"[ps5] surface: VkResult \" << made << std::endl;\n            return false;\n        }\n"
     "        SDL_SetWindowSize(s.window, tvWidth, tvHeight);\n        if (false)\n#else\n"
     "        if (!SDL_Vulkan_CreateSurface(s.window, s.instance.instance, nullptr, &s.surface))\n#endif\n"),
)
edit(src / "lib/PS2Recomp/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp",
    ("    thread_local GSCpuBackend snapshotBackend;\n",
     "#ifdef __PROSPERO__\n    // Aligned past what a PS5 thread's own storage goes to.\n"
     "    thread_local const std::unique_ptr<GSCpuBackend> held = std::make_unique<GSCpuBackend>();\n"
     "    GSCpuBackend &snapshotBackend = *held;\n#else\n    thread_local GSCpuBackend snapshotBackend;\n#endif\n"),
    ("#include <iostream>\n", "#include <iostream>\n#include <memory>\n"))

def marks(path, *steps):
    """A line in the log before each of these: how far the start went. (None in
    the text an edit above put in, which would then go in again.)"""
    edit(path, *((at, f'{at[:len(at) - len(at.lstrip(" "))]}gh2::ps5::{call};\n{at}') for call, at in steps))

marks(src / "src/main.cpp",
    ('mark("finding the disc")', "        discPath = gh2::disc::find();\n"),
    ('mark("the other discs")', "        // The other games' discs from beside it, unless the run named its own.\n"),
    ('mark("reading the disc")', "    std::string why;\n    const std::vector<uint8_t> elf = gh2::disc::bootElf(discPath, why);\n"),
    ('mark("the runtime")', "    PS2Runtime runtime;\n"),
    ('mark("the memory")', '    if (!runtime.initialize("Guitar Hero Classic"))\n'),
    ('mark("the disc into the runtime")', "    // The disc serves cdrom0: in place of the ELF's directory.\n"),
    ('mark("the game\'s program")', "    // loadELF takes a file, so the executable goes through a temporary one.\n"),
    ('mark("the game")', "    runtime.run();\n"),
    ('mark("the end")', "    // Guest threads may still hold host resources; skip static destructors.\n"),
)
marks(src / "src/host/vulkan_frontend.cpp",
    ('mark("SDL")', "        if (!SDL_Init(SDL_INIT_VIDEO))\n"),
    ('mark("the window")', "        SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;\n"),
    ('mark("Vulkan")', "        // The window loaded the Vulkan library; volk takes its entry point.\n"),
    ('mark("the TV")', "        volkLoadInstance(s.instance.instance);\n"),
    ('mark("the GPU")', "        auto physical = vkb::PhysicalDeviceSelector(s.instance, s.surface).set_minimum_version(1, 0).select();\n"),
    ('mark("the memory of the GPU")', "        VmaVulkanFunctions functions{};\n"),
    ('mark("the scene")', "        if (!s.scene.initialize(s.device.device, s.allocator, static_cast<VkSampleCountFlagBits>(samples), everySample))\n"),
    ('mark("the pictures to the TV")', "        if (!s.hidden && !s.createSwapchain())\n"),
    ('mark("the controllers")', "        // A hidden run is scripted; the player's controller stays out of it.\n"),
    ('mark("the sound")', "        openAudio(options.mute);\n"),
    ('mark("the video is up")', "        s.nextHiddenFrame = ps2x::host_clock::now();\n        s.applyFrameRate(runtime);\n"),
    # Once each, and the pictures counted.
    ('mark("the game\'s first picture")', "            s.bootDrawn = true;\n"),
    ("shown()", "            const VkResult presented = vkQueuePresentKHR(s.queue, &info);\n"),
    ("beat()", "        const bool kept = !moviePlaying && s.bootPicture.has_value();\n"),
)
# Only a new picture of the game's counts.
edit(src / "src/host/vulkan_frontend.cpp",
    ("        gh2::ps5::beat();\n        const bool kept",
     "        if (isNew || moviePlaying)\n            gh2::ps5::beat();\n        const bool kept"))
edit(src / "lib/PS2Recomp/ps2xRuntime/src/lib/ps2_runtime.cpp",
    ("namespace ps2_stubs\n{\n    void resetSifState();\n}\n",
     "namespace ps2_stubs\n{\n    void resetSifState();\n}\n\n#ifdef __PROSPERO__\nnamespace gh2::ps5\n{\n"
     "    void watch(const char *name, uint64_t top); // src/host/ps5.h\n}\n#endif\n"),
    ("        ThreadNaming::SetCurrentThreadName(\"GameThread\");\n",
     "        ThreadNaming::SetCurrentThreadName(\"GameThread\");\n#ifdef __PROSPERO__\n"
     "        gh2::ps5::watch(\"game\", 0);\n#endif\n"))

sdl = dep("sdl3")
put(port / "ps5audio.c", sdl / "src/audio/dummy/SDL_dummyaudio.c")
edit(sdl / "src/filesystem/unix/SDL_sysfilesystem.c",
    ("char *SDL_SYS_GetBasePath(void)\n{\n",
     "char *SDL_SYS_GetBasePath(void)\n{\n#ifdef __PROSPERO__\n    return SDL_strdup(\"/app0/\");\n#endif\n"))

# The window's stand-in display is the TV: its rate is the game's clock's too.
# At 60 against its 59.94 a picture was dropped every 17 s, and one or two
# more waited their turn.
edit(sdl / "src/video/dummy/SDL_nullvideo.c",
    ("    mode.w = 1024;\n    mode.h = 768;\n",
     "#ifdef __PROSPERO__\n    mode.w = 3840;\n    mode.h = 2160;\n    mode.refresh_rate = 59.94f;\n#else\n"
     "    mode.w = 1024;\n    mode.h = 768;\n#endif\n"))

# The DualSense comes in as a virtual controller, HIDAPI or not.
edit(sdl / "CMakeLists.txt",
    ('"Enable the virtual-joystick driver" ON SDL_HIDAPI OFF)', '"Enable the virtual-joystick driver" ON SDL_JOYSTICK OFF)'))

stub, ray = deps / "raylib_stub", dep("raylib")
for f in ("CMakeLists.txt", "raylib_stub.c", "raylib_janela.c"):
    put(port / "raylib_stub" / f, stub / f)
for h in ("raylib.h", "raymath.h", "rlgl.h"):
    put(ray / "src" / h, stub / "src" / h)
for f in (ray / "src/external").glob("*.h"):
    put(f, stub / "src/external" / f.name)
print("done")
