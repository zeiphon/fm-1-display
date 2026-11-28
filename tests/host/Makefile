# Host tests for the fm1mirror pipeline. `make` builds with ASan and UBSan
# and runs them; pictures land in out/ (PPM, and PNG when Pillow is there).

MIRROR := ../../src/patternflow/features/fm1mirror/mirror
CXXFLAGS ?= -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS ?= -std=c11 -O1 -g -Wall -fsanitize=address,undefined -fno-omit-frame-pointer
BUILD := build

.PHONY: run clean
run: $(BUILD)/test
	@mkdir -p out
	./$(BUILD)/test
	@python3 -c "import PIL" 2>/dev/null && python3 ppm_to_png.py out || true

$(BUILD)/test: test_main.cpp sim_fm1.h $(wildcard $(MIRROR)/*.h) $(BUILD)/screen_mirror.o
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(MIRROR) -I. test_main.cpp $(BUILD)/screen_mirror.o -o $@ -lm

$(BUILD)/screen_mirror.o: third_party/screen_mirror/screen_mirror.c third_party/screen_mirror/screen_mirror.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) out
