# kaiibo, a libultrahand overlay. Switch 2: make ounce (README.md).
.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= $(CURDIR)
include ${TOPDIR}/lib/libultrahand/ultrahand_rules.mk

APP_TITLE	:= kaiibo
APP_AUTHOR	:= WolfThatMoos
APP_VERSION	:= 0.3.2
TARGET		:= kaiibo
BUILD		:= build
SOURCES		:= source
INCLUDES	:= source
NO_ICON		:= 1

include ${TOPDIR}/lib/libultrahand/ultrahand.mk

ARCH := -march=armv8-a+simd+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE

CFLAGS := -g -Wall -O2 -ffunction-sections -fdata-sections -flto \
          -fuse-linker-plugin -fomit-frame-pointer -finline-small-functions \
          -fno-strict-aliasing -frename-registers -falign-functions=16 \
          $(ARCH) $(DEFINES)
CFLAGS += $(INCLUDE) -D__SWITCH__ -DAPP_VERSION="\"$(APP_VERSION)\"" -D_FORTIFY_SOURCE=2

# Its own UI folder, so Ultrahand's settings for it stay apart.
UI_OVERRIDE_PATH := /config/kaiibo/
CFLAGS += -DUI_OVERRIDE_PATH="\"$(UI_OVERRIDE_PATH)\""
# Downloads nothing.
CFLAGS += -DULTRAHAND_NO_CURL=1
CFLAGS += -DUSE_EXCEPTION_WRAP=1
LDFLAGS += -Wl,-wrap,__cxa_throw -Wl,-wrap,_Unwind_Resume -Wl,-wrap,__gxx_personality_v0

CXXFLAGS := $(CFLAGS) -std=c++23 -Wno-dangling-else -ffast-math -fno-unwind-tables -fno-asynchronous-unwind-tables
CXXFLAGS += -fno-exceptions -ffunction-sections -fdata-sections -fno-rtti

ASFLAGS := $(ARCH)
LDFLAGS += -specs=$(DEVKITPRO)/libnx/switch.specs $(ARCH) -Wl,-Map,$(notdir $*.map)
LDFLAGS += -Wl,--as-needed -Wl,--gc-sections
LIBS := -lz -lminizip -lnx

include ${TOPDIR}/lib/libultrahand/ultrahand_switch2.mk

LIBDIRS := $(PORTLIBS) $(LIBNX)

include ${TOPDIR}/lib/libultrahand/ultrahand_overlay.mk
