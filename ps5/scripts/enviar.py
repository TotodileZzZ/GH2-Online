"""Sends the app to the PS5 over FTP: enviar.py [--sem-iso] [--so-o-que-mudou] [--online] [--ranking <url>]. Replaces only this app's own files.
Each file goes up as .novo, is checked by its size, and only then takes its name. The settings.ini, save and songs
there stay as they are; --online changes that one line of its settings.ini, online_mode, to on, and --ranking sets its board_url, the leaderboards' server. The game that was
there, its save and its settings are kept here first, in logs/antes_<time>.
PS5_IP is the console's address and PS5_PASTA the app's folder there."""
import ftplib, io, os, re, sys, time
from pathlib import Path
HOST, DEST = os.environ.get("PS5_IP") or sys.exit("set PS5_IP to the console's address"), os.environ.get("PS5_PASTA", "/data/homebrew/PPSA98604")
APP = Path(__file__).resolve().parent.parent / "PPSA98604"
f = ftplib.FTP(); f.connect(HOST, 2121, 60); f.login(); f.voidcmd("TYPE I")
def mkdir(p):
    try: f.mkd(p)
    except ftplib.error_perm: pass
def listing(folder):
    l = []; f.retrlines("LIST " + folder, l.append)
    return {x.split(None, 8)[8]: int(x.split()[4]) for x in l if x.startswith("-")}
def get(name):
    b = io.BytesIO(); f.retrbinary(f"RETR {DEST}/{name}", b.write); return b.getvalue()
def put(name, h, size):
    to = DEST + "/" + name; folder = to.rsplit("/", 1)[0]
    f.storbinary("STOR " + to + ".novo", h, 1 << 20)
    assert listing(folder).get(to.rsplit("/", 1)[1] + ".novo") == size, name
    try: f.rename(to + ".novo", to)
    except ftplib.error_perm: f.delete(to); f.rename(to + ".novo", to)
mkdir(DEST)
before = APP.parent / "logs" / time.strftime("antes_%m%d_%H%M%S")
for n in ("save.bin", "settings.ini", "state.ini", "input.ini", "GHClassic.log", "eboot.bin"):
    if n in listing(DEST): before.mkdir(parents=True, exist_ok=True); (before / n).write_bytes(get(n))
print("guardado aqui:", before)
files = sorted((p for p in APP.rglob("*") if p.is_file()), key=lambda p: p.stat().st_size)
for d in sorted(p for p in APP.rglob("*") if p.is_dir()): mkdir(DEST + "/" + d.relative_to(APP).as_posix())
for p in files:
    if p.suffix == ".iso" and "--sem-iso" in sys.argv: continue
    rel = p.relative_to(APP).as_posix(); to = DEST + "/" + rel; folder = to.rsplit("/", 1)[0]; size = p.stat().st_size
    there = listing(folder).get(p.name)
    if p.suffix == ".iso" and there == size: print("ja esta la:", rel); continue
    if p.name == "settings.ini" and there is not None: print("mantido:", rel); continue
    if "--so-o-que-mudou" in sys.argv and there == size and size < 8 << 20 and get(rel) == p.read_bytes(): print("igual:", rel); continue
    start = time.time()
    with p.open("rb") as h: put(rel, h, size)
    print("enviado", rel, size, f"{time.time() - start:.0f} s", flush=True)
if "--online" in sys.argv:
    old = get("settings.ini"); new = re.sub(rb"(?m)^(online_mode\s*=\s*)off\b ?", rb"\1on ", old)
    if new != old: put("settings.ini", io.BytesIO(new), len(new))
    print("online_mode:", re.search(rb"(?m)^online_mode[^#\r\n]*", get("settings.ini")).group().decode())
if "--ranking" in sys.argv:
    url = sys.argv[sys.argv.index("--ranking") + 1].encode(); old = get("settings.ini")
    new, found = re.subn(rb"(?m)^(board_url\s*=)[^#\r\n]*", rb"\1 " + url + b" ", old)
    if not found:
        new, found = re.subn(rb"(?m)^\[online\][^\n]*\n", lambda m: m.group() + b"board_url = " + url + b"\n", old, count=1)
    if not found: new = old.rstrip() + b"\n\n[online]\nboard_url = " + url + b"\n"
    if new != old: put("settings.ini", io.BytesIO(new), len(new))
    print("board_url:", re.search(rb"(?m)^board_url[^#\r\n]*", get("settings.ini")).group().decode())
print("PRONTO em", DEST)
