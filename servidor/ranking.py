#!/usr/bin/env python3
"""O ranking do GH2-Online: um servidor so nosso, sem nada alem do Python 3.11.

    python3 ranking.py [--porta 7790] [--dados ranking.db] [--escuta 0.0.0.0]

Fala o que src/online/board_client.cpp e account.cpp pedem. Diferente do
servico do GHClassic, ele nao toca a musica de novo para conferir os pontos:
confia no que o jogo diz, conferindo so se faz sentido (o tempo que a musica
levou, os numeros da corrida entre si). E para jogar entre amigos.
"""
import argparse
import hashlib
import hmac
import json
import os
import re
import secrets
import sqlite3
import sys
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

JUIZ = 1
TOPO = 100
MAIOR_CORPO = 24 << 20          # um chart e a corrida cabem com folga
HORA = 3600
DIFICULDADES = ("expert", "hard", "medium", "easy")
CONTROLES = ("guitar", "gamepad", "keyboard")
# <jogo>.<musica>.<motor>.<parte>.<dificuldade>.<controle>[.s<velocidade>][.failed]
CHAVE = re.compile(r"^([a-z0-9]+\.[A-Za-z0-9_\-]+)\.([a-z0-9]+)\.([a-z0-9_]+)\.(expert|hard|medium|easy|all)\."
                   r"(guitar|gamepad|keyboard|all)(?:\.s(\d{2,3}))?(\.failed)?$")
TABELAS = """
create table if not exists conta (
    id integer primary key, pid text unique not null, aparelho text unique not null,
    nome text not null, ajustes text not null default '{}', criada integer not null);
create table if not exists sessao (hash text primary key, conta integer not null, criada integer not null);
create table if not exists corrida (
    conta integer not null, quadro text not null, pontos integer not null, sequencia integer not null,
    estrelas integer not null, acertos integer not null, erros integer not null, fc integer not null,
    quando integer not null, precisao integer not null, algum_fc integer not null,
    primary key (conta, quadro));
create index if not exists por_quadro on corrida (quadro, pontos desc);
create table if not exists tocadas (conta integer not null, quadro text not null, vezes integer not null,
    primary key (conta, quadro));
create table if not exists lote (id text primary key, quando integer not null);
create table if not exists segredo (nome text primary key, valor blob not null);
"""


class Erro(Exception):
    def __init__(self, status, texto):
        super().__init__(texto)
        self.status = status


def resumo(texto):
    return hashlib.sha256(texto.encode()).hexdigest()


def nome_limpo(nome):
    return " ".join("".join(c for c in nome if c.isprintable()).split())[:24]


def inteiro(texto, maior=2**31 - 1):
    if not isinstance(texto, (str, int)) or isinstance(texto, bool) or not re.fullmatch(r"\d{1,10}", str(texto)):
        raise Erro(400, "numero invalido")
    return min(int(texto), maior)


