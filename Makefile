# make            build/linux/libj2534_vcxnano.so
# make android    build/android/arm64-v8a/libj2534_vcxnano.so (NDK = the Android NDK)
# make test       the POSIX layer's own checks

NDK ?= $(HOME)/Android/android-ndk-r30
NDK_CC := $(NDK)/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang

SRC := openvcx/api.c openvcx/device_vcx.c openvcx/pt_validate.c openvcx/vcx_transport.c \
	posix/compat.c posix/abi.c
HDR := $(wildcard openvcx/*.h posix/*.h)
CFLAGS := -std=gnu11 -O2 -fPIC -fvisibility=hidden -Wall -Wno-missing-field-initializers \
	-D_GNU_SOURCE -Iposix -Iopenvcx
LDFLAGS := -shared -pthread -Wl,--no-undefined

.PHONY: all android test clean

all: build/linux/libj2534_vcxnano.so

android: build/android/arm64-v8a/libj2534_vcxnano.so

# OpenVCX's PassThru* become ovx_PassThru*; posix/abi.c undoes that and exports the 32-bit ones
define link
	mkdir -p $(dir $@)
	$(1) $(CFLAGS) -include posix/rename.h -o $@ $(SRC) $(LDFLAGS) $(2)
endef

build/linux/libj2534_vcxnano.so: $(SRC) $(HDR)
	$(call link,cc,-ldl)

build/android/arm64-v8a/libj2534_vcxnano.so: $(SRC) $(HDR)
	$(call link,$(NDK_CC),)

test: build/linux/libj2534_vcxnano.so
	python3 -I test/fake_nano.py build/linux/libj2534_vcxnano.so

clean:
	rm -rf build
