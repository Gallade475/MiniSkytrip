ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO. e.g. export DEVKITPRO=/opt/devkitpro")
endif

DEVKITPRO ?= /opt/devkitpro
export PATH := $(DEVKITPRO)/devkitARM/bin:$(DEVKITPRO)/tools/bin:$(PATH)

TARGET := PokemonSoaring
BUILD  := build
SOURCE := source
INCLUDES := include

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp
CXX      := arm-none-eabi-g++
CC       := arm-none-eabi-gcc
PORTLIBS := $(DEVKITPRO)/portlibs/3ds

CXXFLAGS := -g -Wall -O2 $(ARCH) -I$(INCLUDES) -I$(DEVKITPRO)/libctru/include \
            -I$(PORTLIBS)/include -fno-rtti -fno-exceptions -std=gnu++11
LDFLAGS  := $(ARCH) -specs=3dsx.specs -L$(DEVKITPRO)/libctru/lib -L$(PORTLIBS)/lib
LIBS     := -lcitro3d -lctru -lfreetype -lz -lm

CPPFILES := $(notdir $(wildcard $(SOURCE)/*.cpp))
OFILES   := $(patsubst %.cpp,$(BUILD)/%.o,$(CPPFILES))
DEPS     := $(OFILES:.o=.d)

all: $(BUILD)/$(TARGET).elf $(TARGET).3dsx

$(BUILD):
	@mkdir -p $@

$(BUILD)/%.o: $(SOURCE)/%.cpp | $(BUILD)
	@echo "  CXX   $<"
	@$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OFILES) | $(BUILD)
	@echo "  LD    $@"
	@$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@

$(TARGET).3dsx: $(BUILD)/$(TARGET).elf
	@echo "  3DSX  $@"
	@3dsxtool $< $@

clean:
	@rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh main.o *.d

.PHONY: all clean
-include $(DEPS)
