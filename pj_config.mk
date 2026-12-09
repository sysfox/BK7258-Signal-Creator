ifeq ($(WIN32), 1)
    ARMINO_BASH_TOOLS_PATH ?= C:/msys64/opt
    COMPILER_TOOLCHAIN_PATH := $(ARMINO_BASH_TOOLS_PATH)/gcc-arm-none-eabi-10.3-2021.10/bin
endif
