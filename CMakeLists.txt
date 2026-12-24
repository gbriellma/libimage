# CMakeLists.txt -- ESP-IDF component for libimage JPEG codec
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

target_link_libraries(${COMPONENT_LIB} PUBLIC m)
