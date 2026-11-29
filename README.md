# libimage

A libimage é uma biblioteca em C11 para experimentar transformadas de compressão de imagens. Ela começou no IC-JPEG, onde usei o mesmo codec no computador e em um protótipo com ESP32. A ideia é poder trocar a DCT e estudar o efeito na imagem reconstruída e no tamanho do payload.

A entrada é um buffer RGB de 8 bits por canal ou uma imagem em tons de cinza. A biblioteca trabalha com blocos 8×8. Em RGB, converte para YCbCr e aceita subamostragem 4:4:4, 4:2:2 ou 4:2:0. Depois da transformada e da quantização, os coeficientes podem ser serializados em zig-zag com RLE. O formato é próprio, inspirado em JPEG, e precisa do decoder da biblioteca.

## Compilar e rodar

Em Linux ou WSL, com GCC e GNU Make:

```sh
make
make test examples
./bin/test_validation
./bin/example
```

`make` gera a biblioteca estática `bin/libimage.a` e a compartilhada `bin/libimage.so`. O primeiro exemplo usa uma imagem gerada em memória. Para experimentar com um BMP RGB de 24 bits:

```sh
./bin/process_images 0.5 foto.bmp
```

O programa roda as transformadas sobre a mesma entrada e grava as reconstruções e as métricas em `example/output_*/`.

## Usar em C

A interface pública está em [`include/jpeg_codec.h`](include/jpeg_codec.h). Para ligar um programa à biblioteca estática, use `cc -Iinclude app.c bin/libimage.a -lm -o app`.

```c
#include <stddef.h>
#include "jpeg_codec.h"

int main(void)
{
    uint8_t pixels[64] = {0};
    jpeg_image_t input = {
        .width = 8,
        .height = 8,
        .colorspace = JPEG_COLORSPACE_GRAYSCALE,
        .data = pixels,
    };
    jpeg_params_t params = {
        .quality_factor = 0.5f,
        .dct_method = JPEG_DCT_SILVEIRA_J7,
        .subsampling = JPEG_SUBSAMP_444,
    };
    jpeg_compressed_t *compressed = NULL;
    jpeg_image_t *output = NULL;

    jpeg_error_t err = jpeg_compress(&input, &params, &compressed);
    if (err == JPEG_SUCCESS)
        err = jpeg_decompress(compressed, &output);

    /* Em caso de sucesso, output->data contém os pixels reconstruídos. */
    jpeg_free_image(output);
    jpeg_free_compressed(compressed);
    return err == JPEG_SUCCESS ? 0 : 1;
}
```

Para transportar o resultado, use `jpeg_frame_encode` e `jpeg_frame_decode`. O frame carrega a versão, o tamanho e o payload. Dimensões, método, fator de quantização, espaço de cor, subamostragem e flags são combinados à parte entre encoder e decoder.

## Transformadas

| Método | Implementação |
| --- | --- |
| Matrix | DCT matricial em ponto flutuante, usada como referência |
| Loeffler | DCT fatorada em ponto flutuante |
| RDCT | Aproximação inteira de Cintra e Bayer |
| Silveira j=3 e j=7 | Aproximações inteiras da família de Silveira et al. |
| Identity | Caminho de teste sem transformada nem quantização |

O parâmetro `quality_factor`, chamado de `k` nos exemplos, multiplica as tabelas-base de quantização. Em geral, um `k` maior gera mais zeros nos coeficientes e perde mais detalhe. Para comparar as DCTs, mantenha a mesma imagem, o mesmo `k` e a mesma subamostragem.

## Python e ESP-IDF

- **Python.** Compile com `make shared` e instale o NumPy. A partir da raiz, importe `LibImage` com `from python.libimage_wrapper import LibImage`. O wrapper carrega a biblioteca via `ctypes`. Veja o uso em [`python/libimage_wrapper.py`](python/libimage_wrapper.py).
- **ESP-IDF.** Coloque este repositório em `components/libimage` e declare `libimage` em `REQUIRES` no componente que usa o codec.

[Licença MIT](LICENSE)
