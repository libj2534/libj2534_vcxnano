# libj2534_vcxnano

J2534 04.04 driver for the VXDIAG VCX Nano (USB) and VCX SE (WiFi or USB LAN) on Linux, Android and macOS. It is [OpenVCX](https://github.com/erik683/OpenVCX) by Erik Fuller and the OpenVCX contributors, unchanged where it could be, with a POSIX layer under it. LGPL-3.0-only, like OpenVCX: see LICENSE and COPYING.

`openvcx/` is OpenVCX's `dll/` at the commit in `openvcx/UPSTREAM`, with these changes:

- J1962_PINS 0x0100 (pin 1) is accepted on CAN channels and routed to the third CAN controller, the single wire one on the GM Nano. VXDIAG's own driver sends pin 0x0100 and controller 2 for SW_CAN_PS.
- CAN TxFlags and RxStatus are converted to and from the firmware's bits the way VXDIAG's driver (VCXPT32.dll 04.04.210328) does: SW_CAN_HV_TX 0x400 is 0x1000 on the wire, ISO15765_FRAME_PAD 0x40 is 0x200, ISO15765_ADDR_TYPE 0x80 is 0x400, and back for received messages (0x1000 is SW_CAN_HV_RX). K-line messages keep OpenVCX's raw flags.
- On POSIX the port is the PassThruOpen name, VCX_NANO_PORT or /dev/ttyACM0 (on macOS the port with the Nano's USB id) instead of a COM1-32 scan, tried three times instead of two because a Nano can take 2 s to boot, and PassThruClose releases it.
- The session handshake does a real key exchange, as VXDIAG's driver does, instead of sending the public value 1. Every box that identifies itself as `VCX-...` is accepted: an SE answers `VCX-PLUS`.

`posix/` is the rest:

- `windows.h` and `compat.c`: the Win32 calls OpenVCX makes, on pthreads and clocks, and the serial port as a tty or an Android usbfs fd (`usbfd:<fd>`). On USB it speaks CDC to the Nano's CH343, or FTDI to an FT232R. A VCX SE is a TCP connection.
- `abi.c`: the 14 PassThru exports with 32-bit `unsigned long`, as on Windows. OpenVCX's own are built as `ovx_PassThru*` (`rename.h`).

The GM Nano's SW_CAN_HS and SW_CAN_NS (83.3k) are not supported. VXDIAG's driver refuses them too.

## Build

```
make            # build/linux/libj2534_vcxnano.so, on a Mac build/macos/libj2534_vcxnano.so
make install    # that one and vcxnano.json to ~/.passthru, where Tech3Win finds it
make android    # build/android/arm64-v8a/libj2534_vcxnano.so, NDK=<Android NDK>
make test       # a fake Nano on a pty and a fake SE on TCP: SW-CAN and HS-CAN opens checked against VXDIAG's frames
```

On Linux the Nano shows up as /dev/ttyACM0 (CH343) or /dev/ttyUSB0 (FTDI); give the path as the PassThruOpen name or in VCX_NANO_PORT.

On macOS (11 or newer, built with the Xcode command line tools, for Apple silicon and Intel in one file) the driver looks for the CH343 (USB 1A86:55D3) and then an FT232R (0403:6001). A KKL cable can have an FT232R too: unplug it, or give the path, `/dev/cu.usbmodem*` or `/dev/cu.usbserial*`. Not run on a Mac yet.

A VCX SE is a network device with the same protocol on TCP port 6820. Connect to its WiFi (`DoIP-VCI-...`) or its USB network adapter and give `tcp:` as the PassThruOpen name or in VCX_NANO_PORT. That tries 192.168.171.1 and then 192.168.8.1, `tcp:<ip>[:port]` is for any other address. Not run on a real SE yet.

`VCX_NANO_LOG=<file>` and `VCX_NANO_LOG_LEVEL=2` write OpenVCX's log.
