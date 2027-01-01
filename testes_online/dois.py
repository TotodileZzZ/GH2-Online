"""Dois jogos online nesta maquina, cada um com um robo no seu jogador:
    python testes_online/dois.py <pasta de saida> --iso <iso> [--modo multi_vs] [--musica shoutatthedevil]
        [--segundos 0] [--treme 25] [--controle guitar|pad] [--motor gh2|gh1]
Um e o host e o outro o cliente, pela rede de verdade (127.0.0.1). Sai com 1 se
algum numero de um jogador saiu diferente no outro lado (score_check.cpp)."""
import argparse
import os
import pathlib
import re
import subprocess
import sys
import time

RAIZ = pathlib.Path(__file__).resolve().parent.parent
a = argparse.ArgumentParser()
a.add_argument("saida")
a.add_argument("--iso", required=True)
a.add_argument("--modo", default="multi_vs")
a.add_argument("--musica", default="shoutatthedevil")
a.add_argument("--segundos", type=int, default=0, help="quanto tocar; 0 e a musica inteira")
a.add_argument("--treme", type=float, default=25.0, help="ms de erro de cada batida do robo")
a.add_argument("--controle", default="guitar")
a.add_argument("--menus", action="store_true", help="escolher tudo pelos menus, com os controles")
a.add_argument("--porta", type=int, default=7801)
a.add_argument("--dif", nargs=2, default=["expert", "expert"])
a.add_argument("--set", action="append", default=[], dest="ajustes")
a.add_argument("--so", choices=["host", "cliente"], help="so um dos lados; o outro roda noutra maquina, ou no WSL")
a.add_argument("--ip", default="127.0.0.1", help="onde o outro lado esta")
a.add_argument("--exe", help="outro GHClassic que nao o de build/game")
o = a.parse_args()
saida = pathlib.Path(o.saida).resolve()
exe = pathlib.Path(o.exe).resolve() if o.exe else RAIZ / "build/game" / ("GHClassic.exe" if os.name == "nt" else "GHClassic")


def roteiro(lado):
    eu = 0 if lado == "host" else 1
    fim = f"(wait {o.segundos})" if o.segundos else "(wait_until {!= {{ui current_screen} name} game_screen} 900)"
    entra = "{ghc_online_host}" if eu == 0 else (
        "{ghc_online_rooms look 1}\n(wait_until {ghc_online_rooms changed} 60)\n(wait 1)\n"
        "(expect {ghc_online_join {ghc_online_rooms number 0}} 1)")
    return f"""#include {(RAIZ / 'scenarios/common/first_boot.dta').as_posix()}
(device {o.controle})
(press start {o.controle})
(wait 2)
(shot 0_menu)
{entra}
{{ui goto_screen multi_screen}}
(wait_screen multi_screen)
(wait_until {{! {{ghc_online_alone}}}} 90)
(wait 3)
(shot 1_sala)
{{gamecfg set mode {o.modo}}}
{{game set_num_players 2}}
{{game set_song {o.musica}}}
{{{{game get_player_config 0}} set_difficulty {o.dif[0]}}}
{{{{game get_player_config 1}} set_difficulty {o.dif[1]}}}
{{ui goto_screen loading_screen}}
(wait_screen game_screen 200)
(wait_until {{> {{taskmgr seconds}} 1}} 90)
{{ghc_bot_live {o.controle} {eu}}}
{{ghc_bot_live jitter {o.treme + 6 * eu}}}
(wait 40)
(shot 2_musica)
{fim}
{{ghc_bot_live report}}
(wait 4)
(shot 3_fim)
(print pontos {{player0 score}} {{player1 score}} tela {{{{ui current_screen}} name}})
(wait 2)
(quit)
"""


def pelos_menus(lado):
    """O que muda de um roteiro para o outro: em vez de ir direto a musica, cada
    lado aperta verde no que e seu, tela por tela, ate ela comecar."""
    texto = roteiro(lado)
    corta, continua = "(shot 1_sala)\n", "(wait_screen game_screen 200)\n"
    c = o.controle
    passos = []
    if lado == "host":
        passos.append(f"(press green {c})\n(wait 2)\n(shot 1b_lugar)\n(press green {c})\n(wait 3)\n(shot 1c_musicas)\n(press down {c})\n(wait 1)\n(press green {c})")
    else:
        passos.append("(wait 7)")
    for n in range(6):
        passos.append(f"(wait 3)\n(print passo{n} {{{{ui current_screen}} name}})\n(shot 1d_passo{n})\n"
                      f"{{if {{!= {{{{ui current_screen}} name}} game_screen}} {{print aperta}}}}\n(press green {c})")
    a_, _, b_ = texto.partition(corta)
    return a_ + corta + "\n".join(passos) + "\n" + b_.partition(continua)[1] + b_.partition(continua)[2]


jogos = []
for lado, porta, outra in (("host", o.porta, o.porta + 1), ("cliente", o.porta + 1, o.porta)):
    if o.so and lado != o.so:
        continue
    p = saida / lado
    (p / "fotos").mkdir(parents=True, exist_ok=True)
    for velho in ("save.bin", "state.ini", "input.ini"):
        (p / velho).unlink(missing_ok=True)
    (p / "roteiro.dta").write_text((pelos_menus if o.menus else roteiro)(lado), encoding="utf-8")
    (p / "settings.ini").write_text("\n".join(["online_mode = on", f"online_port = {porta}", f"online_peer_port = {outra}",
                                               f"online_peer_ip = {o.ip}", f"player_name = {lado.upper()}", "check_updates = false",
                                               "discord_status = false", *[s.replace("=", " = ", 1) for s in o.ajustes]]) + "\n")
    registro = open(p / "run.log", "wb")
    jogos.append((lado, p, subprocess.Popen(
        [str(exe), o.iso, "--scenario", str(p / "roteiro.dta"), "--fast-boot", "--seed", "1" if lado == "host" else "2", "--hidden", "--mute",
         "--save", str(p / "save.bin"), "--settings", str(p / "settings.ini"), "--shots", str(p / "fotos")],
        cwd=p, stdout=registro, stderr=subprocess.STDOUT, env={"GHC_BOARD_URL": "http://127.0.0.1:9", **os.environ})))
fim = time.time() + 900
for _, _, j in jogos:
    try:
        j.wait(max(1, fim - time.time()))
    except subprocess.TimeoutExpired:
        print("parado por tempo")
for _, _, j in jogos:
    if j.poll() is None:
        j.kill()
ruim = 0
for lado, p, j in jogos:
    texto = (p / "run.log").read_text("utf-8", "replace")
    print(f"== {lado}, saiu com {j.returncode}")
    for linha in texto.splitlines():
        if re.search(r"online\]|\[hits\]|pontos|passo|FAIL|crash|exception", linha) and "ps2xIOP" not in linha:
            print("  ", linha[:210])
    ruim += "[online] score check" not in texto or bool(re.search(r"score check: at |FAIL", texto))
sys.exit(1 if ruim else 0)