class Ranking:
    def __init__(self, dados):
        self.trava = threading.RLock()
        self.db = sqlite3.connect(dados, check_same_thread=False, isolation_level=None)
        self.db.row_factory = sqlite3.Row
        self.db.execute("pragma journal_mode=wal")
        self.db.executescript(TABELAS)
        self.db.execute("insert or ignore into segredo values ('bilhete', ?)", (secrets.token_bytes(32),))
        self.chave = self.db.execute("select valor from segredo where nome='bilhete'").fetchone()[0]

    # ---- contas ----

    def entrar(self, aparelho, nome):
        nome = nome_limpo(nome)
        if not re.fullmatch(r"[A-Za-z0-9_\-]{24}", aparelho) or not nome:
            raise Erro(400, "entrada invalida")
        agora = int(time.time())
        with self.trava:
            conta = self.db.execute("select * from conta where aparelho=?", (resumo(aparelho),)).fetchone()
            if not conta:
                self.db.execute("insert into conta (pid, aparelho, nome, criada) values (?,?,?,?)",
                                (secrets.token_hex(8), resumo(aparelho), nome, agora))
                conta = self.db.execute("select * from conta where aparelho=?", (resumo(aparelho),)).fetchone()
            sessao = secrets.token_urlsafe(32)
            self.db.execute("insert into sessao values (?,?,?)", (resumo(sessao), conta["id"], agora))
            # As ultimas sessoes de cada conta bastam.
            self.db.execute("delete from sessao where conta=? and hash not in (select hash from sessao where conta=? "
                            "order by rowid desc limit 10)", (conta["id"], conta["id"]))
        return {"status": "ok", "token": sessao, "pid": conta["pid"], "number": conta["id"], "name": conta["nome"]}

    def conta(self, sessao):
        achada = self.db.execute("select conta.* from sessao join conta on conta.id=sessao.conta where hash=?",
                                 (resumo(sessao),)).fetchone() if sessao else None
        if not achada:
            raise Erro(401, "sessao desconhecida")
        return achada

    def renomear(self, conta, nome):
        nome = nome_limpo(nome or "")
        if nome and nome != conta["nome"]:
            self.db.execute("update conta set nome=? where id=?", (nome, conta["id"]))
            return nome
        return conta["nome"]

    # ---- o relogio de uma musica ----

    def bilhete(self, dados):
        corpo = json.dumps(dados, separators=(",", ":")).encode().hex()
        return corpo + "." + hmac.new(self.chave, corpo.encode(), "sha256").hexdigest()

    def abrir(self, bilhete):
        corpo, _, selo = str(bilhete).partition(".")
        if not hmac.compare_digest(selo.encode("utf-8", "replace"), hmac.new(self.chave, corpo.encode("utf-8", "replace"), "sha256").hexdigest().encode()):
            raise Erro(400, "bilhete invalido")
        return json.loads(bytes.fromhex(corpo))

    def relogio(self, conta, pedido):
        agora = time.time()
        if "ticket" not in pedido:
            chave, ms = pedido.get("key"), pedido.get("at")
            if not isinstance(chave, str) or not CHAVE.match(chave) or not isinstance(ms, int):
                raise Erro(400, "relogio invalido")
            return {"ticket": self.bilhete({"c": conta["id"], "k": chave, "a": ms, "t": agora})}
        dito = self.abrir(pedido["ticket"])
        if dito["c"] != conta["id"]:
            raise Erro(400, "bilhete de outra conta")
        if "run" in pedido:
            if "f" not in dito or agora - dito["u"] > HORA or not re.fullmatch(r"[0-9a-f]{32}", str(pedido["run"])):
                raise Erro(400, "musica sem fim marcado")
            return {"ticket": self.bilhete({**dito, "r": pedido["run"]})}
        if not isinstance(pedido.get("at"), int) or "f" in dito:
            raise Erro(400, "relogio invalido")
        return {"ticket": self.bilhete({**dito, "f": pedido["at"], "u": agora})}

    # ---- corridas ----

    @staticmethod
    def cabecalho(corrida):
        """As linhas "# nome valor" de uma corrida (run_pack.h, comprimida por
        run_file.cpp). So o comeco e aberto: e onde elas ficam."""
        try:
            corrida = zlib.decompressobj(-15).decompress(corrida, 65536)
        except zlib.error:
            raise Erro(400, "corrida estragada") from None
        if corrida[:4] != b"GHR2":
            raise Erro(400, "corrida em outro formato")
        tamanho = passo = 0
        for onde in range(4, 9):
            if onde >= len(corrida):
                raise Erro(400, "corrida cortada")
            tamanho |= (corrida[onde] & 127) << passo
            passo += 7
            if corrida[onde] < 128:
                break
        else:
            raise Erro(400, "corrida estragada")
        texto = corrida[onde + 1:onde + 1 + tamanho]
        if len(texto) != tamanho:
            raise Erro(400, "corrida cortada")
        linhas = {}
        for linha in texto.decode("utf-8", "replace").splitlines():
            if linha.startswith("# "):
                nome, _, valor = linha[2:].partition(" ")
                linhas.setdefault(nome, valor)
        return linhas

    def enviar(self, conta, campos):
        def recusa(codigo, porque, veredito="rejected"):
            print(f"[ranking] {conta['nome']}: {codigo}, {porque}", flush=True)
            return {"verdict": veredito, "code": codigo, "why": porque, "judge": JUIZ}

        corrida = campos.get("run", b"")
        quadro = campos.get("board", b"").decode("utf-8", "replace")
        achado = CHAVE.match(quadro)
        if not achado or "all" in achado.group(4, 5):
            raise Erro(400, "quadro invalido")
        nome = self.renomear(conta, campos.get("name", b"").decode("utf-8", "replace"))
        dito = self.cabecalho(corrida)
        # O quadro e o da corrida, a nao ser pelo que o song.ini muda numa
        # customizada ("-...") e pela marca das que falharam.
        curto = re.sub(r"^(custom\.[^.\-]+)-[^.]*", r"\1", quadro.removesuffix(".failed"))
        if curto != re.sub(r"^(custom\.[^.\-]+)-[^.]*", r"\1", dito.get("key", "")):
            return recusa("quadro", "a corrida e de outro quadro")
        if (dito.get("failed") == "1") != quadro.endswith(".failed"):
            return recusa("quadro", "a corrida falhou e o quadro nao, ou o contrario")
        if "score" not in dito:
            return recusa("modo", "so valem musicas tocadas sozinho")
        pontos, estrelas = inteiro(dito["score"]), inteiro(dito.get("stars", "0"))
        sequencia, acertos = inteiro(dito.get("streak", "0")), inteiro(dito.get("hit", "0"))
        erros, precisao = inteiro(dito.get("passed", "0")), inteiro(dito.get("accuracy", "0"))
        if sequencia > acertos or estrelas > 5 or precisao > 10000 or (pontos and not acertos):
            return recusa("numeros", "os numeros da corrida nao batem")
        try:
            relogio = self.abrir(campos.get("clock", b"").decode("ascii", "replace"))
        except (Erro, ValueError):
            return recusa("relogio", "sem o relogio da musica", "untimed")
        if relogio.get("r") != hashlib.md5(corrida).hexdigest() or relogio["c"] != conta["id"] or relogio["k"] != dito.get("key"):
            return recusa("relogio", "o relogio e de outra corrida", "untimed")
        velocidade = int(achado.group(6) or 100) / 100
        devia, levou = (relogio["f"] - relogio["a"]) / 1000 / velocidade, relogio["u"] - relogio["t"]
        if levou < devia * 0.97 - 3 or levou > devia * 1.03 + 20:
            return recusa("tempo", f"a musica levou {levou:.0f} s e devia levar {devia:.0f} s")
        fc = erros == 0 and acertos > 0 and sequencia == acertos
        with self.trava:
            antes = self.db.execute("select * from corrida where conta=? and quadro=?", (conta["id"], quadro)).fetchone()
            if not antes:
                self.db.execute("insert into corrida values (?,?,?,?,?,?,?,?,?,?,?)",
                                (conta["id"], quadro, pontos, sequencia, estrelas, acertos, erros, fc, int(time.time()), precisao, fc))
            else:
                if pontos > antes["pontos"]:
                    self.db.execute("update corrida set pontos=?, sequencia=?, estrelas=?, acertos=?, erros=?, fc=?, quando=? "
                                    "where conta=? and quadro=?",
                                    (pontos, sequencia, estrelas, acertos, erros, fc, int(time.time()), conta["id"], quadro))
                self.db.execute("update corrida set precisao=max(precisao,?), algum_fc=max(algum_fc,?) where conta=? and quadro=?",
                                (precisao, fc, conta["id"], quadro))
            melhor = self.db.execute("select * from corrida where conta=? and quadro=?", (conta["id"], quadro)).fetchone()
            lugar = 1 + self.db.execute("select count(*) from corrida where quadro=? and (pontos>? or (pontos=? and quando<? ))",
                                        (quadro, melhor["pontos"], melhor["pontos"], melhor["quando"])).fetchone()[0]
        print(f"[ranking] {nome}: {pontos} em {quadro}, lugar {lugar}", flush=True)
        return {"verdict": "accepted", "judge": JUIZ, "board": quadro, "score": pontos, "place": lugar,
                "row": [conta["pid"], melhor["pontos"], melhor["estrelas"], bool(melhor["fc"])],
                "accuracy": melhor["precisao"], "you": {"pid": conta["pid"], "name": nome}}

    def meus(self, conta, nome):
        nome = self.renomear(conta, nome)
        linhas = self.db.execute("select * from corrida where conta=?", (conta["id"],)).fetchall()
        return {"judge": JUIZ, "you": {"pid": conta["pid"], "name": nome},
                "boards": {l["quadro"]: [l["pontos"], l["sequencia"], l["estrelas"], l["acertos"], l["erros"], l["precisao"],
                                         bool(l["algum_fc"])] for l in linhas}}

    def quadro(self, chave):
        achado = CHAVE.match(chave)
        if not achado:
            raise Erro(400, "quadro invalido")
        musica, motor, parte, dificuldade, controle, velocidade, falhou = achado.groups()
        fim = (f".s{velocidade}" if velocidade else "") + (falhou or "")
        chaves = {f"{musica}.{motor}.{parte}.{d}.{c}{fim}": (d, c) for d in DIFICULDADES for c in CONTROLES
                  if dificuldade in ("all", d) and controle in ("all", c)}
        marcas = ",".join("?" * len(chaves))
        linhas, vistos = [], set()
        for l in self.db.execute(f"select corrida.*, pid, nome from corrida join conta on conta.id=conta where quadro in ({marcas}) "
                                 "order by pontos desc, quando", list(chaves)):
            if l["conta"] not in vistos and len(linhas) < TOPO:
                vistos.add(l["conta"])
                linhas.append([l["pid"], l["nome"], l["conta"], l["pontos"], l["estrelas"], bool(l["fc"]), *chaves[l["quadro"]]])
        outros = set()
        for (q,) in self.db.execute("select distinct quadro from corrida where substr(quadro,1,?)=?", (len(musica) + 1, musica + ".")):
            if (o := CHAVE.match(q)) and not o.group(7):
                outros.add(f"{o.group(2)}.{o.group(3)}" + (f".s{o.group(6)}" if o.group(6) else ""))
        return {"rows": linhas, "others": sorted(outros), "wanted": False}

    # ---- o resto ----

    def tocou(self, conta, pedido):
        lote, vezes = pedido.get("batch"), pedido.get("plays")
        if not isinstance(lote, str) or len(lote) > 64 or not isinstance(vezes, dict) or len(vezes) > 500:
            raise Erro(400, "lote invalido")
        with self.trava:
            if self.db.execute("insert or ignore into lote values (?,?)", (f"{conta['id']}|{lote}", int(time.time()))).rowcount:
                for quadro, n in vezes.items():
                    if CHAVE.match(quadro):
                        self.db.execute("insert into tocadas values (?,?,?) on conflict do update set vezes=vezes+excluded.vezes",
                                        (conta["id"], quadro, inteiro(n, 1000)))
        return {"ok": True}

    def ajustes(self, conta, pedido):
        with self.trava:
            meus = json.loads(self.db.execute("select ajustes from conta where id=?", (conta["id"],)).fetchone()[0])
            novos = pedido.get("set") if "set" in pedido else ({} if meus else pedido.get("first"))
            if not isinstance(novos, dict) or not all(isinstance(v, str) for v in novos.values()):
                raise Erro(400, "ajustes invalidos")
            meus.update(novos)
            texto = json.dumps(meus)
            if len(texto) > 16384:
                raise Erro(400, "ajustes demais")
            self.db.execute("update conta set ajustes=? where id=?", (texto, conta["id"]))
        return {"settings": meus}


