"""Os dois pacotes do release, sem a ISO:
    python pacotes/montar.py <pasta PPSA98604 do empacotar.sh> <licencas do PS5.txt> [--so pc|ps5]
Antes: ghc.py release, launcher/montar.ps1 e ps5/scripts/empacotar.sh. Sai em build/pacotes."""
import hashlib
import pathlib
import re
import sys
import zipfile

RAIZ = pathlib.Path(__file__).resolve().parent.parent
SAIDA = RAIZ / "build/pacotes"
so = sys.argv[sys.argv.index("--so") + 1] if "--so" in sys.argv else ""
ps5, licencas = (pathlib.Path(p) for p in sys.argv[1:3])
jogo = RAIZ / "build/release/GHClassic"
PC_LICENCAS = (jogo / "LICENSES.txt").read_text("utf-8")


def guia(nome):
    return ("\ufeff" + (RAIZ / "pacotes" / nome).read_text("utf-8").replace("\n", "\r\n")).encode()


def pacote(nome, pasta, arquivos):
    SAIDA.mkdir(parents=True, exist_ok=True)
    destino = SAIDA / nome
    with zipfile.ZipFile(destino, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for caminho, dados in arquivos.items():
            dados = dados.read_bytes() if isinstance(dados, pathlib.Path) else dados
            assert not re.search(r"\.(iso|chd|bin\.bak|elf)$", caminho) and b"TotodileZ\\" not in dados, caminho
            assert not re.search(rb"[A-Z]:[\\/]Users[\\/]\w", dados), f"{caminho}: caminho de uma pessoa"
            z.writestr(f"{pasta}/{caminho}", dados)
            print(f"  {len(dados):>11} {pasta}/{caminho}")
    print(destino.name, destino.stat().st_size, hashlib.sha256(destino.read_bytes()).hexdigest())


if so != "ps5":
    ajustes = (RAIZ / "config/settings.template.ini").read_text("utf-8")
    ajustes, n = re.subn(r"(?m)^(online_mode +=) off", r"\1 on ", ajustes)
    assert n == 1
    pacote("GH2-Online-PC.zip", "GH2 Online", {
        "GH2 Launcher.exe": RAIZ / "build/launcher/GH2 Launcher.exe", "GHClassic.exe": jogo / "GHClassic.exe",
        "LEIA-ME.txt": guia("LEIA-ME-PC.txt"), "LICENSES.txt": jogo / "LICENSES.txt", "icon.png": jogo / "icon.png",
        "settings.ini": ajustes.encode(), "PUT_DISC_HERE/COLOQUE A SUA ISO AQUI.txt": b""})
if so != "pc":
    arquivos = {p.relative_to(ps5).as_posix(): p for p in sorted(ps5.rglob("*")) if p.is_file()}
    for preciso in ("eboot.bin", "sce_module/libc.prx", "sce_sys/param.json", "sce_sys/icon0.png", "sce_sys/pic0.dds", "settings.ini"):
        assert preciso in arquivos, preciso
    assert re.search(r"(?m)^board_url *= *#", arquivos["settings.ini"].read_text("utf-8")), "sem o servidor de ninguem"
    arquivos["PUT_DISC_HERE/COLOQUE A SUA ISO AQUI.txt"] = b""
    arquivos["tmp/vazio.txt"] = b""
    arquivos["LICENSES.txt"] = (PC_LICENCAS + "\n" + licencas.read_text("utf-8")).encode()
    arquivos["LEIA-ME.txt"] = guia("LEIA-ME-PS5.txt")
    pacote("GH2-Online-PS5.zip", "PPSA98604", arquivos)
