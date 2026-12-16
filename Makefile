ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=/opt/devkitpro")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

TARGET      := NESFabNSE
BUILD       := build
SOURCES     := source quicknes/nes_emu nesfab_comp nesfab_comp/lodepng
DATA        := data
INCLUDES    := include quicknes quicknes/nes_emu nesfab_comp /opt/boost_inc
ROMFS       := romfs

APP_TITLE   := NESFabNSE
APP_AUTHOR  := fjpolo
APP_VERSION := 1.0.0

ARCH        := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS      := -g -Wall -O2 -ffunction-sections $(ARCH) $(DEFINES) -D__SWITCH__
CFLAGS      += $(INCLUDE) -I$(LIBNX)/include
CXXFLAGS    := $(CFLAGS) -std=c++20 -fexceptions -DNO_THREAD -DVERSION=\"1.8\" -DGIT_COMMIT=\"switch\" -Wno-narrowing -Wno-unused-variable -Wno-unused-but-set-variable -Wno-missing-field-initializers -Wno-sign-compare -Wno-reorder -Wno-switch
ASFLAGS     := -g $(ARCH)
LDFLAGS     := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) -L$(LIBNX)/lib
LIBS        := -lnx -lm

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT  := $(CURDIR)/$(TARGET)
export TOPDIR  := $(CURDIR)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
export OFILES_BIN :=
export OFILES_SRC := $(CFILES:.c=.o) $(CPPFILES:.cpp=.o)
export OFILES     := $(OFILES_BIN) $(OFILES_SRC)
export INCLUDE    := $(foreach dir,$(INCLUDES),$(if $(filter /%,$(dir)),-I$(dir),-I$(CURDIR)/$(dir)))

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf

else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT).nro: $(OUTPUT).elf $(OUTPUT).nacp
$(OUTPUT).elf: LD := $(CXX)
$(OUTPUT).elf: $(OFILES)

-include $(DEPENDS)

endif