def formulario(tipo, corpo):
    """Os campos de um multipart, em bytes, tais como vieram."""
    achado = re.search(r'boundary="?([^";]+)"?', tipo)
    if not achado:
        raise Erro(400, "formulario invalido")
    campos = {}
    for parte in (b"\r\n" + corpo).split(b"\r\n--" + achado.group(1).encode())[1:]:
        cabeca, meio, valor = parte.partition(b"\r\n\r\n")
        nome = re.search(rb'[; ]name="([^"]*)"', cabeca)
        if meio and nome:
            campos[nome.group(1).decode("utf-8", "replace")] = valor
    return campos


class Pedido(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 60
    ranking = None

    def log_message(self, *_):
        pass

    def responder(self, status, dados):
        corpo = json.dumps(dados, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(corpo)))
        self.end_headers()
        self.wfile.write(corpo)

    def atender(self, metodo):
        try:
            r, partes = self.ranking, urlsplit(self.path)
            busca = {k: v[0] for k, v in parse_qs(partes.query).items()}
            corpo = b""
            if metodo == "POST":
                tamanho = self.headers.get("Content-Length", "")
                if not tamanho.isdigit() or int(tamanho) > MAIOR_CORPO:
                    self.close_connection = True
                    raise Erro(413, "corpo grande demais")
                corpo = self.rfile.read(int(tamanho))
            rota = (metodo, partes.path)
            if rota == ("GET", "/v1/hello"):
                return self.responder(200, {"service": "gh2-online"})
            if rota == ("GET", "/v1/board"):
                with r.trava:
                    return self.responder(200, r.quadro(busca.get("key", "")))
            tipo = self.headers.get("Content-Type", "")
            campos = formulario(tipo, corpo) if tipo.startswith("multipart/") else {}
            if rota == ("POST", "/v1/auth/device"):
                return self.responder(200, r.entrar(campos.get("device", b"").decode("utf-8", "replace"),
                                                    campos.get("name", b"").decode("utf-8", "replace")))
            with r.trava:
                conta = r.conta(self.headers.get("Authorization", "").removeprefix("Bearer "))
                if rota == ("GET", "/v1/mine"):
                    return self.responder(200, r.meus(conta, busca.get("name", "")))
                if rota == ("POST", "/v1/submit"):
                    return self.responder(200, r.enviar(conta, campos))
                if rota == ("POST", "/v1/chart"):
                    return self.responder(200, {"ok": True})
                pedido = json.loads(corpo) if corpo else None
                if not isinstance(pedido, dict):
                    raise Erro(400, "pedido invalido")
                feito = {"/v1/clock": r.relogio, "/v1/plays": r.tocou, "/v1/settings": r.ajustes}.get(partes.path)
                if not feito:
                    raise Erro(404, "nao existe")
                return self.responder(200, feito(conta, pedido))
        except Erro as erro:
            self.responder(erro.status, {"error": str(erro)})
        except (ValueError, KeyError, TypeError) as erro:
            self.responder(400, {"error": f"pedido invalido: {type(erro).__name__}"})
        except (ConnectionError, TimeoutError):
            self.close_connection = True

    def do_GET(self):
        self.atender("GET")

    def do_POST(self):
        self.atender("POST")


def servir(porta, dados, escuta="0.0.0.0"):
    tipo = type("PedidoDoRanking", (Pedido,), {"ranking": Ranking(dados)})
    servidor = ThreadingHTTPServer((escuta, porta), tipo)
    servidor.daemon_threads = True
    return servidor


if __name__ == "__main__":
    a = argparse.ArgumentParser(description="O ranking do GH2-Online")
    a.add_argument("--porta", type=int, default=7790)
    a.add_argument("--dados", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "ranking.db"))
    a.add_argument("--escuta", default="0.0.0.0")
    o = a.parse_args()
    s = servir(o.porta, o.dados, o.escuta)
    print(f"[ranking] ouvindo em {o.escuta}:{o.porta}, dados em {o.dados}", flush=True)
    try:
        s.serve_forever()
    except KeyboardInterrupt:
        sys.exit(0)
