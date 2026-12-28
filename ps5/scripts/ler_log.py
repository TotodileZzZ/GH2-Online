"""Fetches the game's log from the PS5 (read-only there): ler_log.py. Kept in logs/ with the time; prints its end."""
import ftplib, os, sys, time
from pathlib import Path
HOST, DEST = os.environ.get("PS5_IP") or sys.exit("set PS5_IP to the console's address"), os.environ.get("PS5_PASTA", "/data/homebrew/PPSA98604")
f = ftplib.FTP(); f.connect(HOST, 2121, 30); f.login()
l = []; f.retrlines("LIST " + DEST, l.append); print("\n".join(l)); f.voidcmd("TYPE I")
names = [x.split(None, 8)[8] for x in l if x.startswith("-") and (".log" in x or "enderecos.txt" in x)]
if not names: raise SystemExit("sem log: o jogo ainda nao chegou a abrir (ou caiu antes de criar o log)")
out = Path(__file__).resolve().parent.parent / "logs"; out.mkdir(exist_ok=True)
for n in names:
    to = out / (time.strftime("%m%d_%H%M%S_") + n)
    with to.open("wb") as h: f.retrbinary(f"RETR {DEST}/{n}", h.write)
    print("==", to); print("\n".join(to.read_text(encoding="utf-8", errors="replace").splitlines()[-80 if ".log" in n else 0:]) if ".log" in n else "")
