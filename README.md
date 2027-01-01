# GH2-Online

Online de 2 jogadores para o **Guitar Hero II** no **PC** e no **PS5**, um jogando contra (ou com) o outro, sem servidor: os dois jogos falam direto pela rede. Com um launcher em português no PC e um ranking próprio, opcional.

> **In English:** a fork of [GHClassic](https://github.com/noahbaxter/GHClassic), noahbaxter's recompilation of Guitar Hero II (PS2), that adds two-player online over a LAN or ZeroTier (`src/net/`, `src/gameplay/online/`) a PS5 homebrew port (`ps5/`), a Windows launcher (`launcher/`) and a self-hosted leaderboard (`servidor/`); nothing is sent to GHClassic's own service. PC and PS5 can play together. The game's disc image is not included: you need your own. Docs are in Portuguese; the original README is in [README.GHClassic.md](README.GHClassic.md).

Este projeto parte do [GHClassic](https://github.com/noahbaxter/GHClassic), de noahbaxter, na versão 0.10 (commit `32a9581`), modificado em dezembro de 2026. **Não é um projeto oficial** do GHClassic, da Activision, da Harmonix, da RedOctane nem da Sony. Se algo do online ou do PS5 der problema, não leve para o autor do original.

**A ISO do jogo não vem junto**, nem aqui nem nos pacotes prontos. Você precisa da sua própria cópia do Guitar Hero II de PS2.

## Baixar pronto

Nos [Releases](../../releases):

| Arquivo | Para |
|---|---|
| `GH2-Online-PC.zip` | Windows 10 ou 11 de 64 bits, com o online já ligado |
| `GH2-Online-PS5.zip` | PS5 desbloqueado, com nexHEN e ShadowMount |

Extraia, coloque a sua ISO em `PUT_DISC_HERE` e siga o `LEIA-ME.txt` de dentro. Os dois jogadores precisam da mesma versão: a 1.1.0 não joga com a 1.0.0.

## O que funciona

- PC com PC e PC com PS5, com qualquer um dos dois sendo o host
- Face-Off, Pro Face-Off e Co-op, com a pista, os pontos e o medidor do outro jogador ao vivo
- Menu dentro do jogo: ser o host (P1) ou entrar como cliente (P2), com a lista dos hosts achados na rede
- Nick de cada jogador nas telas e na própria pista
- Música customizada que o outro não tem é enviada na hora (até 400 MB)
- Segurar Start na música desiste, e os dois voltam para a tela de modos ainda conectados
- Launcher no PC: ISO, nick, músicas, imagem, som, online e a aba Controles, que mostra cada aparelho ligado e troca os botões
- Ranking próprio das músicas tocadas sozinho, num servidor seu; nada vai para o ranking do GHClassic original
- No PS5: DualSense, som, saves, músicas customizadas e o nome do usuário do console como nick do P1

**Não tem:** servidor na internet, mais de 2 jogadores e pausa na música online. A câmera e a plateia podem ser diferentes em cada tela.

**Falta testar:** a versão 1.1.0 num PS5 de verdade e com controles e guitarras de verdade no PC, dois PCs em casas diferentes, o modo local de 2 jogadores no console (só foi testado no PC, com a mesma versão compilada para Linux), guitarras de verdade no online e guitarra USB no PS5.

## Testado em

| Onde | Como |
|---|---|
| Windows 11 | PC com PC, com os dois jogos na mesma máquina, direto e com a conexão passando por outro computador (ZeroTier) |
| PS5 com homebrew (nexHEN e ShadowMount) | sozinho e online com o PC, na rede de casa |
| Disco | Guitar Hero II de PS2, americano (SLUS-21447) |

## Jogar

1. Os dois precisam da **mesma versão** do jogo.
2. Na mesma casa, é só estar na mesma rede. Cada um na sua, os dois PCs entram na mesma rede do [ZeroTier](https://www.zerotier.com).
3. Um escolhe MULTIPLAYER e SER O HOST. O outro escolhe MULTIPLAYER e ENTRAR COMO CLIENTE, e depois o nome do host na lista.
4. O host escolhe o modo, o lugar e a música. Cada um escolhe o seu personagem, a guitarra e a dificuldade.

Se o Windows perguntar sobre o firewall, permita: o jogo usa a porta **UDP 7777**.

## Ranking

Opcional. O servidor é um arquivo só, em Python 3, sem instalar nada:

```
python3 servidor/ranking.py --help
```

Em cada jogo, ponha o endereço dele no launcher (aba Online, Servidor do ranking) ou em `board_url`, no `settings.ini`. Depois, no perfil, escolha SIGN IN uma vez; não pede conta nem senha. O servidor acredita na pontuação que o jogo manda e não usa criptografia: deixe-o na rede de casa ou no ZeroTier, para quem você conhece.

## Compilar para PC

Precisa de Git, Python 3.11+ e uma placa de vídeo com Vulkan. No Windows o compilador é baixado sozinho.

```
git clone --recurse-submodules https://github.com/TotodileZzZ/GH2-Online.git
cd GH2-Online
python tools/ghc.py build "C:\caminho\Guitar Hero II (USA).iso"
python tools/ghc.py play
```

O launcher é montado com o que já vem no Windows: `powershell -File launcher\montar.ps1`. Ele fica na mesma pasta do `GHClassic.exe`, e os dois precisam ser da mesma versão.

No jogo compilado por você, ligue o online no `settings.ini` (no pacote pronto já vem ligado):

```
[online]
online_mode = on
```

O resto pode ficar como está. `player_name` guarda o nick (vazio, o jogo pergunta) e `online_peer_ip` só é preciso se a lista de hosts ficar vazia: nele vai o IP do **outro** PC.

## Compilar para PS5

Compila no Linux, ou no Windows pelo WSL, com Clang 19, LLD, CMake, Ninja, ccache, Python 3 e `glslang`.

1. Clone e compile o [ps5-plume-triangle](https://github.com/Nazky/ps5-plume-triangle), de Nazky, e clone o [gta4-ps5](https://github.com/elripalda/gta4-ps5), de elripalda. Deles vêm o SDK, o Vulkan (RADV) e o empacotador.
2. Compile primeiro a versão de PC deste repositório, como acima. O código gerado da sua ISO e as bibliotecas saem de lá.
3. Diga onde está cada coisa e prepare a pasta de trabalho, só na primeira vez:

   ```
   export PS5_TRIANGLE=~/ps5-plume-triangle GTA4_PS5=~/gta4-ps5 GH2_OBRA=~/gh2ps5
   bash ps5/scripts/preparar.sh
   ```

   Se o jogo de PC foi compilado no Windows, defina também `GH2_DEPS` (veja o começo do `preparar.sh`).
4. Compile e empacote:

   ```
   bash ps5/scripts/compilar.sh configure
   bash ps5/scripts/empacotar.sh $GH2_OBRA/build $PS5_TRIANGLE $GTA4_PS5
   ```

   Para o console usar o seu ranking, defina antes `GH2_RANKING=http://192.168.0.10:7790`. Lá o endereço tem de ser em números, e `http`.

5. Copie a pasta `PPSA98604`, criada em `$GH2_OBRA/build/ps5-app`, para dentro de `ps5/`, e ponha a sua ISO em `PUT_DISC_HERE`.
6. Com o jogo fechado e o FTP do console ligado na porta 2121:

   ```
   export PS5_IP=192.168.0.10 PS5_PASTA=/data/homebrew/PPSA98604
   python3 ps5/scripts/enviar.py
   ```

No console o online já vem ligado e o P1 usa o nome do usuário do PS5. As músicas customizadas ficam na pasta `songs` do jogo. O PS5 não tem ZeroTier, então o online dele é só na rede de casa.

O port não muda o fonte do PC: o `ps5/port/aplicar.py` faz as alterações numa cópia. Quando mudar uma edição dele, rode `ps5/scripts/restaurar.sh` antes de compilar de novo.

## Segurança

O online **não tem senha**: quem está na mesma rede consegue ver a sala e entrar. Use na rede de casa ou por uma VPN, como o ZeroTier, e não abra a porta para a internet.

## Pastas

| Pasta | O que é |
|---|---|
| `src/net/` | rede: conexão, salas, envio de músicas e a linha do tempo do outro jogador |
| `src/gameplay/online/` | a partida online |
| `src/ui/` | menus do online, nicks e o nome na pista (`online_*`, `nick*`, `track_names*`) |
| `ps5/port/` | o que muda para o PS5 |
| `ps5/scripts/` | preparar, compilar, empacotar, enviar e ler o registro do console |
| `ps5/testes/` | roteiros de menu e testes do port, sem precisar do console |
| `launcher/` | o launcher do PC |
| `servidor/` | o servidor do ranking e o teste dele |
| `testes_online/` | dois jogos com robôs, uma música inteira pela rede |
| `tests/`, `scenarios/` | testes do GHClassic, mais os do online |

O resto é do GHClassic.

## Créditos e licença

- [noahbaxter](https://github.com/noahbaxter/GHClassic) e colaboradores: GHClassic, base de tudo aqui. Os créditos dele estão em [README.GHClassic.md](README.GHClassic.md#credits)
- [Nazky](https://github.com/Nazky/ps5-plume-triangle): ps5-plume-triangle, a base de vídeo e controle no PS5
- [elripalda](https://github.com/elripalda/gta4-ps5): gta4-ps5, de onde vêm partes da camada do PS5
- [mihawk-99](https://github.com/mihawk-99/PS5_Vulkan): Vulkan e ferramentas do PS5
- Código do online e do port escrito com a IA Claude (Claude Code), dirigido e testado por [TotodileZzZ](https://github.com/TotodileZzZ)

Licença **GPL-3.0**, a mesma do GHClassic (veja [LICENSE](LICENSE)).

Guitar Hero é marca da Activision; PlayStation e PS5 são marcas da Sony. Use com a sua cópia do jogo.
