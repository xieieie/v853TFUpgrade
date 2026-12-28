# TFCardUpgradeAPP (SDUpgrade) 交叉编译 Makefile
# 目标平台：全志 V853 / Linux / armv7-a / musl

PROJECT := SDUpgrade
SHELL := /bin/sh

TOOLCHAIN_PATH := $(CURDIR)/toolchain-sunxi-musl/toolchain/bin
CROSS_COMPILE ?= $(TOOLCHAIN_PATH)/arm-openwrt-linux-muslgnueabi-
CC := $(CROSS_COMPILE)gcc
CXX := $(CROSS_COMPILE)g++
STRIP := $(CROSS_COMPILE)strip

BUILD_DIR ?= build
OBJ_DIR := $(BUILD_DIR)/obj
OUTPUT_DIR ?= output
TARGET := $(OUTPUT_DIR)/bin/$(PROJECT)
TARGET_STRIPPED := $(OUTPUT_DIR)/bin/$(PROJECT)_stripped

SHARE_LIB_DIR := share_lib

DEFINES := -DAWCHIP=0x1886
INCLUDES := -Imain -Ilvgl-gui -Idependencies -Iapp

COMMON_FLAGS := \
	-flto \
	-Os \
	-pipe \
	-march=armv7-a \
	-mtune=cortex-a7 \
	-mfpu=neon \
	-mfloat-abi=hard \
	-fno-caller-saves \
	-fstack-protector \
	-ffunction-sections \
	-fdata-sections \
	-Wformat \
	-Werror=format-security \
	-Wno-unused-result \
	-DNDEBUG

CFLAGS := -std=gnu11 $(COMMON_FLAGS) -Wno-implicit-function-declaration -Wno-int-conversion $(DEFINES) $(INCLUDES)
CXXFLAGS := -std=gnu++14 $(COMMON_FLAGS) $(DEFINES) $(INCLUDES)

LDFLAGS := \
	-flto \
	-Wl,--gc-sections \
	-Wl,-z,now \
	-Wl,-z,relro \
	-Wl,-z,stack-size=10485760

LDLIBS := \
	-L$(SHARE_LIB_DIR) \
	-lpthread \
	-lrt \
	-ldl \
	-lm \
	-lz \
	$(SHARE_LIB_DIR)/libawion.so

C_SRCS := $(shell find main dependencies app -type f -name '*.c' | LC_ALL=C sort)
C_SRCS += $(shell find lvgl-gui/lvgl/src -type f -name '*.c' | LC_ALL=C sort)
C_SRCS += \
	lvgl-gui/lv_drivers/display/sunxifb.c \
	lvgl-gui/lv_drivers/display/sunxig2d.c \
	lvgl-gui/lv_drivers/display/sunximem.c \
	lvgl-gui/lvgl_main.c

CXX_SRCS := $(shell find main dependencies -type f -name '*.cpp' | LC_ALL=C sort)

C_OBJS := $(patsubst %.c,$(OBJ_DIR)/%.c.o,$(C_SRCS))
CXX_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.cpp.o,$(CXX_SRCS))
OBJS := $(C_OBJS) $(CXX_OBJS)
DEPS := $(OBJS:.o=.d)

ifeq ($(V),1)
Q :=
else
Q := @
endif

.PHONY: all strip clean

all: $(TARGET) $(TARGET_STRIPPED)

strip: $(TARGET_STRIPPED)

$(TARGET): $(OBJS) | $(OUTPUT_DIR)/bin
	@echo "  LD      $@"
	$(Q)$(CXX) $(OBJS) $(LDFLAGS) $(LDLIBS) -o $@

$(TARGET_STRIPPED): $(TARGET)
	@echo "  STRIP   $@"
	$(Q)$(STRIP) $< -o $@

$(OUTPUT_DIR)/bin:
	@mkdir -p $@

$(OBJ_DIR)/%.c.o: %.c
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/%.cpp.o: %.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX     $<"
	$(Q)$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

clean:
	rm -rf $(BUILD_DIR) $(OUTPUT_DIR)

-include $(DEPS)
