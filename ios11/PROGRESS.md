# iOS 11 on the iPhone 5c

Work stopped on 2026-12-22. Milestone 3 was next.

## Setup
- LLVM and lld 23.1.8, unicorn 2.1.4 and capstone 5.0.9 from Homebrew. Python packages in `venv/`.
- Firmware in `../firmware/ios11` and `../firmware/ios10`. Apple source in `src/`. Build output in `build/`. All of it is excluded from git.

## Results

### K1: iOS 11's kernel for the A6 — passes on the Mac (2026-12-22)
Nothing has booted yet. That is K2.

- xnu-4570.1.46 builds and links as an armv7s kernel for the S5L8950X. It reports `Darwin Kernel Version 17.0.0`. A full build takes about 24 s, a rebuild 4 s.
- 10.3.3 has 174 drivers with code. They make 162,200 references into the kernel through 2,098 distinct symbols. All 174 match.
- Vtables: 158 compared. Two gained entries at the end (`IOTimerEventSource` 41 to 44, `IOCPUInterruptController` 226 to 227), which old drivers never call.
- Class sizes: 1,104 driver classes, none built on a kernel class whose size changed. 16 emulated startup functions stopped early, explained below.
- Function arguments: 1,014 of the 1,195 C names used have a prototype in both sources and match. 170 have none and were checked separately, below.
- Shared structs: 621 of 647 are identical. The ones drivers use are handled below.

Drivers that did not match at first:

| Driver | Problem | Fix |
|---|---|---|
| IOSkywalkFamily | 19 `kern_channel_*` and `kern_nexus_*` functions Apple left out of the source | Stubs that return an error. AppleOnboardSerial links to this driver, so it has to load |
| FairPlayIOKit | 28 unnamed pointers | They are ordinary kernel symbols plus 2 bytes. The linker has to add the 2 |
| LSKDIOKit | 19 unnamed pointers | Same |
| LSKDIOKitMSE | 18 unnamed pointers | Same |

The movie DRM drivers stay in because the video decoder (AppleVXD390) links to them.

Changes to xnu, all in `patches/xnu-4570.1.46.patch`:

| Change | Why |
|---|---|
| ARM and S5L8950X build config | Apple's release only builds x86 |
| Generic timer (`__ARM_TIME__`) | 10.3.3's kernel uses it on the A6 |
| A6 startup registers in `start.s` | Copied from 10.3.3's kernel at 0x8000735c |
| 8-way L1 data cache, 64-byte I-cache lines, A6 clean and flush registers | Same source |
| Performance counters off | The A6's counters use different registers |
| New `IOMemoryDescriptor` fields moved into its `reserved` block, `IOMapper` padded | Keeps both at 10.3.3's size |
| Crypto table converted on registration | iOS 11 added two entries in the middle |
| Exception hooks and 6 repurposed hooks cleared for Sandbox and AMFI, old arguments for `vnode_check_signature` | Their meaning changed. Sandbox uses none of the 6 |
| Old callback for APFS directory clones | iOS 11 added an argument |

Known gaps: ChaCha20 IPsec would crash because 10.3.3's crypto driver has no entry for it. 10.3.3's pthread driver lacks iOS 11's workloops, so ours has to be built from libpthread-301.

#### Loose ends closed
- The 16 failures in `sizes.py` were startup functions, not classes: 6 in each kernel and 4 in three drivers. They stopped after registering their class, when they asked the emulator for real memory. Every class they define was counted: OSBoolean, OSSymbol, IOMapper and IOReporter in the kernel, 8 of 8 in AppleMultitouchSPI, 35 of 35 in IOAVFamily, and IOStorageFamily now runs to the end. No driver builds on a class that changed size.
- Of the 170 names with no prototype, 34 are real functions outside my own stubs. All take the same arguments in both kernels, including `vm_allocate` and `mach_vm_allocate`, which drivers reach through their `_external` versions. The rest are data, plus the skywalk functions that only have stubs.

### Userland census: iOS 11's shared cache (2026-12-22)
Measured from the two shared caches unless a line says estimated.

- iOS 11's cache has 1,295 libraries: 669 MB text, 125 MB data, 103 MB link data. 10.3.3's armv7s cache has 1,120.
- SpringBoard loads 555 of them: 390 MB text (300 MB of it code, 75.0 million instructions), 73 MB data. Nothing it needs is missing.
- Only 93 instructions in SpringBoard's code build a constant that looks like a high address. Everything else is relative or rebased, so the cache can move below 2 GB.

| Process | Libraries | Writable library data | Read-only data |
|---|---|---|---|
| SpringBoard | 555 | 14.5 MB | 58.4 MB |
| Preferences | 458 | 12.9 MB | 48.5 MB |
| MobileSafari | 405 | 12.4 MB | 45.7 MB |
| backboardd | 174 | 5.1 MB | 10.5 MB |
| securityd | 131 | 3.0 MB | 8.8 MB |
| lsd | 67 | 2.2 MB | 3.4 MB |
| cfprefsd | 41 | 1.9 MB | 0.9 MB |
| launchd | 38 | 1.8 MB | 0.3 MB |

