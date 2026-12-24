/* bmp.c - Reads and writes 24-bit BMP files */

#include "bmp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* BMP file structures */
#pragma pack(push, 1)
typedef struct {
    uint16_t type;
    uint32_t size;
    uint16_t reserved1;
    uint16_t reserved2;
    uint32_t offset;
} BMPHeader;

typedef struct {
    uint32_t size;
    int32_t width;
    int32_t height;
    uint16_t planes;
    uint16_t bits;
    uint32_t compression;
    uint32_t imagesize;
    int32_t xresolution;
    int32_t yresolution;
    uint32_t ncolours;
    uint32_t importantcolours;
} BMPInfoHeader;
#pragma pack(pop)

/* Load BMP image */
limg_image_t* load_bmp(const char *filename) {
    FILE *file = fopen(filename, "rb");
    if (!file) {
        fprintf(stderr, "ERROR: Cannot open %s\n", filename);
        return NULL;
    }
    
    BMPHeader header;
    if (fread(&header, sizeof(BMPHeader), 1, file) != 1 || header.type != 0x4D42) {
        fprintf(stderr, "ERROR: Invalid BMP file\n");
        fclose(file);
        return NULL;
    }
    
    BMPInfoHeader info;
    if (fread(&info, sizeof(BMPInfoHeader), 1, file) != 1 || info.bits != 24 ||
        info.compression != 0 || info.width <= 0 || info.height == 0 ||
        info.height == INT32_MIN || info.width > (INT32_MAX - 3) / 3) {
        fprintf(stderr, "ERROR: Only 24-bit BMP supported\n");
        fclose(file);
        return NULL;
    }
    
    printf("  Image: %dx%d, %d bits\n", info.width, info.height, info.bits);
    
    limg_image_t *image = malloc(sizeof(limg_image_t));
    if (!image) {
        fclose(file);
        return NULL;
    }
    
    image->width = info.width;
    image->height = info.height < 0 ? -info.height : info.height;
    image->format = LIMG_FORMAT_RGB888;
    if ((size_t)image->height > SIZE_MAX / ((size_t)image->width * 3u)) {
        free(image);
        fclose(file);
        return NULL;
    }
    image->data = malloc((size_t)image->width * image->height * 3u);
    
    if (!image->data) {
        free(image);
        fclose(file);
        return NULL;
    }
    
    fseek(file, header.offset, SEEK_SET);
    
    int row_size = ((info.width * 3 + 3) / 4) * 4;
    uint8_t *row_buffer = malloc(row_size);
    
    if (!row_buffer) {
        limg_free_image(image);
        fclose(file);
        return NULL;
    }
    for (int row = 0; row < image->height; ++row) {
        int y = info.height < 0 ? row : image->height - row - 1;
        if (fread(row_buffer, 1, row_size, file) != (size_t)row_size) {
            fprintf(stderr, "ERROR: Failed to read image data\n");
            free(row_buffer);
            free(image->data);
            free(image);
            fclose(file);
            return NULL;
        }
        
        for (int x = 0; x < info.width; x++) {
            int src = x * 3;
            size_t dst = ((size_t)y * info.width + x) * 3;
            image->data[dst + 0] = row_buffer[src + 2];  /* R */
            image->data[dst + 1] = row_buffer[src + 1];  /* G */
            image->data[dst + 2] = row_buffer[src + 0];  /* B */
        }
    }
    
    free(row_buffer);
    fclose(file);
    return image;
}

/* Save BMP image */
int save_bmp(const char *filename, const limg_image_t *image) {
    FILE *file = fopen(filename, "wb");
    if (!file) return -1;
    
    int row_size = ((image->width * 3 + 3) / 4) * 4;
    int image_size = row_size * image->height;
    
    BMPHeader header = {0};
    header.type = 0x4D42;
    header.size = sizeof(BMPHeader) + sizeof(BMPInfoHeader) + image_size;
    header.offset = sizeof(BMPHeader) + sizeof(BMPInfoHeader);
    fwrite(&header, sizeof(BMPHeader), 1, file);
    
    BMPInfoHeader info = {0};
    info.size = sizeof(BMPInfoHeader);
    info.width = image->width;
    info.height = image->height;
    info.planes = 1;
    info.bits = 24;
    info.compression = 0;
    info.imagesize = image_size;
    fwrite(&info, sizeof(BMPInfoHeader), 1, file);
    
    uint8_t *row_buffer = calloc(row_size, 1);
    
    for (int y = image->height - 1; y >= 0; y--) {
        for (int x = 0; x < image->width; x++) {
            int src = (y * image->width + x) * 3;
            int dst = x * 3;
            row_buffer[dst + 0] = image->data[src + 2];  /* B */
            row_buffer[dst + 1] = image->data[src + 1];  /* G */
            row_buffer[dst + 2] = image->data[src + 0];  /* R */
        }
        fwrite(row_buffer, 1, row_size, file);
    }
    
    free(row_buffer);
    fclose(file);
    return 0;
}
