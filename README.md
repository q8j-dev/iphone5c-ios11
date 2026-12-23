<img src="assets/icon.svg" height="140" alt="A red iPhone 5c with the number 11 on its screen">

# iOS 11 on the iPhone 5c

An unfinished attempt to run iOS 11 on the iPhone 5c. Work stopped on 22 December 2026. Nothing here has run on a phone.

The iPhone 5c has a 32-bit A6 chip and iOS 11 only ships 64-bit code. The plan was to keep iOS 10.3.3's 32-bit kernel and drivers, and translate iOS 11's arm64 libraries to armv7s ahead of time on a Mac. A port of iOS 11's own kernel ran in parallel.

## What works on the Mac

- iOS 11's libobjc, translated to armv7s, gives the same result as Apple's original in 277 of 277 tests.
- Foundation and the libraries under it, 65 in total, match the original on all 195 lines of test output. Both run on a fake kernel. The translated code is 1.45 times the size of the original.
- xnu-4570.1.46 builds and links for the A6. All 174 of iOS 10.3.3's drivers that contain code match it. It has never booted.
- iOS 10.3.3's kernel boots in an emulated A6 and mounts a ramdisk. It rejects the test program's signature, so no program has run on it.

## What is missing

- The layer that converts iOS 11's 64-bit system calls for a 32-bit kernel.
- Atomic file writes and splitting text into words. The Foundation tests leave both out.
- Everything that needs a phone, including the screen, touch and SpringBoard.

[ios11/PROGRESS.md](ios11/PROGRESS.md) has the measurements, tools and next steps.

## Not included

Firmware, Apple's source and build output are not in this repository. The scripts expect an iOS 11.0 and an iOS 10.3.3 firmware in `firmware/`, and xnu-4570.1.46 in `ios11/src/`.
