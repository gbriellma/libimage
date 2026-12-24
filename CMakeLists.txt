# CMakeLists.txt -- ESP-IDF component for libimage
#
# Single-variant build: int32 codec with float Loeffler/Matrix references.

set(LIBIMAGE_SRCS
    "src/core/decode.c"
    "src/core/encode.c"
    "src/core/util.c"
    "src/dct/dct_approx.c"
    "src/dct/dct_class.c"
    "src/dct/dct_identity.c"
    "src/dct/dct_loeffler.c"
    "src/dct/dct_matrix.c"
    "src/dct/kernels.c"
    "src/entropy/entropy.c"
    "src/entropy/huffman_payload.c"
    "src/entropy/zigzag_rle.c"
    "src/frame/cobs.c"
    "src/frame/frame.c"
    "src/frame/frame_v4.c"
    "src/jfif/jfif.c"
    "src/lora/codec.c"
    "src/lora/encoder.c"
    "src/lora/feed.c"
    "src/lora/link.c"
    "src/lora/loop_filter.c"
    "src/lora/predict.c"
    "src/lora/preset.c"
    "src/lora/quantize.c"
    "src/lora/range_coder.c"
    "src/lora/rate.c"
    "src/lora/reconstruct.c"
    "src/lora/search.c"
    "src/lora/squares_s3.c"
    "src/lora/syntax.c"
    "src/lora/tables.c"
    "src/lora/transform.c"
    "src/pixels/colorspace.c"
    "src/pixels/read.c"
    "src/pixels/write.c"
    "src/quant/quantization.c"
)

idf_component_register(
    SRCS ${LIBIMAGE_SRCS}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES heap esp_timer
)

# Options that menuconfig turned off (see Kconfig and src/core/config.h)
foreach(option LOEFFLER MATRIX RDCT SILVEIRA IDENTITY LEGACY OPTIMAL_HUFFMAN PROFILING)
    if(NOT CONFIG_LIMG_ENABLE_${option})
        target_compile_definitions(${COMPONENT_LIB} PRIVATE LIMG_ENABLE_${option}=0)
    endif()
endforeach()

# Boards and computers must compute the same floats in the LoRa codec. It is always
# built for speed; the compiler of ESP-IDF 4 crashes on it with if-conversion.
target_compile_options(${COMPONENT_LIB} PRIVATE -ffp-contract=off)
set(LIBIMAGE_LORA ${LIBIMAGE_SRCS})
list(FILTER LIBIMAGE_LORA INCLUDE REGEX "^src/lora/")
set_source_files_properties(${LIBIMAGE_LORA} PROPERTIES
    COMPILE_OPTIONS "-O2;-fno-if-conversion;-fno-if-conversion2")

target_link_libraries(${COMPONENT_LIB} PUBLIC m)
