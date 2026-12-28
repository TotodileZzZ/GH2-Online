"""Records the PS5's system log (port 3232, read-only) while the game is opened: klog.py [hours] [minutes]

Kept in logs/. Ends by itself a little after the game falls or closes, or once
it has been open for that many minutes (two), then fetches the game's own log."""
import os, socket, subprocess, sys, time
from pathlib import Path

HOST, TITLE = (os.environ.get("PS5_IP") or sys.exit("set PS5_IP to the console's address"), 3232), "PPSA98604"
HERE = Path(__file__).resolve().parent
out = HERE.parent / "logs" / time.strftime("klog_%m%d_%H%M%S.log")
out.parent.mkdir(exist_ok=True)
until = time.time() + 3600 * float(sys.argv[1] if len(sys.argv) > 1 else 6)

stays = 60 * float(sys.argv[2] if len(sys.argv) > 2 else 2.2)
opened = fell = 0.0
ENDS = ("fatal signal", "game error", "[GAME] stopped", "[GAME] exited", "[GAME] closed", "CE-1082")
with out.open("ab") as log:
    while time.time() < until:
        try:
            with socket.create_connection(HOST, 10) as s:
                s.settimeout(1)
                print("ouvindo", HOST[0], flush=True)
                rest = b""
                while time.time() < until:
                    now = time.time()
                    if (fell and now > fell + 12) or (opened and now > opened + stays):
                        break
                    try:
                        data = s.recv(65536)
                        if not data:
                            break
                    except socket.timeout:
                        continue
                    *lines, rest = (rest + data).split(b"\n")
                    for line in lines:
                        log.write(time.strftime("%H:%M:%S ").encode() + line + b"\n")
                        text = line.decode("utf-8", "replace")
                        if TITLE in text and not opened:
                            opened = now
                            print("o jogo abriu", time.strftime("%H:%M:%S"), flush=True)
                        if opened and not fell and (any(end in text for end in ENDS) or ("ProcessTerm()" in text and TITLE in text)):
                            fell = now
                            print("fim:", ascii(text[:200]), flush=True)
                    log.flush()
        except OSError:
            pass
        now = time.time()
        if (fell and now > fell + 12) or (opened and now > opened + stays):
            break
        time.sleep(3)  # asleep, or off: wait for it
print("gravado em", out, flush=True)
if opened:
    subprocess.run([sys.executable, str(HERE / "ler_log.py")])
