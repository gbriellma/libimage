# libimage

[![CI](https://github.com/gbriellma/libimage/actions/workflows/ci.yml/badge.svg)](https://github.com/gbriellma/libimage/actions/workflows/ci.yml)
[![C11](https://img.shields.io/badge/C-C11-blue.svg)](https://en.cppreference.com/w/c/11)
[![Python 3.10+](https://img.shields.io/badge/Python-3.10%2B-blue.svg)](https://www.python.org/downloads/)
[![ESP-IDF 5.x](https://img.shields.io/badge/ESP--IDF-5.x-red.svg)](https://docs.espressif.com/projects/esp-idf/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

[English](#english) | [Português](#português)

## English

`libimage` is a small C11 library for JPEG-like image compression with
interchangeable DCTs. The same codec runs on a computer and on an ESP32, so you
can swap the transform and measure its effect on quality, size, and time.

- Standard `.jpg` output with any of its transforms, one strip of the image at a time.
- Five transforms: two exact DCTs and three multiplier-free approximations.
- Camera input as is: RGB888, RGB565, YUV 4:2:2, or grayscale, with padded rows if needed.
- [Live video over LoRa](#live-video-over-lora): a codec for a few hundred bytes per frame, and a link that recovers lost packets.
- Complete by default, with options to [leave out what you do not need](#leaving-parts-out).
- No dependencies beyond the C standard library.
- Python bindings through `ctypes`, and an ESP-IDF component.
- Transforms, tables, and figures of merit [tested against the original papers](#conformance).

> `libimage` writes `.jpg` files but does not read them. It also has a simpler
> format of its own, which needs this library's decoder and is much larger. See
> [Two output formats](#two-output-formats).

### Quick start

You need GCC and GNU Make on Linux or WSL.

```bash
git clone https://github.com/gbriellma/libimage.git
cd libimage
make            # bin/libimage.a and bin/libimage.so
make check      # build and run every test
```

Save this as `app.c`. It writes `out.jpg`, which any viewer opens:

```c
#include <stdio.h>
#include "libimage.h"

static int to_file(void *file, const uint8_t *data, size_t length)
{
    return fwrite(data, 1, length, file) != length;    /* nonzero stops the encoder */
}

int main(void)
{
    uint8_t pixels[16 * 16 * 3] = {0};
    limg_image_t input = {
        .width = 16,
        .height = 16,
        .format = LIMG_FORMAT_RGB888,
        .data = pixels,
    };
    limg_params_t params = {
        .quality = 75,
        .subsampling = LIMG_SUBSAMP_420,
    };
    FILE *file = fopen("out.jpg", "wb");
    if (!file) return 1;

    limg_error_t err = limg_jfif_encode(&input, &params, to_file, file);
    if (fclose(file) != 0 && err == LIMG_SUCCESS) err = LIMG_ERROR_WRITE_FAILED;
    printf("%s\n", limg_error_string(err));
    return err == LIMG_SUCCESS ? 0 : 1;
}
```

Only the quality is required. Fields you do not mention are zero, and zero
always means the complete default.

```bash
cc -Iinclude app.c bin/libimage.a -lm -o app && ./app
```

[`example`](example/README.md) has a short program for each feature, from pixel
formats to video over LoRa; `make run-examples` runs them all.

To try every transform on your own 24-bit BMP files:

```bash
make examples
./bin/process_images 0.5 photo.bmp    # results in example/output_*/
```

### Choosing a transform

| `dct_method` | Transform | Arithmetic | Cost per 8-point pass |
|---|---|---|---|
| `LIMG_DCT_LOEFFLER` | Exact DCT, Loeffler et al. [1] | `float` | 11 multiplications, 29 additions |
| `LIMG_DCT_MATRIX` | Exact DCT by matrix product | `float` | 64 multiplications, 56 additions |
| `LIMG_DCT_RDCT` | Cintra–Bayer approximation [2] | `int32_t` | 22 additions |
| `LIMG_DCT_SILVEIRA_J3` | da Silveira et al., j=3 [3] | `int32_t` | 18 additions |
| `LIMG_DCT_SILVEIRA_J7` | da Silveira et al., j=7 [3] | `int32_t` | 22 additions, 8 doublings |
| `LIMG_DCT_IDENTITY` | None; also skips quantization | `int32_t` | For validation only |

Costs refer to the forward transform. The inverse of an approximation also
scales its input by small integers, built from additions, and divides once at
the end.

Use Loeffler as the default, Matrix as the numeric reference, and j=7 when the
target has no fast multiplier or FPU.

### Two output formats

| | `.jpg` | Own format |
|---|---|---|
| Read by | Any JPEG decoder | `limg_decompress` only |
| Entropy coding | DC prediction and Huffman | Run lengths in whole bytes; Huffman as an option |
| Memory to encode | About 4 KB, plus one strip if rows arrive in pieces | 4 bytes per coefficient |
| Inverse transform | Always the exact inverse DCT | The inverse of the chosen transform |

Average over the
[eight IC-JPEG images](https://github.com/gbriellma/IC-JPEG/tree/master/experiments/imgs),
with 4:4:4 and `k = 0.5`. The `.jpg` files were decoded by libjpeg-turbo:

| Transform | `.jpg` PSNR (dB) | `.jpg` bits per pixel | Own PSNR (dB) | Own bits per pixel |
|---|---:|---:|---:|---:|
| Loeffler | 37.69 | 1.67 | 37.68 | 7.67 |
| Matrix | 37.69 | 1.67 | 37.68 | 7.67 |
| Silveira j=7 | 31.68 | 1.68 | 35.29 | 7.81 |
| RDCT | 31.13 | 1.72 | 34.67 | 7.95 |
| Silveira j=3 | 27.94 | 1.76 | 34.11 | 8.16 |

An approximate transform loses quality in a `.jpg` because the reader inverts it
with the exact DCT. The loss comes from the approximation and does not disappear
at small `k`. With `LIMG_FRAME_HUFFMAN`, the library's own format keeps its PSNR
at the size of a `.jpg`.

### Leaving parts out

Each option removes one part. Savings are averages over the same eight images
with Loeffler, 4:2:0, and quality 75; time was measured on a PC.

| Option | What it leaves out | File size | Encoding time |
|---|---|---:|---:|
| `.subsampling = LIMG_SUBSAMP_400` | Color, which is never computed | −15% | −38% |
| `.coefficients = 15` | Fine detail: keeps 15 of the 64 coefficients of a block (36.4 → 30.4 dB) | −24% | −14% |
| `LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN` | Nothing: a second pass finds better codes, with the same pixels | −3% | +94% |
| `LIMG_FLAG_JPG_OMIT_APP0` | The JFIF segment; common decoders do not need it | −18 bytes | same |
| `LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES` | Standard tables that Motion JPEG decoders assume | −432 bytes | same |
| `LIMG_FLAG_JPG_OMIT_QUANT_TABLES` | Tables that the receiver must already have | −138 bytes | same |

The three `OMIT` flags matter for small images: together they remove 11% of a
160x120 file. Send the tables once with `limg_jfif_write_tables`, then only the
short files. The receiver rebuilds a complete `.jpg` by joining both:

```text
file.jpg = tables without its last 2 bytes + short file without its first 2 bytes
```

Frames have their own options, passed to `limg_frame_encode`:

| Option | Effect |
|---|---|
| `LIMG_FRAME_HUFFMAN` | 77% smaller in the same test, in about the same time |
| `LIMG_FRAME_NO_PAYLOAD_CRC` | 4 bytes less. Without it, two thirds of the single-bit errors went unnoticed in a test, so the link must detect errors |
| `LIMG_FRAME_OMIT_TABLES` | 128 bytes less when custom tables are used; the receiver supplies them |

The smallest output is `limg_frame_payload_encode` with `LIMG_FRAME_HUFFMAN`: no
header at all, for a receiver that knows every parameter.

**Smaller firmware.** Transforms, decoding of old frames, table optimization, and
time measurement can be left out of the build with `-DLIMG_ENABLE_RDCT=0` and
similar switches, listed in [`src/core/config.h`](src/core/config.h), or in menuconfig
under *Component config → libimage*. What is missing returns
`LIMG_ERROR_UNSUPPORTED`. Keeping only the RDCT saves 3 KB of flash in the ESP32
benchmark. Functions that you never call are already dropped by the linker.

### API

The public header is [`include/libimage.h`](include/libimage.h).

| Function | Purpose |
|---|---|
| `limg_jfif_encode`, `limg_jfif_encode_buffer` | Image to a `.jpg`, through a callback or into a buffer |
| `limg_stream_open`, `limg_stream_write_rows`, `limg_stream_close` | Same, for an image that arrives in pieces |
| `limg_compress` | Image to quantized coefficients |
| `limg_decompress` | Coefficients to a newly allocated image |
| `limg_decompress_into` | Same, into a buffer you own, whose capacity is checked |
| `limg_jfif_write_tables` | The tables of a `.jpg`, to be sent once |
| `limg_frame_encode`, `limg_frame_decode` | Coefficients to and from a self-describing frame with CRC |
| `limg_frame_info` | Parameters and size of a frame, from its first 26 bytes |
| `limg_frame_minimal_encode`, `limg_frame_minimal_decode` | Coefficients to and from bytes, with a minimal header (v3) |
| `limg_frame_payload_encode`, `limg_frame_payload_decode` | Same, without the header |
| `limg_frame_alloc_compressed` | Allocates the structure that a minimal decode fills in |
| `limg_jfif_max_size`, `limg_frame_max_size`, `limg_decoded_size` | Buffer sizes: upper limits for the first two, exact for the last |
| `limg_quality_to_factor`, `limg_standard_tables` | The `k` of a quality, and the tables of the JPEG standard |
| `limg_cobs_encode`, `limg_cobs_decode` | Byte stuffing for UART links |
| `limg_free_image`, `limg_free_compressed` | Release what the library allocated |

**Input.** `format` tells how the pixels are stored, and `stride` how many bytes
separate two rows, with 0 for contiguous rows.

| `format` | Pixels |
|---|---|
| `LIMG_FORMAT_RGB888`, `LIMG_FORMAT_GRAY8` | 3 bytes or 1 byte per pixel |
| `LIMG_FORMAT_RGB565`, `LIMG_FORMAT_RGB565_BE` | 2 bytes per pixel, low or high byte first; ESP32 cameras send the high one first |
| `LIMG_FORMAT_YUYV`, `LIMG_FORMAT_UYVY` | 4:2:2, full range; skips the color conversion |

**Parameters**

- `quality`, from 1 to 100, follows the scale of libjpeg.
- `quality_factor`, called `k`, sets the same thing directly when `quality` is
  zero. It multiplies the quantization tables: a larger `k` gives a smaller file
  and lower quality. Quality 50 is k = 1 and quality 75 is k = 0.5. The valid
  range is 0 < k ≤ 32; the experiments use 0.1 to 0.8. A `.jpg` stores steps up
  to 255, which larger tables are limited to from about k = 2.
- `tables` replaces the base tables with your own, from 1 to 255. The `.jpg` and
  the frame carry them. Start from `limg_standard_tables`.
- `coefficients` and the options above leave parts out.
- `LIMG_FLAG_KEEP_COEFFS` keeps the coefficients from before quantization.
- `LIMG_FLAG_SKIP_QUANTIZATION` bypasses quantization.

**Errors.** Codec, `.jpg` and frame functions return a `limg_error_t`, which
`limg_error_string` describes. The minimal frame, payload, and COBS functions
return the number of bytes, or a negative value on failure.

### Encoding in strips

The image does not have to be in memory. Pass rows as they arrive, in any number:

```c
limg_stream_t *stream;
err = limg_stream_open(width, height, LIMG_FORMAT_RGB888, &params, to_file, file, &stream);
if (err == LIMG_SUCCESS) {
    for (int y = 0; y < height; y++) {
        read_line(line);                                /* your camera or sensor */
        limg_stream_write_rows(stream, line, 0, 1);
    }
    err = limg_stream_close(stream);                    /* reports any earlier error */
}
```

Groups of 8 rows, or 16 with 4:2:0, are encoded in place. Other
amounts go through an internal buffer of that height: 30 KB for 640 pixels of
width with 4:2:0.

### Sending a compressed image

```c
/* Sender. 0 instead of the flag gives the default frame. */
size_t capacity = limg_frame_max_size(compressed);
size_t length;
uint8_t *frame = malloc(capacity);
err = limg_frame_encode(compressed, LIMG_FRAME_HUFFMAN, frame, capacity, &length);

/* Receiver: the frame carries every parameter. */
limg_compressed_t *received;
limg_image_t *output = NULL;
err = limg_frame_decode(frame, length, NULL, &received);
if (err == LIMG_SUCCESS) {
    err = limg_decompress(received, &output);
    limg_free_compressed(received);
}
```

```text
frame   = [header, 26 bytes][payload][CRC-32 of the payload]
header  = [0xA7][version = 4][payload length][width][height][k, float32]
          [transform][color space][subsampling][flags][CRC-32 of the header]
payload = [custom tables, 0 or 128 bytes][Y blocks][Cb blocks][Cr blocks]
block   = [DC, int16 LE] then [zero run, uint8][AC, int16 LE]...; run 0 + value 0 ends it
          or, with LIMG_FRAME_HUFFMAN, the codes of a baseline .jpg without byte stuffing
```

Multi-byte header fields are big-endian. The CRC detects damage from accidents,
not tampering. On a serial link, read 26 bytes and call `limg_frame_info` to
learn how many follow.

`limg_frame_minimal_encode` writes version 3: `[0xA7][3][payload length][payload]`,
without parameters or checksum. Its receiver must know dimensions, transform,
`k`, tables, color space, subsampling, and flags beforehand.
`limg_frame_minimal_decode` reads versions 1 to 3. Versions 1 and 2 keep their original rounding. Version 3 frames
written by libimage 2.0.0 also decode, but pixels can differ slightly because
2.1.0 no longer rounds between the two inverse passes.

### Live video over LoRa

The `lora` module sends gray video through a radio that carries some 20 to 50 kbit/s.
It is not JPEG: it predicts each frame from the ones before, and only one frame in
many is complete. Between two ESP32-S3 boards it carried 128x128 at 10 frames per
second, with a mean of 40.5 dB at SF5 and 35.2 dB at SF7. The
[README of the module](src/lora/README.md) has the results.

```c
#include "libimage/lora.h"

/* sending board */
lora_codec_t *encoder = lora_open(NULL, 128, 128);
lora_sender_t *sender = lora_sender_new();
lora_rate_t rate;
lora_rate_start(&rate, 650, 650, 26);           /* bytes per frame, bytes waiting, least dB */

int n = lora_encode_rate(encoder, &rate, pixels, 0, lora_sender_queued(sender), out, sizeof(out), NULL);
lora_sender_write(sender, out, n);              /* 0: no room now, try again */

switch (lora_sender_next(sender, milliseconds, packet, &size)) {
    case LORA_SEND: /* send the packet */ break;
    case LORA_ASK:  /* send it, listen, then lora_sender_heard() or lora_sender_silence() */ break;
    default: break;
}

/* receiving board, for each packet */
int reply_size = lora_receiver_packet(receiver, packet, size, reply);      /* send it, if not 0 */
while ((n = lora_receiver_frame(receiver, frame, sizeof(frame))) > 0)
    if (lora_decode(decoder, frame, n, NULL) >= 0) show(lora_picture(decoder));
```

The module does not touch radios, clocks, or threads, so it works with any driver
and can be tested without one. [`include/libimage/lora.h`](include/libimage/lora.h)
describes every function. The radio driver, the camera, and the display are up to
your application.

| Part | Technique |
|---|---|
| Prediction | Motion in quarters of a pixel, one or four vectors, two references and their mean |
| Transform | 4x4 (that of H.264) or 8x8 DCT, chosen for each macroblock; 16x16 is optional |
| Coding | Adaptive binary range coder that mixes two estimates |
| Rate | One step per frame, from the bytes waiting for the radio, with a floor of quality |
| Link | Selective repeat, 16 packets per question, 2 bytes of header |

Both sides must use the same version and options, and be built with
`-ffp-contract=off` and without `-ffast-math`, as every build file here does. The
encoder needs about 95 KB of internal RAM for 128x128. The link has no encryption.

### Python

Python 3.10+ and NumPy are required. Run from the repository root after `make shared`:

```python
import numpy as np
from python.libimage_wrapper import LibImage

lib = LibImage()
image = np.random.default_rng(0).integers(0, 256, (64, 64, 3), dtype=np.uint8)
result = lib.process_image(image, width=64, height=64,
                           quality_factor=0.5, dct_method="silveira_j7")

print(result["recon_rgb"].shape)                # (64, 64, 3)

with open("out.jpg", "wb") as f:                # a standard .jpg file
    f.write(lib.encode_jpeg(image, quality=75, optimize=True))

frame = lib.encode_frame(image, dct_method="silveira_j7", huffman=True)
print(lib.decode_frame(frame).shape)            # (64, 64, 3)
```

Transform names are `loeffler`, `matrix`, `rdct`, `silveira_j3`, `silveira_j7`,
and `identity`. `encode_jpeg` and `encode_frame` take the options of the C API as
keywords, such as `coefficients`, `tables`, and `omit_app0`.

`libimage.lora`, inside `python/`, has the `Encoder` and the `Decoder` of the live
video. It takes and returns bytes, and does not need NumPy.

### ESP-IDF

Clone the repository into `components/libimage` and declare the dependency in
the component that uses it:

```cmake
idf_component_register(SRCS "main.c" REQUIRES libimage)
```

For PlatformIO, with Arduino or ESP-IDF, add the repository to `lib_deps`.

On ESP targets, large buffers are allocated in PSRAM, or in internal RAM on
boards without it. `dct_kernel_us` and `idct_kernel_us` report the time that
`limg_compress` and `limg_decompress` spend in the transforms.
See the [IC-JPEG prototype](https://github.com/gbriellma/IC-JPEG/tree/master/prototype)
for a complete ESP32-CAM and ESP32-S3 application.

**Measuring on a board.** [`test_apps/esp32_bench`](test_apps/esp32_bench) encodes
a 320x240 image with every transform and prints time, heap use, and whether the
file equals the one made on a PC:

```bash
cd test_apps/esp32_bench
pio run -e esp32 -t upload -t monitor           # or -e esp32s3
idf.py set-target esp32 flash monitor           # with ESP-IDF instead
```

GPIO 13 is high while encoding. Use it to trigger a power meter; the energy of a
frame is the supply voltage times the current integrated over those pulses,
divided by the 20 runs of each case.

### How it works

```text
RGB -> YCbCr -> 8x8 blocks -> DCT  -> quantization   -> zig-zag -> RLE
                                                                    |
RGB <- YCbCr <- 8x8 blocks <- IDCT <- dequantization <- zig-zag <---+
```

The rows of the approximate transforms are orthogonal but do not have unit
norm. As the papers propose, the forward correction is merged into the
quantization tables, which keeps the kernel free of multiplications.

### Conformance

`make check` runs every suite. `tests/test_literature.c` compares the code with
values taken from the publications:

| Check | Source |
|---|---|
| Forward transforms equal the published matrices | [1], [2], [3] eq. 1 and Table 1 |
| Error energy, MSE, coding gain, and efficiency | [3] Table 2 |
| Inverse transforms are correctly rounded | Definition of the inverse |
| Quantization tables and zig-zag order | [4] Tables K.1 and K.2, Figure A.6 |
| Partial blocks replicate the last column and line | [4] A.2.4 |
| RGB to YCbCr error below one level, 8-bit range | [5] |

For j=3, Table 2 of [3] prints a coding gain of 7.9207 dB, while its definition
gives 7.9204 dB. The test accepts that difference.

`make check-interop` needs libjpeg. It decodes 1,500 `.jpg` files with it and
checks that the exact transforms store the same levels as `limg_compress`, that
every transform reaches the quality its matrix allows, and that files with parts
left out still give the same pixels.

`make fuzz` feeds damaged data to every decoder under the sanitizers. GitHub
Actions runs all of this on each pull request, with gcc and clang, and builds
the ESP-IDF component for ESP32 and ESP32-S3.

### Differences from JPEG

The `.jpg` output is baseline ITU-T T.81, by default with the example Huffman
tables of Annex K. It has no progressive mode or restart markers. The rest of
this section applies to both formats unless noted.

- In the library's own payload, coefficients are run-length coded in whole
  bytes, without DC prediction, unless `LIMG_FRAME_HUFFMAN` is used.
- Quantization steps drop the fraction, while libjpeg rounds them. At the same
  quality, a step can differ by 1.
- Color conversion uses 8-bit fixed-point coefficients.
- `limg_decompress` upsamples chroma by repeating samples.

### Project structure

```text
include/libimage.h           Public API: includes every header of include/libimage/
src/core/                    Encoder, decoder, and options of the build
src/pixels/                  Pixel formats, color conversion, and subsampling
src/dct/                     One file per family of transforms
src/quant/, src/entropy/     Quantization, RLE, and Huffman coding
src/jfif/, src/frame/        .jpg output, frames, and COBS
src/lora/                    Live video over LoRa: codec and link
src/core/config.h, Kconfig   Parts that a build can leave out
tests/                       Conformance, .jpg, format, option, frame, LoRa, and Python tests; fuzzing
test_apps/esp32_bench/       Time, memory, and energy on an ESP32
python/                      ctypes bindings
example/                     One short program for each feature, and a BMP comparison tool
```

### References

1. C. Loeffler, A. Ligtenberg, and G. S. Moschytz, "Practical fast 1-D DCT
   algorithms with 11 multiplications," *ICASSP*, 1989, pp. 988–991.
   [doi:10.1109/ICASSP.1989.266596](https://doi.org/10.1109/ICASSP.1989.266596)
2. R. J. Cintra and F. M. Bayer, "A DCT approximation for image compression,"
   *IEEE Signal Processing Letters*, vol. 18, no. 10, 2011.
   [doi:10.1109/LSP.2011.2163394](https://doi.org/10.1109/LSP.2011.2163394),
   [arXiv:1402.6034](https://arxiv.org/abs/1402.6034)
3. T. L. T. da Silveira et al., "A class of low-complexity DCT-like transforms
   for image and video coding," *IEEE Transactions on Circuits and Systems for
   Video Technology*, vol. 32, no. 7, pp. 4364–4375, 2022.
   [doi:10.1109/TCSVT.2021.3134054](https://doi.org/10.1109/TCSVT.2021.3134054),
   [arXiv:2206.00122](https://arxiv.org/abs/2206.00122)
4. ITU-T Recommendation T.81 | ISO/IEC 10918-1, "Digital compression and coding
   of continuous-tone still images," 1992.
5. E. Hamilton, "JPEG File Interchange Format," version 1.02, 1992.

The library comes from [IC-JPEG](https://github.com/gbriellma/IC-JPEG), which
holds the experiments, the dataset, and the embedded prototype.

### License

[MIT](LICENSE).

---

## Português

`libimage` é uma pequena biblioteca C11 para compressão de imagens no estilo
JPEG, com DCTs intercambiáveis. O mesmo codec roda no computador e em um ESP32:
basta trocar a transformada para medir o efeito em qualidade, tamanho e tempo.

- Saída em `.jpg` padrão com qualquer uma das transformadas, uma faixa da imagem por vez.
- Cinco transformadas: duas DCTs exatas e três aproximações sem multiplicadores.
- Entrada direta da câmera: RGB888, RGB565, YUV 4:2:2 ou tons de cinza, com linhas espaçadas se preciso.
- [Vídeo ao vivo por LoRa](#vídeo-ao-vivo-por-lora): um codec para algumas centenas de bytes por quadro e um enlace que recupera pacotes perdidos.
- Completa por padrão, com opções para [retirar o que você não precisa](#retirar-partes).
- Nenhuma dependência além da biblioteca padrão do C.
- Interface Python via `ctypes` e componente ESP-IDF.
- Transformadas, tabelas e figuras de mérito [testadas contra os artigos originais](#conformidade).

> A `libimage` grava arquivos `.jpg`, mas não os lê. Ela também tem um formato
> próprio, mais simples, que precisa do decoder desta biblioteca e ocupa bem mais
> espaço. Veja [Dois formatos de saída](#dois-formatos-de-saída).

### Início rápido

Você precisa de GCC e GNU Make, em Linux ou WSL.

```bash
git clone https://github.com/gbriellma/libimage.git
cd libimage
make            # bin/libimage.a e bin/libimage.so
make check      # compila e executa todos os testes
```

O programa mínimo é o `app.c` da [seção em inglês](#quick-start), que grava
`out.jpg`. Só a qualidade é obrigatória: os campos que você não menciona valem
zero, e zero sempre significa o padrão completo. Para compilá-lo:

```bash
cc -Iinclude app.c bin/libimage.a -lm -o app && ./app
```

A pasta [`example`](example/README.md#português) tem um programa curto para cada
funcionalidade, dos formatos de pixel ao vídeo por LoRa; `make run-examples` roda todos.

Para testar todas as transformadas em seus próprios BMPs de 24 bits:

```bash
make examples
./bin/process_images 0.5 foto.bmp    # resultados em example/output_*/
```

### Escolha da transformada

| `dct_method` | Transformada | Aritmética | Custo por passada de 8 pontos |
|---|---|---|---|
| `LIMG_DCT_LOEFFLER` | DCT exata de Loeffler et al. [1] | `float` | 11 multiplicações, 29 adições |
| `LIMG_DCT_MATRIX` | DCT exata por produto matricial | `float` | 64 multiplicações, 56 adições |
| `LIMG_DCT_RDCT` | Aproximação de Cintra–Bayer [2] | `int32_t` | 22 adições |
| `LIMG_DCT_SILVEIRA_J3` | da Silveira et al., j=3 [3] | `int32_t` | 18 adições |
| `LIMG_DCT_SILVEIRA_J7` | da Silveira et al., j=7 [3] | `int32_t` | 22 adições, 8 duplicações |
| `LIMG_DCT_IDENTITY` | Nenhuma; também ignora a quantização | `int32_t` | Só para validação |

Os custos se referem à transformada direta. A inversa das aproximações também
escala a entrada por inteiros pequenos, feitos com adições, e divide uma única
vez no final.

Use Loeffler como padrão, Matrix como referência numérica e j=7 quando o alvo
não tiver multiplicador rápido ou FPU.

### Dois formatos de saída

| | `.jpg` | Formato próprio |
|---|---|---|
| Quem lê | Qualquer decoder JPEG | Só `limg_decompress` |
| Codificação de entropia | Predição do DC e Huffman | RLE em bytes inteiros; Huffman é opcional |
| Memória para codificar | Cerca de 4 KB, mais uma faixa se as linhas chegam aos poucos | 4 bytes por coeficiente |
| Transformada inversa | Sempre a DCT inversa exata | A inversa da transformada escolhida |

Média nas
[oito imagens do IC-JPEG](https://github.com/gbriellma/IC-JPEG/tree/master/experiments/imgs),
com 4:4:4 e `k = 0.5`. Os `.jpg` foram decodificados pela libjpeg-turbo:

| Transformada | PSNR do `.jpg` (dB) | Bits por pixel do `.jpg` | PSNR próprio (dB) | Bits por pixel próprio |
|---|---:|---:|---:|---:|
| Loeffler | 37,69 | 1,67 | 37,68 | 7,67 |
| Matrix | 37,69 | 1,67 | 37,68 | 7,67 |
| Silveira j=7 | 31,68 | 1,68 | 35,29 | 7,81 |
| RDCT | 31,13 | 1,72 | 34,67 | 7,95 |
| Silveira j=3 | 27,94 | 1,76 | 34,11 | 8,16 |

As aproximadas perdem qualidade no `.jpg` porque o leitor as inverte com a DCT
exata. A perda vem da própria aproximação e não some com `k` pequeno. Com
`LIMG_FRAME_HUFFMAN`, o formato próprio mantém seu PSNR com o tamanho de um `.jpg`.

### Retirar partes

Cada opção retira uma parte. Os ganhos são médias nas mesmas oito imagens, com
Loeffler, 4:2:0 e qualidade 75; o tempo foi medido em um PC.

| Opção | O que retira | Tamanho | Tempo |
|---|---|---:|---:|
| `.subsampling = LIMG_SUBSAMP_400` | A cor, que nem chega a ser calculada | −15% | −38% |
| `.coefficients = 15` | Detalhes finos: mantém 15 dos 64 coeficientes do bloco (36,4 → 30,4 dB) | −24% | −14% |
| `LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN` | Nada: uma segunda passada acha códigos melhores, com os mesmos pixels | −3% | +94% |
| `LIMG_FLAG_JPG_OMIT_APP0` | O segmento JFIF, que os decoders comuns dispensam | −18 bytes | igual |
| `LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES` | Tabelas-padrão que decoders de Motion JPEG já supõem | −432 bytes | igual |
| `LIMG_FLAG_JPG_OMIT_QUANT_TABLES` | Tabelas que o receptor precisa já ter | −138 bytes | igual |

As três opções `OMIT` pesam em imagens pequenas: juntas, retiram 11% de um arquivo
de 160x120. Envie as tabelas uma vez com `limg_jfif_write_tables` e, depois, só os
arquivos curtos. Para montar um `.jpg` completo, o receptor junta as tabelas, sem
os 2 últimos bytes, ao arquivo curto, sem os 2 primeiros.

Os frames têm opções próprias, passadas a `limg_frame_encode`:

| Opção | Efeito |
|---|---|
| `LIMG_FRAME_HUFFMAN` | 77% menor no mesmo teste, em tempo parecido |
| `LIMG_FRAME_NO_PAYLOAD_CRC` | 4 bytes a menos. Sem ele, dois terços dos erros de um bit passaram despercebidos em um teste; o enlace precisa detectar erros |
| `LIMG_FRAME_OMIT_TABLES` | 128 bytes a menos com tabelas próprias, que o receptor fornece |

A menor saída é `limg_frame_payload_encode` com `LIMG_FRAME_HUFFMAN`: sem
cabeçalho nenhum, para um receptor que conhece todos os parâmetros.

**Firmware menor.** Transformadas, leitura de frames antigos, otimização de
tabelas e medição de tempo podem ficar fora da compilação, com
`-DLIMG_ENABLE_RDCT=0` e opções semelhantes, listadas em
[`src/core/config.h`](src/core/config.h), ou pelo menuconfig, em *Component config →
libimage*. O que falta retorna `LIMG_ERROR_UNSUPPORTED`. Manter só a RDCT poupa
3 KB de flash no benchmark do ESP32. As funções que você nunca chama já são
descartadas pelo linker.

### Uso da API

O cabeçalho público é [`include/libimage.h`](include/libimage.h).

| Função | Finalidade |
|---|---|
| `limg_jfif_encode`, `limg_jfif_encode_buffer` | Imagem para `.jpg`, por callback ou em um buffer |
| `limg_stream_open`, `limg_stream_write_rows`, `limg_stream_close` | O mesmo, para uma imagem que chega aos poucos |
| `limg_compress` | Imagem para coeficientes quantizados |
| `limg_decompress` | Coeficientes para uma nova imagem alocada |
| `limg_decompress_into` | O mesmo, em um buffer seu, cuja capacidade é conferida |
| `limg_jfif_write_tables` | As tabelas de um `.jpg`, para enviar uma vez só |
| `limg_frame_encode`, `limg_frame_decode` | Coeficientes de e para um frame autodescritivo com CRC |
| `limg_frame_info` | Parâmetros e tamanho de um frame, a partir dos 26 primeiros bytes |
| `limg_frame_minimal_encode`, `limg_frame_minimal_decode` | Coeficientes de e para bytes, com cabeçalho mínimo (v3) |
| `limg_frame_payload_encode`, `limg_frame_payload_decode` | O mesmo, sem cabeçalho |
| `limg_frame_alloc_compressed` | Aloca a estrutura que o decode mínimo preenche |
| `limg_jfif_max_size`, `limg_frame_max_size`, `limg_decoded_size` | Tamanhos de buffer: limites máximos nas duas primeiras, valor exato na última |
| `limg_quality_to_factor`, `limg_standard_tables` | O `k` de uma qualidade e as tabelas do padrão JPEG |
| `limg_cobs_encode`, `limg_cobs_decode` | Byte stuffing para enlaces UART |
| `limg_free_image`, `limg_free_compressed` | Liberam o que a biblioteca alocou |

**Entrada.** `format` diz como os pixels estão guardados, e `stride`, quantos
bytes separam duas linhas, com 0 para linhas contíguas.

| `format` | Pixels |
|---|---|
| `LIMG_FORMAT_RGB888`, `LIMG_FORMAT_GRAY8` | 3 bytes ou 1 byte por pixel |
| `LIMG_FORMAT_RGB565`, `LIMG_FORMAT_RGB565_BE` | 2 bytes por pixel, com o byte baixo ou o alto primeiro; as câmeras do ESP32 enviam o alto |
| `LIMG_FORMAT_YUYV`, `LIMG_FORMAT_UYVY` | 4:2:2, faixa completa; dispensa a conversão de cor |

**Parâmetros**

- `quality`, de 1 a 100, segue a escala da libjpeg.
- `quality_factor`, chamado de `k`, define o mesmo diretamente quando `quality` é
  zero. Ele multiplica as tabelas de quantização: um `k` maior reduz o arquivo e a
  qualidade. Qualidade 50 é k = 1, e qualidade 75 é k = 0,5. A faixa válida é
  0 < k ≤ 32; os experimentos usam de 0,1 a 0,8. Um `.jpg` guarda passos de até
  255, limite que as tabelas atingem a partir de k = 2, aproximadamente.
- `tables` troca as tabelas-base pelas suas, com valores de 1 a 255. O `.jpg` e o
  frame as levam junto. Parta de `limg_standard_tables`.
- `coefficients` e as opções acima retiram partes.
- `LIMG_FLAG_KEEP_COEFFS` preserva os coeficientes anteriores à quantização.
- `LIMG_FLAG_SKIP_QUANTIZATION` ignora a quantização.

**Erros.** As funções do codec, do `.jpg` e dos frames retornam um
`limg_error_t`, descrito por `limg_error_string`. As de frame mínimo, de payload e
de COBS retornam o número de bytes, ou um valor negativo em caso de falha.

### Codificação por faixas

A imagem não precisa estar inteira na memória. Chame `limg_stream_write_rows` à
medida que as linhas chegam, em qualquer quantidade, como no
[exemplo em inglês](#encoding-in-strips). Grupos de 8 linhas, ou 16 com
4:2:0, são codificados sem cópia. Outras quantidades passam por um buffer interno
dessa altura: 30 KB para 640 pixels de largura com 4:2:0.

### Transmissão

Use `limg_frame_encode` e `limg_frame_decode`, como no
[exemplo em inglês](#sending-a-compressed-image), que também descreve o formato
dos bytes. O frame leva todos os parâmetros e dois CRC-32, que detectam erros
acidentais, não adulteração. Em um enlace serial, leia 26 bytes e chame
`limg_frame_info` para saber quantos ainda faltam.

`limg_frame_minimal_encode` grava a versão 3, sem parâmetros nem checksum: o
receptor precisa conhecer tudo antes. `limg_frame_minimal_decode` lê as versões 1 a 3. As
versões 1 e 2 mantêm o arredondamento original. Frames da versão 3 gravados pela
libimage 2.0.0 também são aceitos, mas os pixels podem mudar ligeiramente, porque
a 2.1.0 não arredonda mais entre as duas passadas da inversa.

### Vídeo ao vivo por LoRa

O módulo `lora` transmite vídeo em tons de cinza por um rádio que leva de 20 a
50 kbit/s. Não é JPEG: cada quadro é previsto a partir dos anteriores, e só um em
muitos vai completo. Entre duas placas ESP32-S3, levou 128x128 a 10 quadros por
segundo, com média de 40,5 dB em SF5 e 35,2 dB em SF7. O
[README do módulo](src/lora/README.md#português) traz os resultados.

O módulo não mexe em rádio, relógio nem threads: ele diz o que enviar e recebe o que
foi ouvido, então serve para qualquer driver e pode ser testado sem rádio. Há um
[exemplo e uma tabela das técnicas](#live-video-over-lora) na seção em inglês, e
[`include/libimage/lora.h`](include/libimage/lora.h) descreve cada função. O driver do
rádio, a câmera e a tela ficam por conta da sua aplicação.

Os dois lados precisam da mesma versão e das mesmas opções, compiladas com
`-ffp-contract=off` e sem `-ffast-math`, como fazem os arquivos de compilação deste
repositório. O encoder usa cerca de 95 KB de RAM interna para 128x128. O enlace não
tem criptografia.

### Python e ESP-IDF

- **Python 3.10+ com NumPy.** Rode `make shared` e, na raiz do repositório,
  importe `LibImage` de `python.libimage_wrapper`. As opções da API em C são
  parâmetros nomeados. Há um [exemplo completo](#python) na seção em inglês.
- **ESP-IDF.** Clone o repositório em `components/libimage` e declare
  `REQUIRES libimage` no componente que usa o codec. Em alvos ESP, os buffers
  grandes ficam na PSRAM, ou na RAM interna em placas sem ela.
- **Medição na placa.** O aplicativo
  [`test_apps/esp32_bench`](test_apps/esp32_bench) mede tempo e memória de cada
  transformada, e confere se o arquivo é igual ao do PC. O GPIO 13 fica em nível
  alto durante a codificação, para disparar um medidor de energia. Veja os
  [comandos](#esp-idf).

### Conformidade

`make check` executa todas as suítes. `tests/test_literature.c` compara o código
com valores retirados das publicações:

| Verificação | Fonte |
|---|---|
| Transformadas diretas iguais às matrizes publicadas | [1], [2], [3] eq. 1 e Tabela 1 |
| Energia do erro, MSE, ganho de codificação e eficiência | [3] Tabela 2 |
| Transformadas inversas corretamente arredondadas | Definição da inversa |
| Tabelas de quantização e ordem zig-zag | [4] Tabelas K.1 e K.2, Figura A.6 |
| Blocos parciais replicam a última coluna e linha | [4] A.2.4 |
| Erro de RGB para YCbCr abaixo de um nível, faixa de 8 bits | [5] |

Para j=3, a Tabela 2 de [3] traz ganho de codificação de 7,9207 dB, enquanto a
definição resulta em 7,9204 dB. O teste aceita essa diferença.

`make check-interop` precisa da libjpeg. Ele decodifica 1.500 arquivos `.jpg` com
ela e confere que as DCTs exatas gravam os mesmos níveis de `limg_compress`, que
cada transformada atinge a qualidade que sua matriz permite e que os arquivos com
partes retiradas dão os mesmos pixels.

`make fuzz` entrega dados danificados a todos os decoders, sob os sanitizers. O
GitHub Actions executa tudo isso em cada pull request, com gcc e clang, e compila
o componente ESP-IDF para ESP32 e ESP32-S3.

### Diferenças em relação ao JPEG

A saída `.jpg` é baseline, conforme a ITU-T T.81, por padrão com as tabelas de
Huffman de exemplo do Anexo K. Não há modo progressivo nem marcadores de restart.
O resto vale para os dois formatos, salvo indicação.

- No payload próprio, os coeficientes usam RLE em bytes inteiros, sem predição do
  DC, a menos que se use `LIMG_FRAME_HUFFMAN`.
- Os passos de quantização descartam a fração, enquanto a libjpeg arredonda. Na
  mesma qualidade, um passo pode diferir em 1.
- A conversão de cor usa coeficientes de ponto fixo de 8 bits.
- `limg_decompress` amplia a croma por repetição de amostras.

As [referências](#references) numeradas estão na seção em inglês. A biblioteca
nasceu no [IC-JPEG](https://github.com/gbriellma/IC-JPEG), que reúne os
experimentos, o dataset e o protótipo embarcado.

### Licença

[MIT](LICENSE).
