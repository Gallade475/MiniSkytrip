DEVKITPRO ?= /opt/devkitpro

ifeq ($(wildcard $(DEVKITPRO)/devkitARM/bin/arm-none-eabi-g++),)
$(error devkitARM was not found under "$(DEVKITPRO)". Set DEVKITPRO to your devkitPro installation, e.g. export DEVKITPRO=/opt/devkitpro)
endif

DEVKITARM := $(DEVKITPRO)/devkitARM
LIBCTRU   := $(DEVKITPRO)/libctru
PORTLIBS  := $(DEVKITPRO)/portlibs/3ds
export PATH := $(DEVKITARM)/bin:$(DEVKITPRO)/tools/bin:$(PATH)

TARGET   := MiniSkytrip
BUILD    := build
SOURCE   := source
INCLUDES := include

ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp
CXX  := $(DEVKITARM)/bin/arm-none-eabi-g++
CC   := $(DEVKITARM)/bin/arm-none-eabi-gcc
AS   := $(DEVKITARM)/bin/arm-none-eabi-as
# picasso (PICA shader assembler) and bin2s (binary -> assembler) are part of
# the devkitPro tools package.
PICASSO := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/picasso \
                                 $(DEVKITARM)/bin/picasso))
BIN2S   := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/bin2s \
                                 $(DEVKITARM)/bin/bin2s))
ifeq ($(strip $(PICASSO)),)
$(error picasso was not found under "$(DEVKITPRO)". Install the devkitPro tools package or set DEVKITPRO to the right installation)
endif
ifeq ($(strip $(BIN2S)),)
$(error bin2s was not found under "$(DEVKITPRO)". Install the devkitPro tools package or set DEVKITPRO to the right installation)
endif
# 3dsxtool normally lives in tools/bin; some installations put it beside the
# compiler instead.
3DSXTOOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/3dsxtool \
                                   $(DEVKITARM)/bin/3dsxtool))
ifeq ($(strip $(3DSXTOOL)),)
$(error 3dsxtool was not found under "$(DEVKITPRO)". Install the 3DS tools (3dstools) or set DEVKITPRO to the right installation)
endif

# -O3 (v1.1) lets GCC inline the hot skinning/normal helpers and unroll the
# fixed-size matrix loops; -fno-math-errno lets sqrtf compile to the VFP
# instruction without the libm errno check.
CXXFLAGS := -g -Wall -O3 -fno-math-errno $(ARCH) -I$(INCLUDES) -I$(BUILD) -I$(LIBCTRU)/include \
            -I$(PORTLIBS)/include \
            -fno-rtti -fno-exceptions -std=gnu++11
LDFLAGS  := $(ARCH) -specs=3dsx.specs -L$(LIBCTRU)/lib -L$(DEVKITARM)/lib \
            -L$(PORTLIBS)/lib
# libpng is a static library here, so its own dependencies (bzip2 and zlib)
# must come after it on the linker command line.
LIBS     := -lcitro3d -lctru -lpng -lbz2 -lz -lm

CPPFILES := $(notdir $(wildcard $(SOURCE)/*.cpp))
OFILES   := $(patsubst %.cpp,$(BUILD)/%.o,$(CPPFILES))
DEPS     := $(OFILES:.o=.d)

# Vertex shader: data/vshader.pica -> PICA binary -> C array + header.
SHADER_PICA  := data/vshader.pica
SHADER_BIN   := $(BUILD)/vshader.shbin
SHADER_HDR   := $(BUILD)/vshader_shbin.h
SHADER_OBJ   := $(BUILD)/vshader_shbin.o

all: $(BUILD)/$(TARGET).elf $(TARGET).3dsx

$(BUILD):
	@mkdir -p $@

# Assemble the PICA vertex shader.
$(SHADER_BIN): $(SHADER_PICA) | $(BUILD)
	@echo "  PICA  $<"
	@$(PICASSO) -o $@ $<

# Convert the shader binary into an object file (with symbols
# vshader_shbin / vshader_shbin_size) and a header declaring them.
$(SHADER_HDR): $(SHADER_BIN) | $(BUILD)
	@echo "  BIN2S $<"
	@$(BIN2S) -a 4 -H $@ $< | $(AS) -o $(SHADER_OBJ)

# The object is produced by the recipe above; this rule just records the
# dependency so `make` knows when it is up to date.
$(SHADER_OBJ): $(SHADER_HDR) ;

# The shader header is available before any source file (main.cpp) is compiled.
$(BUILD)/%.o: $(SOURCE)/%.cpp | $(BUILD) $(SHADER_HDR)
	@echo "  CXX   $<"
	@$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OFILES) $(SHADER_OBJ) | $(BUILD)
	@echo "  LD    $@"
	@$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@

$(TARGET).3dsx: $(BUILD)/$(TARGET).elf
	@echo "  3DSX  $@"
	@$(3DSXTOOL) $< $@

clean:
	@rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh *.d

.PHONY: all clean
-include $(DEPS)
