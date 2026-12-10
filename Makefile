# atari800-hw-sim - pin-level simulator of the modular Atari 800 computer.
#
#   make            build ./atari800-hw-sim
#   make clean

CC      ?= cc
OPT     ?= -O3 -flto -DNDEBUG
BACKEND ?= SOKOL_VULKAN
CFLAGS  := $(OPT) -g -Wall -Wextra -Wno-unused-parameter -Isrc -Ichips -Iroms -Ithird_party -D$(BACKEND)

SIM_SRC = src/net_sim.c src/ic_models.c src/atari800.c src/atari800_board_data.c \
          src/antic.c src/gtia.c src/pokey.c src/pia6520.c \
          src/cartridge.c src/sio_disk.c src/drive810.c src/drive810_board.c src/fd1771.c src/riot6532.c src/png_out.c src/chips_impl.c \
          src/fujinet.c src/tnfs.c src/fn_netio.c \
          roms/altirraos_800.c roms/altirra_basic.c roms/drive810_fw.c roms/fujinet_autorun.c
APP_SRC = src/main.c src/ui.c src/inspector.c src/hexedit.c src/diskview.c src/file_browser.c src/chipstate.c src/tv.c

EXE =
ifeq ($(OS),Windows_NT)
  ifeq ($(origin CC),default)
    CC = gcc
  endif
  EXE = .exe
  SOKOL_FLAGS = -Wno-unused-but-set-variable -Wno-sign-compare -Wno-unused-variable \
                -Wno-cast-function-type -Wno-unknown-pragmas
  LIBS = -static -lkernel32 -luser32 -lgdi32 -lshell32 -lopengl32 -lws2_32 -lm
else ifeq ($(shell uname -s),Darwin)
  SOKOL_FLAGS = -x objective-c -Wno-deprecated-declarations -Wno-unused-but-set-variable \
                -Wno-sign-compare -Wno-unused-variable
  LIBS = -framework Cocoa -framework QuartzCore -framework OpenGL -framework AudioToolbox
else
  SOKOL_FLAGS = -Wno-unused-but-set-variable -Wno-sign-compare -Wno-unused-variable
  ifeq ($(BACKEND),SOKOL_VULKAN)
    LIBS = -lX11 -lXi -lXcursor -lvulkan -lasound -ldl -lpthread -lm
  else
    LIBS = -lX11 -lXi -lXcursor -lGL -lasound -ldl -lpthread -lm
  endif
endif

# libcurl gives the FujiNet's N: devices HTTP and HTTPS; without it those opens fail.
CURL_LIBS := $(shell pkg-config --libs libcurl 2>/dev/null)
ifneq ($(CURL_LIBS),)
  CFLAGS += -DHAVE_CURL $(shell pkg-config --cflags libcurl 2>/dev/null)
  LIBS += $(CURL_LIBS)
endif

all: atari800-hw-sim$(EXE)

build/sokol_impl.o: src/sokol_impl.c third_party/sokol/*.h third_party/nuklear/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(SOKOL_FLAGS) -c $< -o $@

build/roms_%.o: roms/%.c roms/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/%.o: src/%.c src/*.h chips/*.h roms/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

SIM_OBJS = $(patsubst src/%.c,build/%.o,$(filter src/%.c,$(SIM_SRC))) \
           $(patsubst roms/%.c,build/roms_%.o,$(filter roms/%.c,$(SIM_SRC)))
APP_OBJS = $(patsubst src/%.c,build/%.o,$(APP_SRC))
OBJS = $(SIM_OBJS) $(APP_OBJS) build/sokol_impl.o

atari800-hw-sim$(EXE): $(OBJS)
	$(CC) $(CFLAGS) $(OBJS) -o $@ $(LIBS)

EMCC       ?= emcc
WEB_DIR    ?= web/dist
EMCC_FLAGS := -O3 -flto -msimd128 -pthread -DNDEBUG -DSOKOL_GLES3 \
              -Isrc -Ichips -Iroms -Ithird_party \
              -Wno-unused-parameter -Wno-unused-but-set-variable -Wno-sign-compare -Wno-unused-variable \
              -sUSE_WEBGL2=1 -sFULL_ES3=1 \
              -sPTHREAD_POOL_SIZE=2 \
              -sINITIAL_MEMORY=134217728 -sSTACK_SIZE=2097152 \
              -sEXPORTED_FUNCTIONS='["_main","_malloc","_free","_wasm_load_uploaded_file","_wasm_boot_fujinet"]' \
              -sEXPORTED_RUNTIME_METHODS='["HEAPU8","stringToUTF8","lengthBytesUTF8"]' \
              --preload-file carts@/carts \
              --preload-file web/assets@/assets \
              --shell-file web/shell.html

web: $(WEB_DIR)/index.html $(WEB_DIR)/coi-serviceworker.js $(WEB_DIR)/_headers

$(WEB_DIR)/index.html: $(SIM_SRC) $(APP_SRC) src/sokol_impl.c web/shell.html
	@mkdir -p $(WEB_DIR)
	$(EMCC) $(EMCC_FLAGS) $(SIM_SRC) $(APP_SRC) src/sokol_impl.c -o $(WEB_DIR)/index.html

$(WEB_DIR)/coi-serviceworker.js: web/coi-serviceworker.js
	@mkdir -p $(WEB_DIR)
	cp $< $@

$(WEB_DIR)/_headers: web/_headers
	@mkdir -p $(WEB_DIR)
	cp $< $@

clean:
	rm -rf build $(WEB_DIR) atari800-hw-sim$(EXE)

.PHONY: all web clean
