# lora

[English](#english) | [Português](#português)

## English

Gray video over LoRa, for microcontrollers: a codec that spends a few hundred
bytes per frame, and a link that recovers lost packets. It carried 128x128 video at
10 frames per second between two ESP32-S3 boards.

![Frames received by LoRa](../../docs/lora/frames.png)

*Figure 1. The same instant (4.5 s) of four test videos, as received by the board.
Under each picture, the bytes of that frame and its PSNR.*

The API is in [`include/libimage/lora.h`](../../include/libimage/lora.h), and a short
example is in the [main README](../../README.md#live-video-over-lora). The radio
driver, the camera, and the display belong to your application.

### Results on the boards

Two Heltec WiFi LoRa 32 V3 (ESP32-S3 at 240 MHz, SX1262) in two rooms, 500 kHz of
bandwidth and -9 dBm. Six videos, 60 frames each, that were not used to tune the
codec. The mean of all of them:

| | SF5 | SF5, 10% of packets dropped | SF7 |
|---|---:|---:|---:|
| Frames received and decoded | 360 of 360 | 360 of 360 | 360 of 360 |
| Bytes per frame | 658 | 622 | 244 |
| PSNR | 40.5 dB | 40.3 dB | 35.2 dB |
| Worst frame | 32.3 dB | 31.6 dB | 27.1 dB |
| SSIM | 0.974 | 0.972 | 0.939 |
| Encoding time | 87 ms | 85 ms | 48 ms |
| Decoding time | 14 ms | 13 ms | 7 ms |
| Mean delay, capture to arrival | 0.48 s | 0.78 s | 0.62 s |
| Longest delay | 1.2 s | 1.4 s | 1.4 s |

SF5 takes more bytes in the same time, but needs a signal about 5 dB stronger than
SF7, so it reaches less far. The range was not measured.

| PSNR in dB, mean (worst frame) | SF5 | SF7 |
|---|---:|---:|
| Akiyo | 45.3 (43.3) | 40.0 (36.6) |
| News | 39.8 (36.9) | 33.2 (30.8) |
| Hall monitor | 41.5 (39.1) | 36.3 (32.8) |
| Container | 41.4 (39.5) | 37.4 (35.4) |
| Foreman | 35.5 (32.3) | 30.2 (27.1) |
| Carphone | 39.5 (36.6) | 34.2 (30.9) |

![PSNR of each frame](../../docs/lora/psnr.png)

*Figure 2. PSNR of each frame. The peaks are the key frames, one in every eight,
which are better because the next ones are predicted from them. Dotted: the floor of
26 dB asked for.*

![Encoding time and delay](../../docs/lora/timing.png)

*Figure 3. Left: encoding time in the board; the box has half of the frames and the
whiskers go from 5% to 95%. Dotted: the 100 ms between two frames. One frame may take
longer, but the mean may not. Right: fraction of the frames that arrived within each
delay.*

### How many bytes for how much quality

![PSNR and bytes per frame](../../docs/lora/rate.png)

*Figure 4. Mean PSNR for budgets from 100 to 900 bytes per frame, 60 frames at 10
frames per second. Measured on a computer, without the queue of a radio. Akiyo stops
near 790 bytes because it reaches the finest step.*

A packet of 255 bytes takes about 36 ms at SF5 and 100 ms at SF7, with 500 kHz. Start
from the bytes that your radio carries between two frames, and leave some room for
questions and packets sent again.

### What each technique gives

Gain in the mean PSNR when each one was added to the ones before, at 225 bytes per
frame, on the videos used for tuning. Differences below 0.05 dB are not conclusive.

| Technique | Gain |
|---|---:|
| Four motion vectors in a macroblock | +0.42 dB |
| 4x4 or 8x8 transform, chosen for each macroblock | +0.33 dB |
| Better key frames, kept as a second reference | +0.27 dB |
| Halfway frame with intermediate quality | +0.24 dB |
| Motion in quarters of a pixel | +0.20 dB |
| Interpolation with 4 taps instead of 2 | +0.13 dB |
| Cheaper bits in the decisions | +0.10 dB |
| Probabilities with a fast and a slow estimate | +0.08 dB |

The 16x16 transform exists, but is off in the default options: it gave 0.05 dB and
costs time.

### Files

| File | What it does |
|---|---|
| `codec.c`, `encoder.c`, `syntax.c` | Frames, choices for each macroblock, and the bitstream |
| `predict.c`, `search.c`, `squares_s3.c` | Prediction, motion search, and its ESP32-S3 vector version |
| `transform.c`, `quantize.c`, `range_coder.c` | Transforms, quantization, and entropy coding |
| `reconstruct.c`, `loop_filter.c` | Decoded pixels and deblocking |
| `rate.c` | Step of each frame, from the bytes waiting for the radio |
| `preset.c`, `tables.c` | Default options, trained probabilities, and tables |
| `link.c` | Packets, questions, and packets sent again |

### Limits

- Gray only. Sides are multiples of 16, up to 352. Only 128x128 was measured on the boards.
- The encoder needs about 95 KB of internal RAM for 128x128.
- Both sides need the same version and options.
- The link goes in one direction, between two boards, and has no encryption.
- The radio transmits almost all the time. Check the frequency, the power, and the
  time on air that your country allows.
- Each transmission lasted 6 s, with frames read from the memory of the board.

### About the measurements

The transmissions were made with the experimental version of this codec, before it
came to the library. The library decodes the 1080 frames received to exactly the same
pixels. The scripts and the raw data are not in this repository.

The videos are standard test sequences from the
[Xiph.org collection](https://media.xiph.org/video/derf/), cropped to a square and
reduced to 128x128. The frames in Figure 1 belong to their owners and are not covered
by the license of this library.

## Português

Vídeo em tons de cinza por LoRa, para microcontroladores: um codec que gasta algumas
centenas de bytes por quadro e um enlace que recupera pacotes perdidos. Transmitiu
vídeo de 128x128 a 10 quadros por segundo entre duas placas ESP32-S3.

A [Figura 1](../../docs/lora/frames.png), no início da página, mostra o mesmo instante
(4,5 s) de quatro vídeos de teste: o original e o que a placa recebeu em SF7 e em SF5.

A API está em [`include/libimage/lora.h`](../../include/libimage/lora.h), e há um
exemplo curto no [README principal](../../README.md#live-video-over-lora). O driver do
rádio, a câmera e a tela ficam por conta da sua aplicação.

### Resultados nas placas

Duas Heltec WiFi LoRa 32 V3 (ESP32-S3 a 240 MHz, SX1262) em dois cômodos, com 500 kHz
de banda e -9 dBm. Seis vídeos de 60 quadros, que não foram usados para ajustar o
codec. Média de todos:

| | SF5 | SF5, 10% dos pacotes descartados | SF7 |
|---|---:|---:|---:|
| Quadros recebidos e decodificados | 360 de 360 | 360 de 360 | 360 de 360 |
| Bytes por quadro | 658 | 622 | 244 |
| PSNR | 40,5 dB | 40,3 dB | 35,2 dB |
| Pior quadro | 32,3 dB | 31,6 dB | 27,1 dB |
| SSIM | 0,974 | 0,972 | 0,939 |
| Tempo para comprimir | 87 ms | 85 ms | 48 ms |
| Tempo para descomprimir | 14 ms | 13 ms | 7 ms |
| Atraso médio, da captura à chegada | 0,48 s | 0,78 s | 0,62 s |
| Maior atraso | 1,2 s | 1,4 s | 1,4 s |

O SF5 leva mais bytes no mesmo tempo, mas precisa de um sinal cerca de 5 dB mais forte
que o SF7, por isso alcança menos. O alcance não foi medido.

| PSNR em dB, média (pior quadro) | SF5 | SF7 |
|---|---:|---:|
| Akiyo | 45,3 (43,3) | 40,0 (36,6) |
| News | 39,8 (36,9) | 33,2 (30,8) |
| Hall monitor | 41,5 (39,1) | 36,3 (32,8) |
| Container | 41,4 (39,5) | 37,4 (35,4) |
| Foreman | 35,5 (32,3) | 30,2 (27,1) |
| Carphone | 39,5 (36,6) | 34,2 (30,9) |

- **[Figura 2](../../docs/lora/psnr.png): PSNR de cada quadro.** Os picos são os
  quadros-chave, um a cada oito, melhores porque os seguintes são previstos a partir
  deles. A linha pontilhada é o mínimo pedido, 26 dB.
- **[Figura 3](../../docs/lora/timing.png): tempos.** À esquerda, o tempo para
  comprimir na placa; a caixa tem metade dos quadros, e as hastes vão de 5% a 95%. A
  linha pontilhada marca os 100 ms entre dois quadros: um quadro pode passar disso, a
  média não. À direita, a fração dos quadros que chegou dentro de cada atraso.

### Quantos bytes para quanta qualidade

A [Figura 4](../../docs/lora/rate.png) mostra a PSNR média para orçamentos de 100 a 900
bytes por quadro, medida no computador, sem a fila do rádio. O Akiyo para perto de 790
bytes porque chega ao passo mais fino.

Um pacote de 255 bytes leva cerca de 36 ms em SF5 e 100 ms em SF7, com 500 kHz. Parta
dos bytes que o seu rádio leva entre dois quadros e deixe uma folga para perguntas e
reenvios.

### Quanto rende cada técnica

Ganho na PSNR média quando cada uma foi somada às anteriores, com 225 bytes por quadro,
nos vídeos usados para ajuste. Diferenças abaixo de 0,05 dB não são conclusivas.

| Técnica | Ganho |
|---|---:|
| Quatro vetores de movimento por macrobloco | +0,42 dB |
| Transformada 4x4 ou 8x8, escolhida por macrobloco | +0,33 dB |
| Quadros-chave melhores, guardados como segunda referência | +0,27 dB |
| Quadro do meio com qualidade intermediária | +0,24 dB |
| Movimento em quartos de pixel | +0,20 dB |
| Interpolação com 4 pontos em vez de 2 | +0,13 dB |
| Bits mais baratos nas decisões | +0,10 dB |
| Probabilidades com uma estimativa rápida e uma lenta | +0,08 dB |

A transformada 16x16 existe, mas fica desligada nas opções padrão: rendeu 0,05 dB e
custa tempo. A tabela com a função de cada arquivo está na [seção em inglês](#files).

### Limites

- Só tons de cinza. Os lados são múltiplos de 16, até 352. Nas placas, só 128x128 foi medido.
- O encoder usa cerca de 95 KB de RAM interna para 128x128.
- Os dois lados precisam da mesma versão e das mesmas opções.
- O enlace vai em um sentido só, entre duas placas, e não tem criptografia.
- O rádio transmite quase o tempo todo. Confira a frequência, a potência e o tempo no ar
  permitidos no seu país.
- Cada transmissão durou 6 s, com quadros lidos da memória da placa.

### Sobre as medidas

As transmissões foram feitas com a versão experimental deste codec, antes de ele vir
para a biblioteca. A biblioteca decodifica os 1080 quadros recebidos exatamente nos
mesmos pixels. Os scripts e os dados brutos não estão neste repositório.

Os vídeos são sequências de teste da [coleção da Xiph.org](https://media.xiph.org/video/derf/),
cortadas em quadrado e reduzidas a 128x128. Os quadros da Figura 1 pertencem aos seus
donos e não são cobertos pela licença desta biblioteca.
