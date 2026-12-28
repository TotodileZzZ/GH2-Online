#!/usr/bin/env python3
"""A small launcher for GH Classic's two-player online (src/net/online.cpp).

It fills the [online] section of the right settings.ini and starts the game, so
there is no need to edit the file by hand. Who hosts and who joins is chosen in
the game, in Multiplayer. It works in two layouts:

  * source tree  (this file in <repo>/tools, built game in build/game): runs
    through tools/ghc.py and offers a one-click loopback test (two instances).
  * portable     (this file beside GHClassic.exe, as in the zip for another PC):
    writes settings.ini next to the exe and runs it; the disc comes from the
    PUT_DISC_HERE folder beside the exe.

Tkinter only, so it needs nothing beyond a normal Python install.

  python online_launcher.py
"""

import os
import re
import subprocess
import sys
from pathlib import Path

import tkinter as tk
from tkinter import filedialog, messagebox, ttk

HERE = Path(__file__).resolve().parent
if (HERE / "ghc.py").exists():  # source tree: <repo>/tools
    MODE = "source"
    ROOT = HERE.parent
    GHC = HERE / "ghc.py"
    GAME_EXE = ROOT / "build" / "game" / "GHClassic.exe"
else:  # portable: beside GHClassic.exe
    MODE = "portable"
    ROOT = HERE
    GHC = None
    GAME_EXE = HERE / "GHClassic.exe"

ONLINE_KEYS = ["online_mode", "online_peer_ip", "online_port", "online_peer_port", "online_delay_ms",
               "online_local_input", "player_name"]
DEFAULTS = {
    "online_mode": "off",
    "online_peer_ip": "",
    "online_port": "7777",
    "online_peer_port": "0",
    "online_delay_ms": "150",
    "online_local_input": "both",
    "player_name": "",
}


# Where each run reads its settings.ini.
#   portable -> beside the exe (the game runs portable when PUT_DISC_HERE is there)
#   source, default  -> --data stable  -> %APPDATA%\GHClassic
#   source, isolated -> --data build/data
def stable_dir() -> Path:
    appdata = os.environ.get("APPDATA")
    return Path(appdata) / "GHClassic" if appdata else ROOT / "build" / "data"


def isolated_dir() -> Path:
    return ROOT / "build" / "data"


def settings_path(isolated: bool) -> Path:
    if MODE == "portable":
        return GAME_EXE.parent / "settings.ini"
    return (isolated_dir() if isolated else stable_dir()) / "settings.ini"


def disc_in_put_folder() -> str:
    folder = GAME_EXE.parent / "PUT_DISC_HERE"
    if folder.is_dir():
        for p in sorted(folder.iterdir()):
            if p.suffix.lower() in (".iso", ".chd", ".bin"):
                return str(p)
    return ""


# settings.ini parsing that matches src/settings/settings.cpp: a "key = value"
# line, a '#' only a comment when a space is before it; the section is ignored.
def parse_assign(line: str):
    s = line.strip()
    if not s or s[0] in "#;[" or "=" not in s:
        return None
    key, _, rest = s.partition("=")
    cut = re.search(r"\s#", rest)
    if cut:
        rest = rest[: cut.start()]
    return key.strip(), rest.strip()


def read_online(path: Path) -> dict:
    values = dict(DEFAULTS)
    if path.exists():
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            got = parse_assign(line)
            if got and got[0] in values:
                values[got[0]] = got[1]
    return values


def _with_value(orig: str, value: str) -> str:
    eq = orig.find("=")
    left = orig[:eq]
    rest = orig[eq + 1 :]
    cut = re.search(r"\s#", rest)
    comment = rest[cut.start() :] if cut else ""
    return f"{left}= {value}{comment}"


# Update the online_* lines in place, keeping every other line as it was so no
# other setting is lost. Missing keys go under [online] (made if absent).
def write_online(path: Path, values: dict) -> None:
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines() if path.exists() else []
    seen = set()
    out = []
    for line in lines:
        got = parse_assign(line)
        if got and got[0] in ONLINE_KEYS and got[0] in values:
            out.append(_with_value(line, values[got[0]]))
            seen.add(got[0])
        else:
            out.append(line)

    missing = [k for k in ONLINE_KEYS if k not in seen and k in values]
    if missing:
        made = [f"{k:<18} = {values[k]}" for k in missing]
        header = next((i for i, l in enumerate(out) if l.strip().lower() == "[online]"), None)
        if header is None:
            if out and out[-1].strip():
                out.append("")
            out.append("[online]")
            out.extend(made)
        else:
            out[header + 1 : header + 1] = made

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(out) + "\n", encoding="utf-8")


