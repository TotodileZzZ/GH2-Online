"""Testa o ranking.py por completo, num servidor de verdade so nesta maquina:
    python3 teste_ranking.py"""
import hashlib
import json
import os
import tempfile
import threading
import time
import urllib.error
import urllib.request
import zlib

import ranking

pasta = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
servidor = ranking.servir(0, os.path.join(pasta.name, "r.db"), "127.0.0.1")
threading.Thread(target=servidor.serve_forever, daemon=True).start()
URL = f"http://127.0.0.1:{servidor.server_address[1]}"
erros = 0


def confere(certo, o_que):
    global erros
    print("ok  " if certo else "ERRO", o_que)
    erros += not certo


def pedir(rota, corpo=None, sessao="", campos=None):
    cabecas = {"Authorization": "Bearer " + sessao} if sessao else {}
    if campos is not None:
        corpo = b"".join(b"--lim\r\nContent-Disposition: form-data; name=\"" + n.encode() + b"\"\r\n\r\n" + v + b"\r\n"
                         for n, v in campos.items()) + b"--lim--\r\n"
        cabecas["Content-Type"] = "multipart/form-data; boundary=lim"
    elif corpo is not None:
        corpo = json.dumps(corpo).encode()
        cabecas["Content-Type"] = "application/json"
    try:
        with urllib.request.urlopen(urllib.request.Request(URL + rota, corpo, cabecas), timeout=10) as r:
            return r.status, json.load(r)
    except urllib.error.HTTPError as e:
        return e.code, json.load(e)


def corrida(chave, **numeros):
    linhas = {"ghcrun": 1, "key": chave, "score": 1000, "stars": 4, "streak": 50, "hit": 90, "passed": 10, "failed": 0,
              "accuracy": 9000, **numeros}
    texto = "".join(f"# {k} {v}\n" for k, v in linhas.items() if v is not None).encode()
    n, tamanho = len(texto), b""
    while n > 127:
        tamanho += bytes([n & 127 | 128])
        n >>= 7
    z = zlib.compressobj(9, zlib.DEFLATED, -15)
    # Depois do fim, bytes que imitam as marcas do formulario: passam intactos.
    return z.compress(b"GHR2" + tamanho + bytes([n]) + texto + os.urandom(64)) + z.flush() + b"\r\n--\x00\xff\r\r\n\n\r\n"


def tocar(sessao, chave, quadro=None, ms=500, troca=None, **numeros):
    dados = corrida(chave, **numeros)
    b = pedir("/v1/clock", {"key": chave, "at": 1000}, sessao)[1]["ticket"]
    b = pedir("/v1/clock", {"ticket": b, "at": 1000 + ms}, sessao)[1]["ticket"]
    b = pedir("/v1/clock", {"ticket": b, "run": hashlib.md5(dados).hexdigest()}, sessao)[1]["ticket"]
    return pedir("/v1/submit", sessao=sessao, campos={"run": troca or dados, "name": b"", "board": (quadro or chave).encode(),
                                                      "clock": b.encode()})[1]


def entrar(letra, nome):
    return pedir("/v1/auth/device", campos={"device": letra.encode() * 24, "name": nome.encode()})


K = "gh2.yyz.gh2.guitar.expert.guitar"
s, a = entrar("a", "TOTODILEZ")
confere(s == 200 and a["name"] == "TOTODILEZ" and a["token"], "conta nova so com o nick")
de_novo = entrar("a", "OUTRO")[1]
confere(de_novo["pid"] == a["pid"] and de_novo["name"] == "TOTODILEZ", "o mesmo perfil volta para a mesma conta")
b = entrar("b", "AMIGO")[1]
confere(b["pid"] != a["pid"], "outro perfil, outra conta")
confere(entrar("!", "X")[0] == 400, "segredo estranho recusado")
confere(pedir("/v1/mine", sessao="nada")[0] == 401 and "error" in pedir("/v1/mine", sessao="nada")[1], "sessao errada: 401")

