# SetupSync Makefile
# Keeps the installed software on several Amigas the same, AmigaOS 3.1+
#
# Toolchains supported (auto-detected, override with TOOLCHAIN=...):
#   bartman - m68k-amiga-elf-gcc (Bartman/Abyss VSCode extension), ELF + elf2hunk
#   bebbo   - m68k-amigaos-gcc   (Bebbo's amiga-gcc), native hunk output
#
#   make                      Amiga binary (out/SetupSync)
#   make linux                native Linux CLI (host/setupsync)
#   make TOOLCHAIN=bebbo AMIGA=/opt/amiga
#   make TOOLCHAIN=bartman BARTMAN=/path/to/bartman/bin/linux

BARTMAN ?= $(lastword $(sort $(wildcard $(HOME)/.vscode/extensions/bartmanabyss.amiga-debug-*/bin/linux)))
AMIGA   ?= /opt/amiga

ifeq ($(origin TOOLCHAIN),undefined)
  ifneq ($(wildcard $(BARTMAN)/opt/bin/m68k-amiga-elf-gcc),)
    TOOLCHAIN := bartman
  else ifneq ($(wildcard $(AMIGA)/bin/m68k-amigaos-gcc),)
    TOOLCHAIN := bebbo
  else
    TOOLCHAIN := bartman
  endif
endif

program = out/SetupSync

ifeq ($(TOOLCHAIN),bartman)
  CC       := $(BARTMAN)/opt/bin/m68k-amiga-elf-gcc
  AS       := $(BARTMAN)/opt/bin/m68k-amiga-elf-as
  OBJDUMP  := $(BARTMAN)/opt/bin/m68k-amiga-elf-objdump
  ELF2HUNK := $(BARTMAN)/elf2hunk
  SDKDIR   := $(BARTMAN)/opt/m68k-amiga-elf/sys-include

  TC_CCFLAGS     := -nostdlib
  TC_LDFLAGS     := -Wl,--emit-relocs,--gc-sections,-Ttext=0,-Map=$(program).map
  TC_SUPPORT_OBJ := obj/gcc8_c_support.o obj/gcc8_a_support.o
  NEED_ELF2HUNK  := 1
else ifeq ($(TOOLCHAIN),bebbo)
  CC       := $(AMIGA)/bin/m68k-amigaos-gcc
  AS       := $(AMIGA)/bin/m68k-amigaos-as
  OBJDUMP  := $(AMIGA)/bin/m68k-amigaos-objdump
  STRIP    := $(AMIGA)/bin/m68k-amigaos-strip
  SDKDIR   := $(AMIGA)/m68k-amigaos/ndk-include

  TC_CCFLAGS     := -noixemul
  TC_LDFLAGS     := -noixemul -Wl,--gc-sections,-Map=$(program).map
  TC_SUPPORT_OBJ :=
  NEED_ELF2HUNK  := 0
else
  $(error Unknown TOOLCHAIN '$(TOOLCHAIN)' - use bartman or bebbo)
endif

# -Os like AmiPart: everything heavy here is disk-bound.
# -fno-tree-loop-distribute-patterns: without it gcc turns the byte loops
# in the freestanding strlen/memset into calls to themselves.
CCFLAGS = -g -MP -MMD -m68000 -Os $(TC_CCFLAGS) \
          -Wall -Wextra -Wno-unused-function -Wno-volatile-register-var \
          -Wno-pointer-sign -Wno-stringop-truncation \
          -DNO_INLINE_STDARG \
          -fomit-frame-pointer -fno-tree-loop-distribution \
          -fno-tree-loop-distribute-patterns -fno-builtin \
          -fno-exceptions -ffunction-sections -fdata-sections \
          -Isrc -Isrc/common -I$(SDKDIR)

ASFLAGS = -mcpu=68000 -g --register-prefix-optional -I$(SDKDIR)
LDFLAGS = $(TC_LDFLAGS)

$(shell mkdir -p obj out)