def launch(disc: str, isolated: bool, rebuild: bool):
    if MODE == "portable":
        cmd = [str(GAME_EXE)]
        if disc:
            cmd.append(disc)  # else the game takes the image in PUT_DISC_HERE
        return subprocess.Popen(cmd, cwd=str(GAME_EXE.parent))
    cmd = [sys.executable, str(GHC), "play"]
    if not rebuild:
        cmd.append("--no-build")
    if isolated:
        cmd.append("--isolated")
    if disc:
        cmd.append(disc)
    return subprocess.Popen(cmd, cwd=str(ROOT))


class App:
    def __init__(self, root: tk.Tk):
        self.root = root
        root.title("GH Classic - Online" + (" (portatil)" if MODE == "portable" else ""))
        root.resizable(False, False)
        pad = {"padx": 8, "pady": 4}
        row = 0

        # Disc
        if MODE == "portable":
            self.disc = tk.StringVar(value=disc_in_put_folder())
            disc_label = "Disco (vazio = usa o PUT_DISC_HERE)"
        else:
            default = r"D:\GamesF\GHClassic\PUT_DISC_HERE\Guitar Hero II.iso"
            self.disc = tk.StringVar(value=default if Path(default).exists() else "")
            disc_label = "Disco (ISO/CHD/BIN)"
        frm_disc = ttk.LabelFrame(root, text=disc_label)
        frm_disc.grid(row=row, column=0, sticky="ew", **pad)
        ttk.Entry(frm_disc, textvariable=self.disc, width=52).grid(row=0, column=0, **pad)
        ttk.Button(frm_disc, text="Procurar...", command=self.pick_disc).grid(row=0, column=1, **pad)
        row += 1

        # Which instance's settings.ini to write (source only)
        self.isolated = tk.BooleanVar(value=False)
        if MODE == "source":
            frm_inst = ttk.LabelFrame(root, text="Instancia")
            frm_inst.grid(row=row, column=0, sticky="ew", **pad)
            ttk.Radiobutton(frm_inst, text="Normal", variable=self.isolated, value=False,
                            command=self.reload).grid(row=0, column=0, **pad)
            ttk.Radiobutton(frm_inst, text="Isolada (build/data)", variable=self.isolated, value=True,
                            command=self.reload).grid(row=0, column=1, **pad)
            row += 1

        # Online fields
        frm = ttk.LabelFrame(root, text="Conexao [online]")
        frm.grid(row=row, column=0, sticky="ew", **pad)
        row += 1
        self.online = tk.BooleanVar(value=False)
        self.peer_ip = tk.StringVar()
        self.port = tk.StringVar()
        self.peer_port = tk.StringVar()
        self.delay = tk.StringVar()
        self.local_input = tk.StringVar(value="both")
        self.player_name = tk.StringVar()
        ttk.Checkbutton(frm, text="Online ligado", variable=self.online).grid(row=0, column=1, sticky="w", **pad)
        ttk.Label(frm, text="No jogo, o MULTIPLAYER pergunta se voce quer ser o host\n"
                            "ou entrar como cliente, e mostra a lista dos hosts abertos.").grid(
            row=7, column=0, columnspan=2, sticky="w", **pad)
        ttk.Label(frm, text="IP do outro PC\n(vazio = procura na rede)", justify="right").grid(
            row=1, column=0, sticky="e", **pad)
        ttk.Entry(frm, textvariable=self.peer_ip, width=22).grid(row=1, column=1, sticky="w", **pad)
        ttk.Label(frm, text="Porta (escuta aqui)").grid(row=2, column=0, sticky="e", **pad)
        ttk.Entry(frm, textvariable=self.port, width=10).grid(row=2, column=1, sticky="w", **pad)
        ttk.Label(frm, text="Porta do outro (0 = igual)").grid(row=3, column=0, sticky="e", **pad)
        ttk.Entry(frm, textvariable=self.peer_port, width=10).grid(row=3, column=1, sticky="w", **pad)
        ttk.Label(frm, text="Atraso inicial (ms)").grid(row=4, column=0, sticky="e", **pad)
        ttk.Entry(frm, textvariable=self.delay, width=10).grid(row=4, column=1, sticky="w", **pad)
        ttk.Label(frm, text="Entrada local (teste 1 PC)").grid(row=5, column=0, sticky="e", **pad)
        ttk.OptionMenu(frm, self.local_input, "both", "both", "keyboard", "pad").grid(row=5, column=1, sticky="w", **pad)
        ttk.Label(frm, text="Nick salvo (vazio: pergunta no jogo)").grid(row=6, column=0, sticky="e", **pad)
        ttk.Entry(frm, textvariable=self.player_name, width=22).grid(row=6, column=1, sticky="w", **pad)

        self.rebuild = tk.BooleanVar(value=False)
        if MODE == "source":
            ttk.Checkbutton(root, text="Recompilar antes de abrir", variable=self.rebuild).grid(
                row=row, column=0, sticky="w", **pad)
            row += 1

        # Buttons
        frm_btn = ttk.Frame(root)
        frm_btn.grid(row=row, column=0, sticky="ew", **pad)
        row += 1
        ttk.Button(frm_btn, text="Salvar e jogar", command=self.save_and_play).grid(row=0, column=0, **pad)
        ttk.Button(frm_btn, text="So salvar", command=self.save_only).grid(row=0, column=1, **pad)
        if MODE == "source":
            ttk.Button(frm_btn, text="Teste loopback (2 janelas)", command=self.loopback).grid(row=0, column=2, **pad)

        self.status = tk.StringVar(value="")
        ttk.Label(root, textvariable=self.status, foreground="#2a6").grid(row=row, column=0, sticky="w", **pad)

        if not GAME_EXE.exists():
            self.status.set("GHClassic.exe nao encontrado em " + str(GAME_EXE.parent))
        self.reload()

    # --- helpers ---
    def pick_disc(self):
        path = filedialog.askopenfilename(
            title="Escolha o disco", filetypes=[("Imagens de disco", "*.iso *.chd *.bin"), ("Todos", "*.*")])
        if path:
            self.disc.set(path)

    def values(self) -> dict:
        return {
            "online_mode": "on" if self.online.get() else "off",
            "online_peer_ip": self.peer_ip.get().strip(),
            "online_port": self.port.get().strip() or "7777",
            "online_peer_port": self.peer_port.get().strip() or "0",
            "online_delay_ms": self.delay.get().strip() or "150",
            "online_local_input": self.local_input.get() or "both",
            "player_name": self.player_name.get().strip(),
        }

    def reload(self):
        values = read_online(settings_path(self.isolated.get()))
        # host and client are what on was in the first versions.
        self.online.set(values["online_mode"] in ("on", "host", "client"))
        self.peer_ip.set(values["online_peer_ip"])
        self.port.set(values["online_port"])
        self.peer_port.set(values["online_peer_port"])
        self.delay.set(values["online_delay_ms"])
        self.local_input.set(values["online_local_input"])
        self.player_name.set(values["player_name"])

    def valid(self, values: dict) -> bool:
        for key in ("online_port", "online_peer_port", "online_delay_ms"):
            if not values[key].isdigit():
                messagebox.showerror("Online", f"{key} tem de ser um numero.")
                return False
        return True

    def save_only(self):
        values = self.values()
        if not self.valid(values):
            return
        path = settings_path(self.isolated.get())
        write_online(path, values)
        self.status.set(f"Salvo em {path}")

    def save_and_play(self):
        values = self.values()
        if not self.valid(values):
            return
        if not GAME_EXE.exists():
            messagebox.showerror("Online", "GHClassic.exe nao encontrado.")
            return
        write_online(settings_path(self.isolated.get()), values)
        launch(self.disc.get().strip(), self.isolated.get(), self.rebuild.get())
        self.status.set("Jogo aberto.")

    def loopback(self):
        if not GAME_EXE.exists():
            messagebox.showerror("Online", "Build nao encontrado. Rode o build primeiro.")
            return
        disc = self.disc.get().strip()
        if not disc:
            messagebox.showerror("Online", "Escolha o disco primeiro.")
            return
        delay = self.delay.get().strip() or "150"
        # A = isolada (7777 -> 7778); B = normal (7778 -> 7777).
        write_online(settings_path(True), {
            "online_mode": "on", "online_peer_ip": "127.0.0.1",
            "online_port": "7777", "online_peer_port": "7778", "online_delay_ms": delay})
        write_online(settings_path(False), {
            "online_mode": "on", "online_peer_ip": "127.0.0.1",
            "online_port": "7778", "online_peer_port": "7777", "online_delay_ms": delay})
        launch(disc, isolated=True, rebuild=False)
        launch(disc, isolated=False, rebuild=False)
        self.status.set("Duas janelas abertas (A isolada :7777, B normal :7778).")


def main():
    root = tk.Tk()
    App(root)
    root.mainloop()


if __name__ == "__main__":
    main()
