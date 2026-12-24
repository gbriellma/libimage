CC = gcc
CFLAGS = -Wall -Wextra -O2 -Iinclude -std=c11
override CPPFLAGS += -Iinclude -Isrc $(EXACT)
# The LoRa encoder and decoder must compute the same floats on every machine.
EXACT    = -ffp-contract=off

SRC_DIR = src
BIN_DIR = bin
BUILD_DIR = build
PIC_DIR   = $(BUILD_DIR)/pic

LIB_NAME    = libimage.a
SHARED_NAME = libimage.so
LIBRARY     = $(BIN_DIR)/$(LIB_NAME)
SHARED_LIB  = $(BIN_DIR)/$(SHARED_NAME)

LIB_SRCS = $(wildcard $(SRC_DIR)/*/*.c)
LIB_OBJS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(LIB_SRCS))
PIC_OBJS = $(patsubst $(SRC_DIR)/%.c,$(PIC_DIR)/%.o,$(LIB_SRCS))
HEADERS  = $(wildcard include/*.h include/*/*.h $(SRC_DIR)/*/*.h)

# Suites that only need the library: tests/test_NAME.c
SUITES   = validation literature jfif formats options frame_v4 lora
SUITE_BINS = $(SUITES:%=$(BIN_DIR)/test_%)
INTEROP_BIN = $(BIN_DIR)/test_libjpeg
BENCH    = test_apps/esp32_bench
REF_BIN  = $(BIN_DIR)/esp32_reference
ESP_SRC  = tests/test_no_psram.c
ESP_BIN  = $(BIN_DIR)/test_no_psram
RED_SRC  = tests/test_reduced_build.c
RED_BIN  = $(BIN_DIR)/test_reduced_build

# -- Build rules --------------------------------------------------------
all: $(LIBRARY) $(SHARED_LIB)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(PIC_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -fvisibility=hidden -c $< -o $@

$(LIBRARY): $(LIB_OBJS)
	@mkdir -p $(BIN_DIR)
	@rm -f $@	# ar would keep the objects of files that no longer exist
	ar rcs $@ $(LIB_OBJS)
	@echo "  Static library: $@"

$(SHARED_LIB): $(PIC_OBJS)
	@mkdir -p $(BIN_DIR)
	$(CC) -shared -o $@ $(PIC_OBJS) -lm
	@echo "  Shared library: $@"

shared: $(SHARED_LIB)

# The shared library for Windows, made on Linux or on Windows with MinGW-w64.
MINGW = x86_64-w64-mingw32-gcc
dll: $(LIB_SRCS) $(HEADERS)
	@mkdir -p $(BIN_DIR)
	$(MINGW) $(CPPFLAGS) $(CFLAGS) -DLIMG_BUILD_DLL -shared -static-libgcc -o $(BIN_DIR)/libimage.dll $(LIB_SRCS) -lm

# One program for each file: example/jpeg/to_file.c becomes bin/examples/jpeg/to_file.
EXAMPLES = $(patsubst example/%.c,$(BIN_DIR)/examples/%,$(wildcard $(addsuffix /*.c,$(addprefix example/,jpeg input codec frame lora))))

examples: $(EXAMPLES) $(BIN_DIR)/process_images

# They write their files in bin/examples.
run-examples: $(EXAMPLES)
	@set -e; cd $(BIN_DIR)/examples; for name in $(EXAMPLES:$(BIN_DIR)/examples/%=%); do echo "== $$name"; ./$$name; done

$(BIN_DIR)/examples/%: example/%.c example/common/picture.c example/common/picture.h $(LIBRARY)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $< example/common/picture.c $(LIBRARY) -lm -o $@

$(BIN_DIR)/process_images: $(wildcard example/process_images/*.c example/process_images/*.h) $(LIBRARY)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) $(LIBRARY) -lm -o $@

test: $(SUITE_BINS) $(ESP_BIN) $(RED_BIN) $(REF_BIN)

# Build and run every test; stops at the first failing suite.
check: test check-symbols check-reduced
	@set -e; for suite in $(SUITE_BINS) $(ESP_BIN); do echo "./$$suite"; ./$$suite; done
	./$(REF_BIN) --check

$(BIN_DIR)/test_%: tests/test_%.c $(LIBRARY)
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LIBRARY) -lm -o $@
	@echo "  Test compiled: $@"

# Everything optional off but one transform; the linker must drop the others.
REDUCED = $(foreach part,LOEFFLER MATRIX SILVEIRA IDENTITY LEGACY OPTIMAL_HUFFMAN PROFILING,-DLIMG_ENABLE_$(part)=0)
$(RED_BIN): $(RED_SRC) $(LIB_SRCS) $(HEADERS)
	@mkdir -p $(BIN_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(REDUCED) -ffunction-sections -fdata-sections $< $(LIB_SRCS) -Wl,--gc-sections -lm -o $@
	@echo "  Test compiled: $@"

check-reduced: $(RED_BIN)
	./$(RED_BIN)
	@! nm $(RED_BIN) | grep -E 'dct_(loeffler|matrix|silveira|identity)|legacy_2d|optimal_huffman| [Tt] lorai?_' || \
		{ echo "[FAIL] parts left out are still linked"; exit 1; }
	@echo "[ok] parts left out are not linked"

# Every global symbol must carry a library prefix, and the shared library must
# export only the public one, so that no other project can clash with it.
check-symbols: $(LIBRARY) $(SHARED_LIB)
	@! nm -g --defined-only $(LIBRARY) | awk 'NF == 3 && $$3 !~ /^(limgi?_|lorai?_|__odr_asan)/' | grep . || \
		{ echo "[FAIL] symbols without the prefix of the library"; exit 1; }
	@! nm -D --defined-only $(SHARED_LIB) | awk '$$3 !~ /^(limg_|lora_|__odr_asan)/' | grep . || \
		{ echo "[FAIL] internal symbols exported"; exit 1; }
	@echo "[ok] symbols are prefixed and only the public API is exported"

# Decodes the .jpg output with libjpeg, which must be installed.
check-interop: $(INTEROP_BIN)
	./$(INTEROP_BIN)

$(INTEROP_BIN): tests/test_libjpeg.c $(LIBRARY)
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LIBRARY) -ljpeg -lm -o $@

# Damaged input for the decoders, for FUZZ_SECONDS. `make fuzz SEED=n` repeats a run.
FUZZ_SECONDS = 20
FUZZ_FLAGS   = -g -O1 $(CPPFLAGS) -std=c11 -fsanitize=address,undefined -fno-sanitize-recover=all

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
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LIBRARY) -lm -o $@

# Compiles the library sources again, with the ESP code path enabled.
$(ESP_BIN): $(ESP_SRC) $(LIB_SRCS) $(HEADERS) $(wildcard tests/esp_stub/*.h tests/esp_stub/freertos/*.h)
	@mkdir -p $(BIN_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DESP_PLATFORM -Itests/esp_stub $< $(LIB_SRCS) -lm -o $@
	@echo "  Test compiled: $@"

clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR)

.PHONY: all dll clean test check check-symbols check-reduced check-interop fuzz fuzz-clang esp32-reference shared examples run-examples
