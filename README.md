# libimage

[![C11](https://img.shields.io/badge/C-C11-blue.svg)](https://en.cppreference.com/w/c/11)
[![Python 3.10+](https://img.shields.io/badge/Python-3.10%2B-blue.svg)](https://www.python.org/downloads/)
[![ESP-IDF 5.x](https://img.shields.io/badge/ESP--IDF-5.x-red.svg)](https://docs.espressif.com/projects/esp-idf/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

[English](#english) | [Português](#português)

## English

`libimage` is a small C11 library for JPEG-like image compression with
interchangeable DCTs. The same codec runs on a computer and on an ESP32, so you
can swap the transform and measure its effect on quality, size, and time.

- Five transforms: two exact DCTs and three multiplier-free approximations.
- RGB and grayscale input, with 4:4:4, 4:2:2, and 4:2:0 chroma subsampling.
- No dependencies beyond the C standard library.
- Python bindings through `ctypes`, and an ESP-IDF component.
- Transforms, tables, and figures of merit [tested against the original papers](#conformance).

> `libimage` does not read or write `.jpg` files. The payload uses its own
> format and needs this library's decoder. See [Differences from JPEG](#differences-from-jpeg).

### Quick start

You need GCC and GNU Make on Linux or WSL.

```bash
git clone https://github.com/gbriellma/libimage.git
cd libimage
make            # bin/libimage.a and bin/libimage.so
make check      # build and run every test
```

Save this as `app.c`:

```c
#include <stdio.h>
#include "jpeg_codec.h"

int main(void)
{
    uint8_t pixels[16 * 16 * 3] = {0};
    jpeg_image_t input = {
        .width = 16,
        .height = 16,
        .colorspace = JPEG_COLORSPACE_RGB,
        .data = pixels,
    };
    jpeg_params_t params = {
        .quality_factor = 0.5f,
        .dct_method = JPEG_DCT_SILVEIRA_J7,
        .subsampling = JPEG_SUBSAMP_420,
    };
    jpeg_compressed_t *compressed = NULL;
    jpeg_image_t *output = NULL;

    jpeg_error_t err = jpeg_compress(&input, &params, &compressed);
    if (err == JPEG_SUCCESS)
        err = jpeg_decompress(compressed, &output);
    printf("%s\n", jpeg_error_string(err));

    jpeg_free_image(output);
    jpeg_free_compressed(compressed);
    return err == JPEG_SUCCESS ? 0 : 1;
}
```

```bash
cc -Iinclude app.c bin/libimage.a -lm -o app && ./app
```

To try every transform on your own 24-bit BMP files:

```bash
make examples
./bin/process_images 0.5 photo.bmp    # results in example/output_*/
```

### Choosing a transform

| `dct_method` | Transform | Arithmetic | Cost per 8-point pass |
|---|---|---|---|
| `JPEG_DCT_LOEFFLER` | Exact DCT, Loeffler et al. [1] | `float` | 11 multiplications, 29 additions |
| `JPEG_DCT_MATRIX` | Exact DCT by matrix product | `float` | 64 multiplications, 56 additions |
| `JPEG_DCT_RDCT` | Cintra–Bayer approximation [2] | `int32_t` | 22 additions |
| `JPEG_DCT_SILVEIRA_J3` | da Silveira et al., j=3 [3] | `int32_t` | 18 additions |
| `JPEG_DCT_SILVEIRA_J7` | da Silveira et al., j=7 [3] | `int32_t` | 22 additions, 8 doublings |
| `JPEG_DCT_IDENTITY` | None; also skips quantization | `int32_t` | For validation only |

Costs refer to the forward transform. The inverse of an approximation also
scales its input by small integers, built from additions, and divides once at
the end.

Use Loeffler as the default, Matrix as the numeric reference, and j=7 when the
target has no fast multiplier or FPU. Average over the
[eight IC-JPEG images](https://github.com/gbriellma/IC-JPEG/tree/master/experiments/imgs),
with 4:4:4 and `k = 0.5`:

| Transform | PSNR (dB) | Bits per pixel |
|---|---:|---:|
| Loeffler | 37.68 | 7.67 |
| Matrix | 37.68 | 7.67 |
| Silveira j=7 | 35.29 | 7.81 |
| RDCT | 34.67 | 7.95 |
| Silveira j=3 | 34.11 | 8.16 |

### API

The public header is [`include/jpeg_codec.h`](include/jpeg_codec.h).

| Function | Purpose |
|---|---|
| `jpeg_compress` | Image to quantized coefficients |
| `jpeg_decompress` | Coefficients to a newly allocated image |
| `jpeg_decompress_into` | Same, into a buffer you own |
| `jpeg_frame_encode`, `jpeg_frame_decode` | Coefficients to and from bytes, with a header |
| `jpeg_frame_payload_encode`, `jpeg_frame_payload_decode` | Same, without the header |
| `jpeg_frame_alloc_compressed` | Allocates the structure that a decode fills in |
| `jpeg_cobs_encode`, `jpeg_cobs_decode` | Byte stuffing for UART links |
| `jpeg_free_image`, `jpeg_free_compressed` | Release what the library allocated |

**Parameters**

- `quality_factor`, called `k`, multiplies the JPEG base quantization tables.
  A larger `k` gives a smaller payload and lower quality. The valid range is
  0 < k ≤ 32; the experiments use 0.1 to 0.8.
- `JPEG_FLAG_KEEP_COEFFS` keeps the coefficients from before quantization.
- `JPEG_FLAG_SKIP_QUANTIZATION` bypasses quantization.

**Errors.** Codec functions return a `jpeg_error_t`, which `jpeg_error_string`
describes. Frame and COBS functions return the number of bytes, or a negative
value on failure.

### Sending a compressed image

```c
/* Sender: a block takes at most 191 bytes. */
int32_t capacity = JPEG_FRAME_HEADER_SIZE +
    191 * (compressed->num_blocks_y + 2 * compressed->num_blocks_chroma);
uint8_t *frame = malloc(capacity);
int32_t length = jpeg_frame_encode(compressed, frame, capacity);

/* Receiver: the frame does not carry the image parameters. */
jpeg_compressed_t *received = jpeg_frame_alloc_compressed(
    16, 16, JPEG_SUBSAMP_420, JPEG_COLORSPACE_RGB);
received->quality_factor = 0.5f;
received->dct_method = JPEG_DCT_SILVEIRA_J7;
if (jpeg_frame_decode(frame, length, received) == length)
    err = jpeg_decompress(received, &output);
```

```text
frame   = [0xA7][version = 3][payload length, uint32 BE][payload]
payload = [Y blocks][Cb blocks][Cr blocks]
block   = [DC, int16 LE] then [zero run, uint8][AC, int16 LE]...; run 0 + value 0 ends it
```

Sender and receiver must agree on dimensions, transform, `k`, color space,
subsampling, and flags. The frame has no checksum, so add one on unreliable
links. Frames of versions 1 and 2 are still decoded, with their original
rounding. Version 3 frames written by libimage 2.0.0 also decode, but pixels can
differ slightly because 2.1.0 no longer rounds between the two inverse passes.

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
print(len(lib.frame_encode_to_bytes(result)))   # frame size in bytes
```

Transform names are `loeffler`, `matrix`, `rdct`, `silveira_j3`, `silveira_j7`,
and `identity`.

### ESP-IDF

Clone the repository into `components/libimage` and declare the dependency in
the component that uses it:

```cmake
idf_component_register(SRCS "main.c" REQUIRES libimage)
```

On ESP targets, image buffers are allocated in PSRAM, and
`dct_kernel_us` and `idct_kernel_us` report the time spent in the transforms.
See the [IC-JPEG prototype](https://github.com/gbriellma/IC-JPEG/tree/master/prototype)
for a complete ESP32-CAM and ESP32-S3 application.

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

`make check` runs two suites. `src/test_validation.c` covers the API, and
`tests/test_literature.c` compares the code with values taken from the
publications:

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

### Differences from JPEG

- Coefficients are run-length coded in whole bytes. There is no Huffman coding
  and no DC prediction, so payloads are larger than those of a `.jpg`.
- `k` scales the quantization tables directly and drops the fraction. It is not
  the 1–100 quality setting of other encoders.
- Color conversion uses 8-bit fixed-point coefficients.
- Chroma is upsampled by repeating samples.

### Project structure

```text
include/jpeg_codec.h         Public API
include/internal.h           Internal declarations, not a stable interface
src/                         Codec, transforms, quantization, RLE, and frames
tests/test_literature.c      Conformance to the publications
python/libimage_wrapper.py   ctypes bindings
example/                     Usage example and BMP comparison tool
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

- Cinco transformadas: duas DCTs exatas e três aproximações sem multiplicadores.
- Entrada RGB ou em tons de cinza, com subamostragem de croma 4:4:4, 4:2:2 e 4:2:0.
- Nenhuma dependência além da biblioteca padrão do C.
- Interface Python via `ctypes` e componente ESP-IDF.
- Transformadas, tabelas e figuras de mérito [testadas contra os artigos originais](#conformidade).

> A `libimage` não lê nem grava arquivos `.jpg`. O payload tem formato próprio e
> precisa do decoder desta biblioteca. Veja [Diferenças em relação ao JPEG](#diferenças-em-relação-ao-jpeg).

### Início rápido

Você precisa de GCC e GNU Make, em Linux ou WSL.

```bash
git clone https://github.com/gbriellma/libimage.git
cd libimage
make            # bin/libimage.a e bin/libimage.so
make check      # compila e executa todos os testes
```

O programa mínimo é o `app.c` da [seção em inglês](#quick-start). Para compilá-lo:

```bash
cc -Iinclude app.c bin/libimage.a -lm -o app && ./app
```

Para testar todas as transformadas em seus próprios BMPs de 24 bits:

```bash
make examples
./bin/process_images 0.5 foto.bmp    # resultados em example/output_*/
```

### Escolha da transformada

| `dct_method` | Transformada | Aritmética | Custo por passada de 8 pontos |
|---|---|---|---|
| `JPEG_DCT_LOEFFLER` | DCT exata de Loeffler et al. [1] | `float` | 11 multiplicações, 29 adições |
| `JPEG_DCT_MATRIX` | DCT exata por produto matricial | `float` | 64 multiplicações, 56 adições |
| `JPEG_DCT_RDCT` | Aproximação de Cintra–Bayer [2] | `int32_t` | 22 adições |
| `JPEG_DCT_SILVEIRA_J3` | da Silveira et al., j=3 [3] | `int32_t` | 18 adições |
| `JPEG_DCT_SILVEIRA_J7` | da Silveira et al., j=7 [3] | `int32_t` | 22 adições, 8 duplicações |
| `JPEG_DCT_IDENTITY` | Nenhuma; também ignora a quantização | `int32_t` | Só para validação |

Os custos se referem à transformada direta. A inversa das aproximações também
escala a entrada por inteiros pequenos, feitos com adições, e divide uma única
vez no final.

Use Loeffler como padrão, Matrix como referência numérica e j=7 quando o alvo
não tiver multiplicador rápido ou FPU. Média nas
[oito imagens do IC-JPEG](https://github.com/gbriellma/IC-JPEG/tree/master/experiments/imgs),
com 4:4:4 e `k = 0.5`:

| Transformada | PSNR (dB) | Bits por pixel |
|---|---:|---:|
| Loeffler | 37,68 | 7,67 |
| Matrix | 37,68 | 7,67 |
| Silveira j=7 | 35,29 | 7,81 |
| RDCT | 34,67 | 7,95 |
| Silveira j=3 | 34,11 | 8,16 |

### Uso da API

O cabeçalho público é [`include/jpeg_codec.h`](include/jpeg_codec.h).

| Função | Finalidade |
|---|---|
| `jpeg_compress` | Imagem para coeficientes quantizados |
| `jpeg_decompress` | Coeficientes para uma nova imagem alocada |
| `jpeg_decompress_into` | O mesmo, em um buffer seu |
| `jpeg_frame_encode`, `jpeg_frame_decode` | Coeficientes de e para bytes, com cabeçalho |
| `jpeg_frame_payload_encode`, `jpeg_frame_payload_decode` | O mesmo, sem cabeçalho |
| `jpeg_frame_alloc_compressed` | Aloca a estrutura que o decode preenche |
| `jpeg_cobs_encode`, `jpeg_cobs_decode` | Byte stuffing para enlaces UART |
| `jpeg_free_image`, `jpeg_free_compressed` | Liberam o que a biblioteca alocou |

**Parâmetros**

- `quality_factor`, chamado de `k`, multiplica as tabelas-base de quantização do
  JPEG. Um `k` maior reduz o payload e a qualidade. A faixa válida é 0 < k ≤ 32;
  os experimentos usam de 0,1 a 0,8.
- `JPEG_FLAG_KEEP_COEFFS` preserva os coeficientes anteriores à quantização.
- `JPEG_FLAG_SKIP_QUANTIZATION` ignora a quantização.

**Erros.** As funções do codec retornam um `jpeg_error_t`, descrito por
`jpeg_error_string`. As funções de frame e COBS retornam o número de bytes, ou
um valor negativo em caso de falha.

### Transmissão

Use `jpeg_frame_encode` e `jpeg_frame_decode`, como no
[exemplo em inglês](#sending-a-compressed-image), que também descreve o formato
dos bytes. Encoder e decoder precisam combinar dimensões, transformada, `k`,
espaço de cor, subamostragem e flags. O frame não tem checksum: acrescente um em
enlaces não confiáveis. Frames das versões 1 e 2 continuam sendo decodificados,
com o arredondamento original. Frames da versão 3 gravados pela libimage 2.0.0
também são aceitos, mas os pixels podem mudar ligeiramente, porque a 2.1.0 não
arredonda mais entre as duas passadas da inversa.

### Python e ESP-IDF

- **Python 3.10+ com NumPy.** Rode `make shared` e, na raiz do repositório,
  importe `LibImage` de `python.libimage_wrapper`. Há um
  [exemplo completo](#python) na seção em inglês.
- **ESP-IDF.** Clone o repositório em `components/libimage` e declare
  `REQUIRES libimage` no componente que usa o codec. Em alvos ESP, os buffers de
  imagem ficam na PSRAM, e `dct_kernel_us` e `idct_kernel_us` informam o tempo
  gasto nas transformadas.

### Conformidade

`make check` executa duas suítes. `src/test_validation.c` cobre a API, e
`tests/test_literature.c` compara o código com valores retirados das publicações:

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

### Diferenças em relação ao JPEG

- Os coeficientes usam RLE em bytes inteiros. Não há código de Huffman nem
  predição do DC, então o payload é maior que o de um `.jpg`.
- `k` escala diretamente as tabelas de quantização e descarta a fração. Não é a
  qualidade de 1 a 100 de outros encoders.
- A conversão de cor usa coeficientes de ponto fixo de 8 bits.
- A croma é ampliada por repetição de amostras.

As [referências](#references) numeradas estão na seção em inglês. A biblioteca
nasceu no [IC-JPEG](https://github.com/gbriellma/IC-JPEG), que reúne os
experimentos, o dataset e o protótipo embarcado.

### Licença

[MIT](LICENSE).
