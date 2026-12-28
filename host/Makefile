# SetupSync on Linux: the same engine, on directories.  Amiga protection bits
# and comments are kept in extended attributes (see plat_host.c).
COMMON = util report pattern bio archive clib
CORE   = sscat rules scan compare master state hold apply sync lines web cli build
SRCS   = $(addprefix ../src/common/,$(addsuffix .c,$(COMMON))) $(addprefix ../src/,$(addsuffix .c,$(CORE))) \
         plat_host.c plat_ss_host.c net_host.c host_locale.c amiga_shim.c host_rdargs.c host_main.c
CFLAGS = -O2 -g -Wall -Wno-pointer-sign -Wno-format -Wno-format-security -Wno-stringop-truncation \
         -Wno-builtin-declaration-mismatch -DAMIBACKUP_HOST=1 -I . -I inc -I ../src -I ../src/common $(EXTRA)
STRINGS = ../src/setupsync_strings.h
$(STRINGS): ../catalogs/SetupSync.cd ../support/gencat.py
	python3 ../support/gencat.py header $< $@
setupsync: $(STRINGS) $(SRCS) $(wildcard ../src/*.h ../src/common/*.h *.h) Makefile
	gcc $(CFLAGS) -o $@ $(SRCS)
# The window on Linux, for test/guitest.py: AmiBackup's Intuition/GadTools
# layer over SDL2, used from its directory (needs libsdl2-dev).
AMIBACKUP ?= ../../AmiBackup
LAYER   = $(AMIBACKUP)/host/gui
GSRCS   = $(SRCS) ../src/gui.c ../src/tree.c $(addprefix $(LAYER)/,host_gui.c host_gadtools.c host_req.c)
GFLAGS  = -O2 -g -Wall -Wno-pointer-sign -Wno-format -Wno-format-security -Wno-stringop-truncation -Wno-unused-function \
          -Wno-builtin-declaration-mismatch -Werror=pointer-to-int-cast -Werror=int-to-pointer-cast \
          -DAMIBACKUP_HOST=1 -DAMIBACKUP_HOST_GUI=1 -DSETUPSYNC_GUI=1 -I $(LAYER) -I $(LAYER)/inc -I ../src -I ../src/common $(EXTRA)
SDL_CFLAGS ?= $(shell sdl2-config --cflags)
SDL_LIBS   ?= $(shell sdl2-config --libs)
gui: setupsync-gui
setupsync-gui: $(STRINGS) $(GSRCS) $(wildcard ../src/*.h ../src/common/*.h *.h $(LAYER)/*.h) Makefile
	gcc $(GFLAGS) $(SDL_CFLAGS) -o $@ $(GSRCS) $(SDL_LIBS)
clean:
	rm -f setupsync setupsync-faults setupsync-gui
.PHONY: clean gui
W = pf_write pf_open plat_mkdir plat_delete plat_setmeta plat_makelink plat_rename
setupsync-faults: setupsync ../test/faults.c
	gcc $(CFLAGS) -o $@ $(SRCS) ../test/faults.c $(foreach w,$(W),-Wl,--wrap=$(w))
