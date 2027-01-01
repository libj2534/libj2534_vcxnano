# make            build/linux/libj2534_vcxnano.so, on a Mac build/macos/libj2534_vcxnano.so for
#                 Apple silicon and Intel
# make install    that one and vcxnano.json to ~/.passthru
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
MAC := -arch arm64 -arch x86_64 -mmacosx-version-min=11.0

ifeq ($(shell uname),Darwin)
LIB := build/macos/libj2534_vcxnano.so
else
LIB := build/linux/libj2534_vcxnano.so
endif

.PHONY: all android install test clean

all: $(LIB)

android: build/android/arm64-v8a/libj2534_vcxnano.so

# OpenVCX's PassThru* become ovx_PassThru*; posix/abi.c undoes that and exports the 32-bit ones
define link
	mkdir -p $(dir $@)
	$(1) $(CFLAGS) -include posix/rename.h -o $@ $(SRC) $(LDFLAGS) $(2)
endef

build/linux/libj2534_vcxnano.so: $(SRC) $(HDR)
	$(call link,cc,-ldl)

build/macos/libj2534_vcxnano.so: LDFLAGS := -shared -framework IOKit -framework CoreFoundation
build/macos/libj2534_vcxnano.so: $(SRC) $(HDR)
	$(call link,cc,$(MAC))

build/android/arm64-v8a/libj2534_vcxnano.so: $(SRC) $(HDR)
	$(call link,$(NDK_CC),)

install: $(LIB)
	mkdir -p ~/.passthru
	install -m755 $(LIB) ~/.passthru/
	install -m644 vcxnano.json ~/.passthru/

test: $(LIB)
	python3 -I test/fake_nano.py $(LIB)
	python3 -I test/fake_nano.py $(LIB) --booting
	python3 -I test/fake_nano.py $(LIB) --tcp
	python3 -I test/fake_nano.py $(LIB) --tcp --booting
ifneq ($(shell uname),Darwin)
	cc -shared -fPIC -Wall -Wextra -o build/linux/usbfs_shim.so test/usbfs_shim.c
	LD_PRELOAD=build/linux/usbfs_shim.so python3 -I test/fake_nano.py $(LIB) --usb
	LD_PRELOAD=build/linux/usbfs_shim.so python3 -I test/fake_nano.py $(LIB) --usb --booting
endif

clean:
	rm -rf build
