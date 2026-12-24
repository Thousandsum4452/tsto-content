# TSTO Content.   make VITASDK=/path/to/vitasdk  -> tsto-content.vpk      sh tests/run.sh  -> the tests, on a PC
TITLE_ID = TSTO00002
APP_VER  = 02.10
VITASDK ?= /usr/local/vitasdk
BIN      = $(VITASDK)/bin
CC       = $(BIN)/arm-vita-eabi-gcc
CFLAGS   = -O2 -std=gnu11 -Wall -Wextra -Wno-format-truncation -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -ffunction-sections -fdata-sections
LIBS     = -lz -lpthread -lSceDisplay_stub -lSceCtrl_stub -lScePower_stub -lSceNetCtl_stub -lSceNet_stub -lSceSysmodule_stub \
           -lSceAppMgr_stub -lSceAVConfig_stub -lSceRegistryMgr_stub -lSceShellSvc_stub -lSceLibKernel_stub -lm
OBJS     = $(patsubst src/%.c,build/%.o,$(wildcard src/*.c))
PICTURES = sce_sys/icon0.png sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/template.xml

all: tsto-content.vpk

build/%.o: src/%.c $(wildcard src/*.h)
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@
build/app.elf: $(OBJS)
	$(CC) $(CFLAGS) -Wl,-q -Wl,--gc-sections $^ $(LIBS) -o $@
build/app.velf: build/app.elf
	$(BIN)/vita-elf-create $< $@
build/eboot.bin: build/app.velf
	$(BIN)/vita-make-fself -c $< $@        # not -s: the brightness of the screen and the lock for the PS button need it
build/param.sfo: Makefile
	@mkdir -p build
	$(BIN)/vita-mksfoex -s TITLE_ID=$(TITLE_ID) -s APP_VER=$(APP_VER) "TSTO Content" $@
tsto-content.vpk: build/eboot.bin build/param.sfo $(PICTURES)
	$(BIN)/vita-pack-vpk -s build/param.sfo -b build/eboot.bin $(foreach p,$(PICTURES),-a $(p)=$(p)) $@

clean:
	rm -rf build tsto-content.vpk
.PHONY: all clean
.DELETE_ON_ERROR:
