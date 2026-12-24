# Examples

[English](#english) | [Português](#português)

## English

One short program for each feature, grouped by subject. They make their own pictures,
so nothing has to be downloaded. From the root of the repository:

```bash
make run-examples                       # builds and runs all of the C ones
./bin/examples/codec/round_trip         # one of them, after `make examples`

make shared                             # for the Python ones, which need NumPy
python example/python/jpeg.py
```

The `.jpg` files go to the folder where the program runs: `bin/examples` with
`make run-examples`.

| Folder | Example | What it shows |
|---|---|---|
| [`jpeg`](jpeg) | [`to_file.c`](jpeg/to_file.c) | Writes a `.jpg` file |
| | [`to_memory.c`](jpeg/to_memory.c) | Writes it into a buffer, and how large the buffer must be |
| | [`strips.c`](jpeg/strips.c) | Encodes rows as they arrive, without the whole image in memory |
| | [`smaller.c`](jpeg/smaller.c) | Size with each option that makes the file smaller |
| | [`shared_tables.c`](jpeg/shared_tables.c) | Sends the tables once, then short files |
| [`input`](input) | [`pixel_formats.c`](input/pixel_formats.c) | Gray, RGB565, and YUYV, as cameras deliver them |
| | [`crop.c`](input/crop.c) | Encodes a part of an image without copying it |
| [`codec`](codec) | [`round_trip.c`](codec/round_trip.c) | Compresses and decompresses |
| | [`own_buffer.c`](codec/own_buffer.c) | Decompresses into memory of the application |
| | [`quality.c`](codec/quality.c) | Quality, the factor `k`, and the size of the file |
| | [`transforms.c`](codec/transforms.c) | Compares the five transforms |
| | [`custom_tables.c`](codec/custom_tables.c) | Quantization tables of your own |
| | [`coefficients.c`](codec/coefficients.c) | A block before and after quantization, and in zig-zag order |
| | [`errors.c`](codec/errors.c) | What the functions return when something is wrong |
| [`frame`](frame) | [`send_and_receive.c`](frame/send_and_receive.c) | A frame with its own parameters, which tells if it was damaged |
| | [`options.c`](frame/options.c) | Size of the frame with each option |
| | [`smallest.c`](frame/smallest.c) | Data without a header, when both sides know the parameters |
| | [`serial.c`](frame/serial.c) | COBS, to mark the end of each message in a serial port |
| [`lora`](lora) | [`video.c`](lora/video.c) | Encodes and decodes video with a budget of bytes per frame |
| | [`lossy_radio.c`](lora/lossy_radio.c) | Codec and link over a simulated radio that loses packets |
| | [`lost_frame.c`](lora/lost_frame.c) | Recovers from a lost frame without the link |
| | [`options.c`](lora/options.c) | Changes the options of the codec |
| [`python`](python) | [`jpeg.py`](python/jpeg.py) | Writes a `.jpg` from a NumPy array |
| | [`transforms.py`](python/transforms.py) | Compares the five transforms |
| | [`frame.py`](python/frame.py) | Encodes and decodes a frame |
| | [`lora_video.py`](python/lora_video.py) | Video for LoRa, without NumPy |

[`common`](common) has the pictures and the PSNR that the C examples share.
[`process_images`](process_images) is a larger tool: it compares the transforms on
BMP files of yours, with PSNR, SSIM, and bits per pixel.

```bash
make examples
./bin/process_images 0.5 photo.bmp      # results in example/output_*/
```

## Português

Um programa curto para cada funcionalidade, agrupados por assunto. Eles criam as
próprias imagens, então não é preciso baixar nada. Na raiz do repositório:

```bash
make run-examples                       # compila e roda todos os exemplos em C
./bin/examples/codec/round_trip         # só um deles, depois de `make examples`

make shared                             # para os de Python, que precisam do NumPy
python example/python/jpeg.py
```

Os arquivos `.jpg` ficam na pasta em que o programa roda: `bin/examples`, no caso de
`make run-examples`.

| Pasta | O que mostra |
|---|---|
| [`jpeg`](jpeg) | `.jpg` em arquivo, em memória e linha por linha; opções para diminuir o arquivo; tabelas enviadas uma só vez |
| [`input`](input) | Formatos de pixel das câmeras e recorte sem copiar a imagem |
| [`codec`](codec) | Comprimir e descomprimir, qualidade, transformadas, tabelas próprias, coeficientes e erros |
| [`frame`](frame) | Envio com verificação de erros, opções do frame, dados sem cabeçalho e COBS para porta serial |
| [`lora`](lora) | Vídeo com um orçamento de bytes por quadro, rádio simulado que perde pacotes, quadro perdido e opções do codec |
| [`python`](python) | `.jpg`, transformadas, frame e vídeo para LoRa em Python |

A tabela em inglês descreve [cada arquivo](#english). A pasta [`common`](common) tem as
imagens e a PSNR que os exemplos em C compartilham. Já
[`process_images`](process_images) é uma ferramenta maior, que compara as transformadas
em arquivos BMP seus.
