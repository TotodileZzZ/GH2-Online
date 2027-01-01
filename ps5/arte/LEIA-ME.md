# Imagens da tela inicial do PS5

As imagens não ficam no código, porque são arte do jogo: vão só no pacote pronto do release. Para o jogo aparecer com ícone e fundo, coloque aqui antes de rodar o `empacotar.sh`:

| Arquivo | O que é |
|---|---|
| `icon0.png` | ícone, 512 x 512 |
| `pic0.dds`, `pic1.dds` | fundo, 3840 x 2160, em BC7 |

Sem elas o jogo é empacotado do mesmo jeito, só que sem as imagens.

`fazer.py` faz os três a partir de uma imagem 16:9 e do ícone do jogo. `ampliar.py` aumenta uma imagem com a IA do NVIDIA App (Windows com placa RTX).
