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



<p align="center">
  <img src="https://blogger.googleusercontent.com/img/b/R29vZ2xl/AVvXsEik8ck7bXXtSlJjvAM3lP2GW8BWvzpz2aW7XMcFJ-h40WP8vPJcwSMSJ3swA6c28uNEBGmCZc1FnV9u7C2guOEWKSe7pLPdNsYOnaqL0SCNSC1AkOnagXm3ayqshRlPfQxInsLZA169qfYCSiB4k1lUMgORnu5E4_6qxO_daLXsMFuRUO_J58oyA1U_S2Ff/s1125/screenshot-2026-12-11_18-39-49.png" alt="Captura de tela do maiOs" width="800">
</p>