r = tocar(a["token"], K)
confere(r["verdict"] == "accepted" and r["place"] == 1 and r["row"] == [a["pid"], 1000, 4, False], "corrida aceita, 1o lugar")
r = tocar(b["token"], K, score=2000, streak=100, hit=100, passed=0, accuracy=9900)
confere(r["place"] == 1 and r["row"][3] is True, "o amigo passa na frente, com FC")
r = tocar(a["token"], K, score=500, accuracy=9500)
confere(r["place"] == 2 and r["row"][1] == 1000 and r["accuracy"] == 9500, "pior pontuacao nao apaga a melhor; a precisao sobe")
tocar(a["token"], "gh2.yyz.gh2.guitar.hard.gamepad", score=3000)
q = pedir("/v1/board?key=" + K)[1]
confere([l[1] for l in q["rows"]] == ["AMIGO", "TOTODILEZ"] and q["rows"][0][6:] == ["expert", "guitar"], "quadro em ordem")
t = pedir("/v1/board?key=gh2.yyz.gh2.guitar.all.all")[1]
confere([l[3] for l in t["rows"]] == [3000, 2000] and t["others"] == ["gh2.guitar"], "todos juntos, cada um uma vez, pelo melhor")
confere(pedir("/v1/board?key=x'or'1")[0] == 400, "quadro inventado recusado")

confere(tocar(a["token"], K, ms=200000, score=9999)["code"] == "tempo", "musica rapida demais recusada")
confere(tocar(a["token"], K, streak=95)["code"] == "numeros", "numeros impossiveis recusados")
confere(tocar(a["token"], K, score=None, faceoff_score=5)["code"] == "modo", "Pro Face-Off fica de fora")
confere(tocar(a["token"], K, troca=corrida(K, score=8888))["verdict"] == "untimed", "corrida trocada depois recusada")
confere(tocar(a["token"], K, quadro="gh2.jessica.gh2.guitar.expert.guitar")["code"] == "quadro", "quadro de outra musica recusado")
C = "custom.0123abc"
r = tocar(a["token"], C + ".gh2.guitar.expert.guitar", quadro=C + "-99ff.gh2.guitar.expert.guitar")
confere(r["verdict"] == "accepted", "musica customizada aceita")
r = tocar(a["token"], K, quadro=K + ".failed", failed=1)
confere(r["verdict"] == "accepted" and len(pedir("/v1/board?key=" + K + ".failed")[1]["rows"]) == 1, "as que falharam tem quadro proprio")
confere(tocar(a["token"], K + ".s200", ms=1000)["verdict"] == "accepted", "velocidade no quadro proprio")

m = pedir("/v1/mine?name=NOVO", sessao=a["token"])[1]
confere(m["you"]["name"] == "NOVO" and m["boards"][K][:1] == [1000] and len(m["boards"][K]) == 7, "recordes voltam e o nick muda")
lote = {"batch": "l1", "plays": {K: 3}}
pedir("/v1/plays", lote, a["token"]), pedir("/v1/plays", lote, a["token"])
confere(servidor.RequestHandlerClass.ranking.db.execute("select vezes from tocadas").fetchall()[0][0] == 3, "lote contado uma vez so")
confere(pedir("/v1/settings", {"first": {"x": "1"}}, a["token"])[1] == {"settings": {"x": "1"}}, "primeiros ajustes guardados")
confere(pedir("/v1/settings", {"first": {"x": "9"}}, a["token"])[1] == {"settings": {"x": "1"}}, "os da conta valem mais")
confere(pedir("/v1/settings", {"set": {"y": "2"}}, a["token"])[1] == {"settings": {"x": "1", "y": "2"}}, "ajuste mudado")
confere(pedir("/v1/settings", [1], a["token"])[0] == 400 and pedir("/v1/clock", {"ticket": "é.x", "at": 1}, a["token"])[0] == 400, "lixo recusado sem cair")
servidor.shutdown()
print("tudo certo" if not erros else f"{erros} com erro")
raise SystemExit(bool(erros))
