"""The game's name and pictures on the console's home screen, from the sce_sys sent with enviar.py: nome_e_arte.py [--so-ver]
The console keeps its own copy of them from when the game was put there, so its entry is taken off and put back by
ShadowMount (its web API). The game's folder, with the save, the settings and the songs, is not touched by that; all of it
but the disc is copied here first, to logs/antes_do_nome_<time>, and what is there is compared before and after.
Not with the game open. --so-ver only reads."""
import ftplib, io, json, os, sys, time, urllib.request
from pathlib import Path
HOST, DEST = os.environ.get("PS5_IP") or sys.exit("set PS5_IP to the console's address"), os.environ.get("PS5_PASTA", "/data/homebrew/PPSA98604")
TITLE = "PPSA98604"
HERE = Path(__file__).resolve().parent.parent
WANT = json.loads((HERE / "PPSA98604/sce_sys/param.json").read_text(encoding="utf-8"))["localizedParameters"]["en-US"]["titleName"]
def again():
    """The FTP connection, anew: it may have been left waiting for long."""
    global f
    f = ftplib.FTP(); f.connect(HOST, 2121, 60); f.login(); f.voidcmd("TYPE I")
again()

def api(what, **body):
    r = urllib.request.Request(f"http://{HOST}:10101/api/v1/{what}", json.dumps(body).encode(), {"Content-Type": "application/json"}, method="POST")
    try:
        with urllib.request.urlopen(r, timeout=30) as a: return json.loads(a.read())
    except urllib.error.HTTPError as e:
        return dict(status=e.code, error=e.read().decode(errors="replace")[:300])

def tree(folder):
    """{path under it: size} of every file in it, {} with none there."""
    lines, out = [], {}
    try: f.retrlines("LIST " + folder, lines.append)
    except ftplib.error_perm: return {}
    for l in lines:
        name = l.split(None, 8)[8]
        if name in (".", ".."): continue
        if l.startswith("d"): out.update({name + "/" + k: v for k, v in tree(folder + "/" + name).items()})
        elif l.startswith("-"): out[name] = int(l.split()[4])
    return out

def get(path):
    b = io.BytesIO(); f.retrbinary("RETR " + path, b.write); return b.getvalue()

def told(i): return {k: i.get(k) for k in ("title_name", "installed", "mounted", "path", "status", "error") if k in i}

i = api("games/info", title_id=TITLE)
print("no console agora:", told(i))
there = tree(DEST)
print(len(there), "arquivos na pasta do jogo,", sum(there.values()), "bytes")
name = json.loads(get(DEST + "/sce_sys/param.json"))["localizedParameters"]["en-US"]["titleName"]
print("nome na pasta do jogo:", name)
for place in ("/user/app/" + TITLE, "/user/appmeta/" + TITLE):
    print(place, tree(place))
if "--so-ver" in sys.argv: sys.exit()
assert i.get("path") == DEST and i.get("source_available") and i.get("can_uninstall"), i
assert name == WANT, "enviar.py first"

keep = HERE / "logs" / time.strftime("antes_do_nome_%m%d_%H%M%S")
for base, files in ((DEST, there), ("/user/app/" + TITLE, tree("/user/app/" + TITLE)), ("/user/appmeta/" + TITLE, tree("/user/appmeta/" + TITLE))):
    for k, size in files.items():
        if k.endswith((".iso", "eboot.bin")): continue
        to = keep / ("jogo" if base == DEST else base.split("/")[2]) / k
        to.parent.mkdir(parents=True, exist_ok=True); to.write_bytes(get(base + "/" + k))
        assert to.stat().st_size == size or k == "GHClassic.log", k
print("guardado aqui:", keep)

print("tirando:", api("games/uninstall", title_id=TITLE), flush=True)
end = time.time() + 90
while time.time() < end:
    time.sleep(3); i = api("games/info", title_id=TITLE)
    if not i.get("installed"): break
print("   ", told(i))
again(); now = tree(DEST)
gone = {k for k in there if now.get(k) != there[k]}
print("a pasta do jogo:", "igual" if not gone else f"MUDOU: {sorted(gone)}", flush=True)
assert not gone, "parado aqui"
assert not i.get("installed"), "ainda registrado; nada mais foi feito"

print("pondo de volta:", api("scan", reset_attempts=True), flush=True)
end = time.time() + 240
while time.time() < end:
    time.sleep(4); i = api("games/info", title_id=TITLE)
    if i.get("installed") and i.get("title_name"): break
print("   ", told(i))
time.sleep(5); again()
for place in ("/user/app/" + TITLE, "/user/appmeta/" + TITLE):
    print(place, tree(place))
# The console shows the pictures from its own copies: any of them it did not take, put there (as the FIFA's were, 25/12).
local = {n: (HERE / "PPSA98604/sce_sys" / n).read_bytes() for n in ("pic0.dds", "pic1.dds", "icon0.png")}
for place in (f"/user/appmeta/{TITLE}", f"/user/app/{TITLE}/sce_sys"):
    has = tree(place)
    if "param.json" not in has: continue
    for k, data in local.items():
        if has.get(k) == len(data) and get(f"{place}/{k}") == data: print("   ", place, k, "o novo"); continue
        f.storbinary(f"STOR {place}/{k}", io.BytesIO(data), 1 << 20)
        print("   ", place, k, "posto por mim" if get(f"{place}/{k}") == data else "NAO FICOU IGUAL")
now = tree(DEST)
print("a pasta do jogo:", "igual" if all(now.get(k) == v for k, v in there.items()) else "MUDOU")
print("PRONTO" if i.get("installed") and i.get("title_name") == WANT else "NAO FICOU PRONTO", i.get("title_name"))