Writable is the most each could dirty in library data. Heap and stacks are not in it.

- Class sizes: 39,332 classes exist in both systems. Their instances total 1.73 times 10.3.3's bytes, median 2.0. Heap should grow by about that much (estimated).
- 2 GB layout, estimated: SpringBoard's libraries come to about 0.8 GB with code translated at 2.1 times (640 MB code, 90 MB other text, 73 MB data). arm64 code never runs and link data can stay unmapped, so growth is not a hard limit on the layout. It still costs RAM and flash.
- RAM against the 300 MB budget for SpringBoard and the iOS 11 daemons: the six of those processes above can dirty at most 28.5 MB of library data (measured). Heap is the unknown and decides whether the budget holds. It can't be measured until processes run in milestone 2 or 3.

### Graphics routes (2026-12-22)
- iOS 11's QuartzCore still has its OpenGL renderer (`GLESContext`, 55 functions) and a software one (`SWContext`, 33 functions), plus `CA_ENABLE_OGL` and `CA_NO_ACCEL` switches.
- It asks for exactly the same OpenGL extensions as 10.3.3's QuartzCore and ships OpenGL ES 2.0 shaders. The four OpenGLES symbols it imports all exist in 10.3.3.
- So route 1 (iOS 11's own OpenGL path) is open and software is a real fallback. Nothing has been drawn yet.

### Translator: milestone 1's userland half passes (2026-12-22)
- First armv7s output: libobjc, 847 functions, 29,018 instructions, none unhandled. 116,072 bytes of arm64 code became 247,752 bytes (2.13 times), or 224,174 (1.93 times) optimised for size.
- 53.3% of high register halves were dropped (7,774 made, 3,629 kept).
- It runs correctly. `test/run.py` boots iOS 11's libobjc twice in unicorn, once as the arm64 original and once translated, loads a small arm64 Objective-C program into both and compares 277 results. All match: message sends, super, categories, nil, tagged pointers, struct and float arguments, varargs, weak references, associated objects, autorelease pools, runtime-made classes, swizzling, lazy method resolution and exceptions.
- Exceptions cover Objective-C and C++ throws, matching by class, rethrow, cleanup and `@synchronized`. Translated code uses ARM unwind tables, and `runtime/eh.c` walks them and asks iOS 11's own translated personality functions what to do.
- System calls under libobjc are faked by the test.
- One heap block differs because libobjc hashes some functions by address, and translated functions live at other addresses.
- Argument analysis (`run.py -live`): code drops from 257,562 to 216,012 bytes for libobjc plus the test program (121,100 bytes of arm64), so 1.78 times. libobjc's own calls into other libraries still pass everything, because those libraries weren't analysed. All 237 results still match.
- Argument analysis over all 555 SpringBoard libraries: 1,414,323 functions, 3 min 50 s on four workers, 11.0 of 27 argument slots kept on average.

| Library | arm64 code | Translated | Growth | High halves dropped |
|---|---|---|---|---|
| libobjc, no analysis | 116,072 | 244,404 | 2.11 | 52.0% |
| libobjc | 116,072 | 166,004 | 1.43 | 54.2% |
| Foundation | 2,489,776 | 3,222,416 | 1.29 | 61.6% |

- Foundation has 23 unhandled words in 622,444, which look like jump table data. It compiles in 10 seconds but has not been run.
- At Foundation's growth, SpringBoard's 300 MB of code becomes about 390 MB, so the layout is about 0.55 GB (estimated).
- Instructions per loop pass (counts, not time):

| Loop | arm64 | Translated | With argument analysis |
|---|---|---|---|
| empty | 3 | 8 | 8 |
| `[b value]` | 29 | 59 | 37 |
| `[b add:n]` | 25 | 53 | 34 |

- An earlier note here said 6 and 34 for `[b value]`. That counter missed code the emulator had already cached.
- The test found one bug: functions that read the return address register directly saw an undefined value, which dropped autoreleases.

### Milestone 2: Foundation on the Mac passes, apart from the two cases below (2026-12-22)
Pass test: the full build of all 65 libraries gives the same output as the arm64 original on all 13 parts, and the libobjc tests still match when rerun with the same translator.

- Full build: all 13 parts match, 195 lines. The run takes 12 seconds.
- libobjc tests rerun: 277 of 277 match, with and without argument analysis.
- Full build size: 85,726 functions, 4,486,448 instructions. 18,162,852 bytes of arm64 code became 26,426,060 (1.45 times) plus 1,635,827 bytes of tables. It was 1.37 times before the stack pointer was always passed, which correct varargs need. No size work has been done yet.
- A full translation takes 1 min 25 s on four workers.
- libobjc with libc++abi and the test program: 262,972 bytes of arm64 became 442,746 with argument analysis (1.68 times).
- `test/foundation.py` boots iOS 11's libSystem, libobjc and Foundation twice on one fake kernel, as the arm64 original and translated, and runs `test/fnd.m` in both.
- The parts: strings, collections, numbers, dates, data, patterns, runtime, queues, files, async, threads, hashes, libc.

Not covered, so milestone 2 does not claim them:

| Case | Why | Where it goes |
|---|---|---|
| Atomic file writes (`writeToFile:atomically:YES`) | The original fails with Cocoa error 512 on the fake kernel. The test uses `atomically:NO` instead. The likely cause is `getattrlist`, which the fake kernel refuses with ENOTSUP. Not confirmed. | Milestone 3. Restore `YES` and make it match before any phone session. |
| Splitting text into words | Needs CoreNLP, which is outside the 65 libraries | A later milestone |

Bugs the tests found, all fixed:
- Jump tables were read past their end. The junk entries broke `NSInvocation`. The bound now comes from the branch that guards the table.
- 15 constant tables sit in Apple's function lists. SHA-256's was used as code, so its hashes were wrong.
- `setjmp` and `longjmp` need native code. `runtime/jmp.S` has it.
- Also fixed: the shared kernel page's address, vector loads that move their pointer, variable-length stack arrays and stack arguments passed through a copied stack pointer.

Findings:
- No ordinary instruction is unhandled in the 65 libraries. What remains is 753 ARMv8.1 atomics in variants the resolvers don't pick, and table data after calls that never return.
- iOS 11's libdispatch always uses workloop events (`kevent_id`), even with the kernel's feature bit off. 10.3.3's kernel lacks them, so the boundary has to emulate them.
- iOS 11 expects the kernel to write a new thread's port into its storage. The boundary has to do that if 10.3.3's kernel does not.

### Emulated A6 (`emu/`), in progress (2026-12-22)
Checked against the files and the last boot log (21:32) by a new thread.

- `emu/a6.c` adds an A6 board to stock qemu 10.1.2: one CPU, 1 GB RAM, the interrupt controller, UARTs and the ARM timer. `emu/qemu.patch` is the rest of the change. Everything else on the chip reads back what was last written.
- `emu/boot.py` loads 10.3.3's unmodified kernelcache with a cut-down device tree and a ramdisk. Only `aic`, `pmgr` and `uart6` are left in the tree.
- 10.3.3's kernel boots, starts its drivers, gets timer interrupts, and mounts the ramdisk as its HFS root.
- It needed: the A6's 1 MB L2 cache size, a real panic log address, a shorter wait for the missing clock chip (three patches in `boot.py`), and the virtual timer. The A6 delivers its timer as a fast interrupt while the CPSR masks it as a normal one, which is what `arm_swift_timer` in the patch does.
- `emu/init.c` is a freestanding first program. `cc.sh` builds it as `/usr/lib/dyld` plus an empty `/sbin/launchd`, `rd.sh` makes the ramdisk.
- Stops at: AMFI rejects the test program's ad-hoc signature ("no registered daemon port"), so launchd is killed and the kernel panics.

## Tools
Run from `tools/`, with `../venv/bin/python` for the Python ones.

- `build_xnu.sh`, `build_firehose.sh`, `errs.sh`: build the kernel and list errors.
- `audit.py`, `vt.py`, `sizes.py`, `proto.py`, `layout.sh` with `layout.py`: compare drivers, vtables, class sizes, arguments and structs.
- `cp15.py`, `xref.py`: compare CPU register use, disassemble 10.3.3's kernel.
- `cache.py`, `census.py`, `insns.py`, `gl.py`, `ram.py`: read the shared caches and produce the census.
- `../translator/`: arm64 to armv7s translator in C++ on LLVM. `build.sh` builds it. In progress.
- `../test/run.py`: the regression test above. Flags after it go to the translator, and `-trace` finds the first call that differs.
- `../test/all.sh`: milestone 2's test. `DEV=1` uses the quick build. `../test/orig.sh` runs parts on the original only.
- `lift.sh`, `fix.sh`, `dev.sh`, `grow.sh`: full, changed-only and quick translations. `tables.sh` drops constant tables from a job, `solve.sh` redoes the argument analysis.
- `rebase.py`: writes the cache's data moved to its new address.
- `img3.py`, `kc.py`, `kexts.py`, `fetch.py`: unpack and parse firmware.

## Failed attempts
- Used the T8002 watch chip's timer for the A6. 10.3.3's kernel showed that was wrong.
- Read the 38 unnamed DRM pointers as private kernel functions. They are symbols plus 2.
- Apple Wiki blocks curl, so its kloader notes are unread.

## Next
1. Milestone 3: the 64 to 32-bit boundary. It includes `getattrlist`'s packed buffers, atomic writes, workloop events and thread ports.
2. Rerun the whole-system argument analysis, since handlers add uses the last run didn't see.
3. K2: boot our kernel in an emulated A6.
