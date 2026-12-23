CC = gcc
CFLAGS = -Wall -Wextra -O2 -Iinclude -std=c11

SRC_DIR = src
BIN_DIR = bin
BUILD_DIR = build
PIC_DIR   = $(BUILD_DIR)/pic

LIB_NAME    = libimage.a
SHARED_NAME = libimage.so
LIBRARY     = $(BIN_DIR)/$(LIB_NAME)
SHARED_LIB  = $(BIN_DIR)/$(SHARED_NAME)

SRCS     = $(wildcard $(SRC_DIR)/*.c)
LIB_SRCS = $(filter-out $(SRC_DIR)/test_validation.c, $(SRCS))
LIB_OBJS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(LIB_SRCS))
PIC_OBJS = $(patsubst $(SRC_DIR)/%.c,$(PIC_DIR)/%.o,$(LIB_SRCS))

TEST_SRC = $(SRC_DIR)/test_validation.c
TEST_BIN = $(BIN_DIR)/test_validation
LIT_SRC  = tests/test_literature.c
LIT_BIN  = $(BIN_DIR)/test_literature
V4_SRC   = tests/test_frame_v4.c
V4_BIN   = $(BIN_DIR)/test_frame_v4
FMT_SRC  = tests/test_formats.c
FMT_BIN  = $(BIN_DIR)/test_formats
OPT_SRC  = tests/test_options.c
OPT_BIN  = $(BIN_DIR)/test_options
JFIF_SRC = tests/test_jfif.c
JFIF_BIN = $(BIN_DIR)/test_jfif
INTEROP_BIN = $(BIN_DIR)/test_libjpeg
BENCH    = test_apps/esp32_bench
REF_BIN  = $(BIN_DIR)/esp32_reference
ESP_SRC  = tests/test_no_psram.c
ESP_BIN  = $(BIN_DIR)/test_no_psram
RED_SRC  = tests/test_reduced_build.c
RED_BIN  = $(BIN_DIR)/test_reduced_build
HEADERS  = $(wildcard include/*.h $(SRC_DIR)/*.h)

# -- Build rules --------------------------------------------------------
all: $(LIBRARY) $(SHARED_LIB)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(PIC_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS)
	@mkdir -p $(PIC_DIR)
	$(CC) $(CFLAGS) -fPIC -fvisibility=hidden -c $< -o $@

$(LIBRARY): $(LIB_OBJS)
	@mkdir -p $(BIN_DIR)
	ar rcs $@ $(LIB_OBJS)
	@echo "  Static library: $@"

$(SHARED_LIB): $(PIC_OBJS)
	@mkdir -p $(BIN_DIR)
	$(CC) -shared -o $@ $(PIC_OBJS) -lm
	@echo "  Shared library: $@"

shared: $(SHARED_LIB)

examples: $(BIN_DIR)/example $(BIN_DIR)/process_images

$(BIN_DIR)/example: example/example.c $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@

$(BIN_DIR)/process_images: example/process_images.c $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@

test: $(TEST_BIN) $(LIT_BIN) $(JFIF_BIN) $(FMT_BIN) $(OPT_BIN) $(V4_BIN) $(ESP_BIN) $(RED_BIN) $(REF_BIN)

# Build and run every test; stops at the first failing suite.
check: test check-symbols check-reduced
	./$(TEST_BIN)
	./$(LIT_BIN)
	./$(JFIF_BIN)
	./$(FMT_BIN)
	./$(OPT_BIN)
	./$(V4_BIN)
	./$(ESP_BIN)
	./$(REF_BIN) --check

$(TEST_BIN): $(TEST_SRC) $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@
	@echo "  Test compiled: $@"

$(LIT_BIN): $(LIT_SRC) $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@
	@echo "  Test compiled: $@"

$(JFIF_BIN): $(JFIF_SRC) $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@
	@echo "  Test compiled: $@"

$(FMT_BIN): $(FMT_SRC) $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@
	@echo "  Test compiled: $@"

$(OPT_BIN): $(OPT_SRC) $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@
	@echo "  Test compiled: $@"

$(V4_BIN): $(V4_SRC) $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@
	@echo "  Test compiled: $@"

# Everything optional off but one transform; the linker must drop the others.
REDUCED = $(foreach part,LOEFFLER MATRIX SILVEIRA IDENTITY LEGACY OPTIMAL_HUFFMAN PROFILING,-DLIMG_ENABLE_$(part)=0)
$(RED_BIN): $(RED_SRC) $(LIB_SRCS) $(HEADERS)
	@mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) $(REDUCED) -ffunction-sections -fdata-sections $< $(LIB_SRCS) -Wl,--gc-sections -lm -o $@
	@echo "  Test compiled: $@"

check-reduced: $(RED_BIN)
	./$(RED_BIN)
	@! nm $(RED_BIN) | grep -E 'dct_(loeffler|matrix|silveira|identity)|legacy_2d|optimal_huffman' || \
		{ echo "[FAIL] parts left out are still linked"; exit 1; }
	@echo "[ok] parts left out are not linked"

# Every global symbol must carry a library prefix, and the shared library must
# export only the public one, so that no other project can clash with it.
check-symbols: $(LIBRARY) $(SHARED_LIB)
	@! nm -g --defined-only $(LIBRARY) | awk 'NF == 3 && $$3 !~ /^(limgi?_|__odr_asan)/' | grep . || \
		{ echo "[FAIL] symbols without the limg prefix"; exit 1; }
	@! nm -D --defined-only $(SHARED_LIB) | awk '$$3 !~ /^(limg_|__odr_asan)/' | grep . || \
		{ echo "[FAIL] internal symbols exported"; exit 1; }
	@echo "[ok] symbols are prefixed and only the public API is exported"

# Decodes the .jpg output with libjpeg, which must be installed.
check-interop: $(INTEROP_BIN)
	./$(INTEROP_BIN)

$(INTEROP_BIN): tests/test_libjpeg.c $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -ljpeg -lm -o $@

# Damaged input for the decoders, for FUZZ_SECONDS. `make fuzz SEED=n` repeats a run.
FUZZ_SECONDS = 20
FUZZ_FLAGS   = -g -O1 -Iinclude -Isrc -std=c11 -fsanitize=address,undefined -fno-sanitize-recover=all

fuzz: tests/fuzz.c $(LIB_SRCS) $(HEADERS)
	@mkdir -p $(BIN_DIR)
	$(CC) $(FUZZ_FLAGS) $< $(LIB_SRCS) -lm -o $(BIN_DIR)/fuzz
	./$(BIN_DIR)/fuzz $(FUZZ_SECONDS) $(SEED)

fuzz-clang: tests/fuzz.c $(LIB_SRCS) $(HEADERS)
	@mkdir -p $(BIN_DIR)
	clang $(FUZZ_FLAGS) -fsanitize=fuzzer -DFUZZ_WITH_LIBFUZZER $< $(LIB_SRCS) -lm -o $(BIN_DIR)/fuzz_clang
	./$(BIN_DIR)/fuzz_clang -max_total_time=$(FUZZ_SECONDS) -max_len=8192 -artifact_prefix=$(BIN_DIR)/

# Expected output of the ESP32 benchmark. Run after changing the encoder.
esp32-reference: $(REF_BIN)
	./$(REF_BIN) > $(BIN_DIR)/reference.h
	mv $(BIN_DIR)/reference.h $(BENCH)/main/reference.h

$(REF_BIN): $(BENCH)/reference.c $(wildcard $(BENCH)/main/*.h) $(LIBRARY)
	$(CC) $(CFLAGS) -Isrc $< $(LIBRARY) -lm -o $@

# Compiles the library sources again, with the ESP code path enabled.
$(ESP_BIN): $(ESP_SRC) $(LIB_SRCS) $(HEADERS) $(wildcard tests/esp_stub/*.h tests/esp_stub/freertos/*.h)
	@mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) -DESP_PLATFORM -Itests/esp_stub $< $(LIB_SRCS) -lm -o $@
	@echo "  Test compiled: $@"

clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR)

.PHONY: all clean test check check-symbols check-reduced check-interop fuzz fuzz-clang esp32-reference shared examples
