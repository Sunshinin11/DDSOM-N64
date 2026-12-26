# Simulador do PC

Roda no PC a mesma lógica do port (código do 68000 traduzido e `port_n64/board.cpp`), a dezenas de milhares de quadros por segundo, com um desenhista de referência do vídeo da CPS-2. Serve para achar cenas, medir e conferir a imagem do N64 ponto a ponto. Precisa dos dados gerados por `prepare_assets.py`.

```sh
make -C tools/pc traduz && make -C tools/pc -j8
```

- `joga ITENS...`: segue um roteiro. Itens: `N` (espera N quadros), `Z`, `ST`, `B`, `A`, `SEL`, `USE`, `L R U D` (com `:quadros`), `foto=arquivo.ppm`, `st=estado`, `bot=quadros:semente`, `hash`, `anal` (estatística de desenho), `snap=arquivo` ... `fimsnap`.
- `explora SEMENTE PERSONAGEM MILHOES_DE_QUADROS PASTA [2]`: joga sozinho, guarda um estado e uma foto de cada lugar novo e conta as rotinas usadas (`uso.bin`, na ordem de `kRoutines`). A lista `port_n64/resident.txt` saiu daí. `2` põe o segundo jogador.
- `snap` grava o estado e os botões. Copiado para `work/ddsom/n64fs_native/board_snap.bin`, a ROM feita com `DDSOM_EXTRA="-DDDSOM_LOG=1 -DDDSOM_BOARD_SNAP"` começa dali e repete os mesmos botões. Com `-DDDSOM_SNAP_STOP` ela para no último quadro.
