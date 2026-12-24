# Live camera over LoRa

[English](#english) | [Português](#português)

## English

A camera seen in a page of the browser, with the video going through the radio
between two Heltec WiFi LoRa 32 V3 boards (ESP32-S3 and SX1262): 128x128, gray,
about 10 frames per second.

```text
camera -> far computer -> USB -> board ~~ LoRa ~~> board -> USB -> this computer -> page
             (feed.py)         (encoder)          (decoder)          (decoder)
```

| Measured with the boards in the same place | SF5 | SF7 |
|---|---|---|
| Frames per second | 9.4 | 10.0 |
| Delay from the camera to the page | 0.46 s | 0.52 s |
| Time to encode a frame | 95 ms | 57 ms |
| Bytes per frame | 483 | 230 |
| PSNR of a synthetic scene | 45 dB | 37 dB |

With a real camera and SF5, it was from 33 dB, with noise and movement, to 45 dB in
a still room. The radio uses 500 kHz at 920 MHz with -9 dBm. **Check the frequency, the bandwidth, and the
power that your country allows** before you change them or go outdoors; they are in
[`transmission.py`](host/transmission.py).

**Boards.** The same program goes in both:

```bash
cd example/lora_camera/firmware
pio run -t upload --upload-port /dev/ttyUSB0
```

**Far computer.** Linux, with SSH access by key, and Python with `av`, `numpy`, and
`pyserial`. The program copies its own files there.

**This computer.** Python 3.10+ with `pyserial`, and the library: `make shared` on
Linux, or `make dll` for Windows (needs MinGW-w64). Then:

```bash
export LORA_FAR_HOST=user@host
python example/lora_camera/host/live_camera.py
```

Open <http://127.0.0.1:8130>. The page can also use the camera of this computer:
its frames go by the network to the far one and come back by LoRa.

| Variable | Meaning | Default |
|---|---|---|
| `LORA_FAR_HOST` | Far computer, as `user@host` | required |
| `LORA_NEAR` | Serial port of the board of this computer | `COM4` or `/dev/ttyUSB0` |
| `LORA_FAR_PORT` | Serial port of the far board | `/dev/ttyUSB0` |
| `LORA_FAR_CAMERA` | Camera of the far computer | `/dev/video0` |
| `LORA_FAR_FOLDER` | Folder for the program, in the far computer | `lora-camera` |
| `LORA_FAR_PYTHON` | Python of the far computer, from that folder | `python3` |

| File | What it does |
|---|---|
| `firmware/src/main.cpp` | Commands from the computer |
| `firmware/src/camera.cpp` | Sending board: frames, encoder, and pace |
| `firmware/src/receiver.cpp` | Receiving board: decoder and answers |
| `firmware/src/sender.cpp`, `radio.cpp` | Task of the radio, and the SX1262 |
| `firmware/src/second_core.cpp` | Second core for the encoder |
| `host/live_camera.py`, `page.html` | Local server and page |
| `host/transmission.py` | One transmission, which starts again if it breaks |
| `host/far_camera.py`, `feed.py`, `board.py` | Camera, packing for the serial port, and the port |

## Português

Uma câmera vista em uma página do navegador, com o vídeo passando pelo rádio
entre duas placas Heltec WiFi LoRa 32 V3 (ESP32-S3 e SX1262): 128x128, em tons de
cinza, cerca de 10 quadros por segundo. A [tabela acima](#english) traz as
medidas, com as placas no mesmo lugar. Com uma câmera real e SF5, foi de 33 dB, com
ruído e movimento, a 45 dB em um quarto parado.

O rádio usa 500 kHz em 920 MHz com -9 dBm. **Confira a frequência, a largura de
banda e a potência permitidas no seu país** antes de mudar esses valores ou de usar
ao ar livre; eles ficam em [`transmission.py`](host/transmission.py).

1. **Placas.** Grave o mesmo programa nas duas, com `pio run -t upload` na pasta
   `firmware`.
2. **Outro computador.** Linux, com acesso SSH por chave e Python com `av`, `numpy`
   e `pyserial`. O programa copia para lá os arquivos de que precisa.
3. **Este computador.** Python 3.10+ com `pyserial`, e a biblioteca: `make shared`
   no Linux ou `make dll` para Windows (precisa do MinGW-w64).
4. Defina `LORA_FAR_HOST=usuario@maquina`, rode
   `python example/lora_camera/host/live_camera.py` e abra
   <http://127.0.0.1:8130>.

A página também pode usar a câmera deste computador: os quadros vão pela rede até
o outro e voltam por LoRa. As demais variáveis e os arquivos estão nas tabelas da
seção em inglês.