# Wipe stale objects when the toolchain changes (the .o files don't record
# which compiler made them; mixing Bebbo and Bartman objects links garbage).
TC_STAMP := obj/.toolchain
ifneq ($(shell cat $(TC_STAMP) 2>/dev/null),$(TOOLCHAIN))
  $(info Toolchain changed -> $(TOOLCHAIN); clearing stale objects)
  $(shell rm -f obj/*.o obj/*.d 2>/dev/null)
  $(shell echo $(TOOLCHAIN) > $(TC_STAMP))
endif

vpath %.c src src/common
src_c   := $(wildcard src/*.c src/common/*.c)
src_obj := $(addprefix obj/,$(notdir $(src_c:.c=.o)))
objects := $(src_obj) $(TC_SUPPORT_OBJ)

# --- Localization (locale.library catalogs) ----------------------------------
# catalogs/SetupSync.cd is the single source of truth for translatable strings.
# It generates src/setupsync_strings.h (ids + built-in English defaults).
CD_FILE   := catalogs/SetupSync.cd
STRINGS_H := src/setupsync_strings.h
GENCAT    := support/gencat.py

.PHONY: all clean icon FORCE amiga linux test strings catalog-template catalog catalog-check lha web-distribution

amiga: all
linux:
	$(MAKE) -C host setupsync setupsync-faults
all: $(program) $(program).info

# build.o embeds __DATE__/__TIME__ - force-rebuild every invocation.
obj/build.o: FORCE
FORCE:

$(STRINGS_H): $(CD_FILE) $(GENCAT)
	$(info Generating $@ from $<)
	@python3 $(GENCAT) header $< $@

# Every object depends on the generated header (pulled in via locale_support.h).
$(src_obj): $(STRINGS_H)

# Regenerate the string header on demand.
strings: $(STRINGS_H)

# Emit a fresh translation template:  make catalog-template LANG=deutsch
LANG ?= deutsch
catalog-template: $(CD_FILE) $(GENCAT)
	$(info Generating catalogs/$(LANG).ct)
	@python3 $(GENCAT) ct $(CD_FILE) catalogs/$(LANG).ct $(LANG)

# Compile a finished translation into a binary catalog:
#   make catalog LANG=deutsch        (reads catalogs/deutsch.ct)
# Install the result as LOCALE:Catalogs/deutsch/SetupSync.catalog
catalog: $(CD_FILE) $(GENCAT)
	$(info Compiling catalogs/$(LANG)/SetupSync.catalog)
	@mkdir -p catalogs/$(LANG)
	@python3 $(GENCAT) catalog $(CD_FILE) catalogs/$(LANG).ct catalogs/$(LANG)/SetupSync.catalog

# What is not translated yet, and wrong placeholders:  make catalog-check LANG=deutsch
catalog-check:
	@python3 $(GENCAT) check $(CD_FILE) catalogs/$(LANG).ct

# The archive, from what is in out/.
LHA ?= out/SetupSync.lha
lha:
	@python3 $(GENCAT) ct $(CD_FILE) obj/SetupSync.ct yourlanguage
	@python3 Web-Distribution/make_lha.py $(LHA) \
	    SetupSync/SetupSync:$(program) \
	    SetupSync/SetupSync.info:$(program).info \
	    SetupSync/README.md:README.md \
	    SetupSync/MANUAL.md:docs/MANUAL.md \
	    SetupSync/LICENSE:LICENSE \
	    SetupSync/Catalogs/SetupSync.cd:$(CD_FILE) \
	    SetupSync/Catalogs/SetupSync.ct:obj/SetupSync.ct \
	    SetupSync/Catalogs/README.txt:catalogs/README.txt \
	    SetupSync/support/gencat.py:support/gencat.py

# What somebody needs who gives a disk to others: the scripts, and the program for new users.
WEBZIP ?= out/SetupSync-Web-Distribution.zip
WEBDIR = obj/web/SetupSync-Web-Distribution
web-distribution:
	@rm -rf obj/web $(WEBZIP)
	@mkdir -p $(WEBDIR)
	@cp Web-Distribution/*.py Web-Distribution/README.md Web-Distribution/HOWTO.txt Web-Distribution/apache-example.conf LICENSE $(program) $(program).info $(WEBDIR)/
	@cd obj/web && zip -qrX $(abspath $(WEBZIP)) SetupSync-Web-Distribution
	@echo "Created $(WEBZIP)"

# Tests on Linux (docs/DESIGN.md 13); amigatest runs the Amiga program under vamos.
test: linux
	gcc -g -w -DAMIBACKUP_HOST=1 -Ihost -Ihost/inc -Isrc -Isrc/common -o obj/modetest test/modetest.c src/sscat.c src/compare.c host/host_locale.c \
	    src/common/util.c src/common/bio.c src/common/report.c host/plat_host.c
	cd obj && ./modetest
	python3 test/enginetest.py
	python3 test/packagetest.py
	python3 test/publishtest.py
	python3 test/sharedtest.py
amigatest: all linux
	python3 test/amigatest.py
# The window, driven by scripts on Linux (AmiBackup next to this project, libsdl2-dev).
guitest: linux
	$(MAKE) -C host gui
	python3 test/guitest.py
.PHONY: amigatest guitest

icon: $(program).info

$(program).info: support/icon.png support/icon_sel.png support/icon_old.png support/make_icon.py
	$(info Generating $@)
	@python3 support/make_icon.py $@

ifeq ($(NEED_ELF2HUNK),1)

$(program): $(program).elf
	$(info Elf2Hunk $@)
	@$(ELF2HUNK) $(program).elf $(program)
	@cp $(program) $(program).exe

$(program).elf: $(objects)
	$(info Linking $@)
	@$(CC) $(CCFLAGS) $(LDFLAGS) $(objects) -o $@
	@$(OBJDUMP) --disassemble --no-show-raw-ins \
	    --visualize-jumps -S $@ >$(program).s

else

$(program): $(objects)
	$(info Linking $@)
	@$(CC) $(CCFLAGS) $(LDFLAGS) $(objects) -o $@
	@$(OBJDUMP) --disassemble --no-show-raw-ins \
	    --visualize-jumps -S $@ >$(program).s
	$(info Stripping $@)
	@$(STRIP) $@

endif

clean:
	$(info Cleaning...)
	@find obj out -mindepth 1 -maxdepth 1 -type f -delete 2>/dev/null || true
	@$(MAKE) -C host clean

-include $(src_obj:.o=.d)
ifeq ($(TOOLCHAIN),bartman)
-include obj/gcc8_c_support.d obj/gcc8_a_support.d
endif

$(src_obj) : obj/%.o : %.c
	$(info Compiling $<)
	@$(CC) $(CCFLAGS) -c -o $@ $<

obj/gcc8_c_support.o : support/gcc8_c_support.c
	$(info Compiling $<)
	@$(CC) $(CCFLAGS) -c -o $@ $<

obj/gcc8_a_support.o : support/gcc8_a_support.s
	$(info Assembling $<)
	@$(AS) $(ASFLAGS) --MD obj/gcc8_a_support.d -o $@ $<
