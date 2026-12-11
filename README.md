# Turbo Asfalto

Jogo de corrida arcade pseudo-3D em C (SDL2), inspirado no estilo dos jogos de corrida 16-bit.
Todos os gráficos, pistas e sons são originais e gerados pelo código (sem arquivos externos).

## Compilar e jogar

```sh
make        # requer SDL2 (pacote sdl2 / sdl2-compat) e pkg-config
./turbo
```

## Controles

| Tecla            | Ação                                  |
|------------------|---------------------------------------|
| ↑ / ↓            | Acelerar / frear                      |
| ← / →            | Virar                                 |
| Espaço           | Nitro (3 por corrida)                 |
| A / Z            | Subir / descer marcha (câmbio manual) |
| P                | Pausa                                 |
| Enter            | Confirmar                             |
| Esc              | Menu / sair                           |

Gamepad: A acelera, B freia, X/Y nitro, LB/RB marchas, Start pausa.

## Regras

- 8 carros, 3 voltas; você larga em último.
- O combustível não dura a corrida inteira: entre na **faixa amarela à direita**
  na reta antes da linha de chegada e diminua a velocidade para abastecer.
- Sair da pista reduz a velocidade; bater em árvores, placas e prédios quase para o carro.
- Na neve o carro escorrega mais nas curvas.

## Pistas

Costa Azul · Deserto Rubro · Vale Nevado · Cidade Noturna
