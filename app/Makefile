#---------------------------------------------------------------------------------
# Dizcat's SDSW Mod Manager - needs devkitARM + libctru + citro2d/citro3d (devkitPro "3ds-dev")
#   make        -> SDSW-Mod-Manager.3dsx (+ .smdh)
#   make cia    -> SDSW-Mod-Manager.cia  (uses ../tools/bin/makerom + bannertool)
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET		:=	SDSW-Mod-Manager
BUILD		:=	build
SOURCES		:=	source source/core source/ui source/device
DATA		:=	data
INCLUDES	:=	source source/ui source/core
ROMFS		:=	romfs

APP_TITLE		:=	Dizcat's SDSW Mod Manager
APP_DESCRIPTION	:=	Mod manager and community store for Steel Diver: Sub Wars
APP_AUTHOR		:=	Dizcat
ICON			:=	assets/icon.png
BANNER_IMAGE	:=	assets/banner.png
BANNER_AUDIO	:=	assets/audio.wav
RSF				:=	app.rsf
# makerom keeps only the major field (bits 10-15) and the micro nibble of -ver and drops the minor bits, and AM refuses a CIA whose title version
# is not higher than the installed one. So the title version is ((MAJOR*10+MINOR) << 10) | MICRO: 1.4.1 -> 14337, always rising with the release.
VERSION_MAJOR	:=	1
VERSION_MINOR	:=	6
VERSION_MICRO	:=	1
UNIQUE_ID		:=	0xF5D53
PRODUCT_CODE	:=	CTR-HB-SDMM

MAKEROM		:=	$(CURDIR)/../tools/bin/makerom/makerom.exe
BANNERTOOL	:=	$(CURDIR)/../tools/bin/bannertool/bannertool-1.2.3-windows/bannertool.exe

ARCH	:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS	:=	-g -Wall -Wextra -Wno-unused-parameter -O2 -mword-relocations \
			-fomit-frame-pointer -ffunction-sections -std=gnu11 \
			$(ARCH)

CFLAGS	+=	$(INCLUDE) -D__3DS__ -DSDMM_HAVE_ZIP -DAPP_VERSION=\"$(VERSION_MAJOR).$(VERSION_MINOR).$(VERSION_MICRO)\"

ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS	:= -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lminizip -lz -lctru -lm

LIBDIRS	:= $(PORTLIBS) $(CTRULIB)

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) $(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))

BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

export LD	:=	$(CC)

export OFILES_BIN		:=	$(addsuffix .o,$(BINFILES))
export OFILES_SOURCES	:=	$(CFILES:.c=.o)
export OFILES			:=	$(OFILES_BIN) $(OFILES_SOURCES)
export HFILES			:=	$(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/$(BUILD)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export APP_ICON := $(TOPDIR)/$(ICON)

export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh --romfs=$(CURDIR)/$(ROMFS)

.PHONY: all clean cia $(BUILD)

all: $(BUILD)

$(BUILD):
	@mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

cia: all
	@mkdir -p $(BUILD)
	if [ -f assets/banner.bnr ]; then cp assets/banner.bnr $(BUILD)/banner.bnr; else "$(BANNERTOOL)" makebanner -i "$(BANNER_IMAGE)" -a "$(BANNER_AUDIO)" -o $(BUILD)/banner.bnr; fi
	"$(BANNERTOOL)" makesmdh -s "$(APP_TITLE)" -l "$(APP_DESCRIPTION)" -p "$(APP_AUTHOR)" -i "$(ICON)" -f "visible,nosavebackups" -o $(BUILD)/icon.icn
	"$(MAKEROM)" -f cia -o $(TARGET).cia -target t -exefslogo -ver $(shell echo $$((($(VERSION_MAJOR)*10+$(VERSION_MINOR))*1024+$(VERSION_MICRO)))) -elf $(TARGET).elf -rsf $(RSF) -banner $(BUILD)/banner.bnr -icon $(BUILD)/icon.icn -DAPP_TITLE="$(APP_TITLE)" -DAPP_PRODUCT_CODE="$(PRODUCT_CODE)" -DAPP_UNIQUE_ID="$(UNIQUE_ID)"
	@echo built ... $(TARGET).cia

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).cia $(TARGET).smdh $(TARGET).elf

#---------------------------------------------------------------------------------
else

DEPENDS	:=	$(OFILES:.o=.d)

$(OUTPUT).3dsx	:	$(OUTPUT).elf $(OUTPUT).smdh

$(OFILES_SOURCES) : $(HFILES)
$(OFILES_SOURCES) : $(TOPDIR)/Makefile          # a new VERSION_* must rebuild everything that prints it

$(OUTPUT).elf	:	$(OFILES)

%.t3x.o %_t3x.h :	%.t3x
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------
