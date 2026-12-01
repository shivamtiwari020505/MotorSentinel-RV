# MotorSentinel-RV execution log

## December 1, 2026: first board bring-up preparation checkpoint

Saved at the user's request to conserve the remaining session usage.
The earlier UIO commit `926b779` passed its complete
[GitHub CI run](https://github.com/shivamtiwari020505/MotorSentinel-RV/actions/runs/46678318215),
including RISC-V/QEMU and the full-core overlay syntax check.

This next stage implements the [Icicle bring-up flow](icicle-bringup.md):

- A polling-only APB peripheral and Linux checking utility.
- Integration Tcl against reference commit
  `fd0aebb95776a726d3dc6d42c0dd7d0bec89d798` (downloaded locally).
- Isolated Libero runs with source snapshots, hashes, a manifest and logs;
  existing projects are preserved. Both entry points use the new runner.
- CI coverage for preparation, Tcl tests, the peripheral, the CLI and its
  RISC-V execution, and the new overlay's syntax.

Local verification passed: **45 Python tests** (including 19 build/Tcl tests),
**155 RTL checks**, **7 CLI cases**, native Linux utility build, and a real
isolated preparation using the pinned upstream checkout. Tcl tests emulate
vendor commands. The previous full-core RTL was not changed or rerun for
this independent peripheral addition. This checkpoint's CI has not yet
been observed; the successful remote result above applies to `926b779`.

Remaining work: install/find and license Libero 2025.2, execute the standalone
and bring-up flows, resolve any actual Libero DRC/API/timing issues, compile
the new device-tree overlay, and perform the board check. No synthesis,
place-and-route, timing-closure or board result is claimed for this stage.
The [build guide](libero-build.md) and [bring-up guide](icicle-bringup.md)
contain the commands needed to resume.

## December 1, 2026: pre-board software baseline

Started from a clean checkout of `0d69a04ec02f28d5a7ec1329e07181f4997c1571`.
Work is on `implementation/pre-board-bringup`; this entry describes that
commit plus the local changes on the branch. The parent workspace's
`MotorSentinel-RV-contest-plan.md` remains the schedule and scope baseline.

### Completed

- Ran the existing Windows regression before changing the driver. All
  Python, RTL, portable C and CPU-reference checks passed.
- Confirmed the UIO mapping defect against Linux's `uio_pdrv_genirq` and
  `uio_mmap_physical` implementations. For the provisional APB resource
  `0x40000600`/`0x100`, a 4 KiB kernel exposes size `0x1000`, offset `0x600`.
  The old driver requested `0x2000`; the corrected driver maps `0x1000` and
  applies the offset to the register pointer.
- Added a Linux regression around the real backend's system calls. It
  reproduced the original failure, then passed after the fix. It covers
  discovery, aligned and unaligned resources, multiple pages, 4/64 KiB
  page sizes, missing/malformed metadata, failed open/mmap and cleanup.
- Required valid metadata and a complete, word-aligned APB slot before
  opening the device. Preserved the original mmap error during cleanup.
- Set the overlay's UIO name explicitly to `motorsentinel` for discovery.
- Added native UIO coverage to `make test` and RISC-V/QEMU UIO coverage to
  the CI workflow. The Windows runner remains portable; UIO needs Linux/WSL.
- Rebuilt and ran the full Linux regression, then built the Linux library,
  `msrvctl` and `msrv_bench` with compiler warnings treated as errors.
- Compared the archived proposal PDF with its original Git object; they
  match. Prepared an [organizer query](organizer-query-draft.md).

### Local verification

| Check | Result |
| --- | --- |
| Python reference tests | 26 passed |
| Safety kernel | 30 checks passed |
| Feature extractor | 112 Python feature values bit-exact; 13,529 checks |
| EdgeMatrix inference | 96 inferences bit-exact; 2,598 checks |
| End-to-end core | 9 scenarios passed; 272 checks; simulated processing maximum 348 cycles |
| ADXL345 reader | 20 checks passed; 69 samples bit-exact |
| Pins-to-motor integration | 12 checks passed; 2 windows bit-exact |
| Portable C driver | 23 checks passed |
| C driver traffic replayed against RTL | 397 checks passed; 2 windows bit-exact |
| CPU reference | 13 checks passed against Python/RTL |
| Linux UIO backend | 197 checks passed |
| Native Linux library and both CLI tools | Build passed with `-Wall -Wextra -Wpedantic -Werror` |
| Local RISC-V/QEMU and overlay syntax checks | Pending tools; WSL repository connections timed out |
| Libero synthesis / place and route / timing | Not run: executable not found |
| Real device mapping, IRQ, sensor and motor | Not exercised on hardware |

The Windows baseline used Python 3.14.6, Icarus Verilog 12.0 development
build and MSYS2 GCC 15.2.0. The Linux run used Ubuntu 24.04 under WSL,
Python 3.12.3, Icarus Verilog 12.0 stable and GCC 13.3.0. Icarus emitted its
existing constant-select sensitivity notices; the simulations passed.

Local logs and generated artifacts are ignored by Git:

- `build-baseline.log`: complete Windows baseline.
- `build/uio-before.log`: regression output against the original driver.
- `build/verification-linux.log`: full Linux rebuild and regression.
- `build/sw/linux/`: native Linux library and tools.
- `build/sw/host/test_uio`: Linux UIO regression executable.

Switching from Windows-generated simulation binaries to Linux initially
failed because VVP embeds platform-specific plugin paths. A forced rebuild
resolved it. Use `make -B test` when switching operating systems in this
checkout; do not treat an existing `.vvp` file as portable.

The trained model remains `model/weights/motorsentinel_ae_v1.json`, with
SHA-256 `ffe0101752166120e13f35ce9fd234bc32b2f8cd18c7355d1fa0030ed4c08ca2`.
Its exported model-image CRC is `32253a25`. These results use deterministic
synthetic data and establish simulation/software behavior only.

### Remaining gates before board integration

1. **Find or install Libero SoC 2025.2 and verify its license.** Searches
   of Windows installation records, Start Menu/Desktop shortcuts, the
   accessible C: filesystem and WSL's PATH/`/opt` found no executable.
   `scripts/run_libero.ps1` stopped with `libero.exe not found`.
   This does not establish whether software exists on another machine or
   unavailable drive. No license checkout has been attempted. Use the
   [official 2025.2 download instructions](https://onlinedocs.microchip.com/oxy/GUID-CDD7E62D-AEEC-40F5-B51D-176235329C71-en-US-3/GUID-A5B1BC3B-A675-4281-B5EA-CC73BC0314F9.html)
   and [license installation guide](https://ww1.microchip.com/downloads/aemDocuments/documents/FPGA/swdocs/libero/Libero_Installation_Licensing_Setup_User_Guide_2025_2.pdf).
   Confirm that synthesis and place and route can check out the features
   needed for MPFS250T, then run `scripts/run_libero.ps1 -Libero <path>`.
2. **Complete local cross checks once the Linux tools are available.** The
   attempted install of `gcc-riscv64-linux-gnu`, `qemu-user` and
   `device-tree-compiler` stalled on repository connections and was stopped
   before package installation. The CI workflow includes these checks, but
   its edited version has not been run remotely. Use a separate build
   directory for static QEMU binaries and dynamic target tools.
3. **Resolve the submitted diagram link with the organizers.** The draft
   is ready for the team lead. Keep the original and development PDFs
   preserved while obtaining guidance.
4. **Confirm kit delivery and bench components.** The schedule assumes
   December 10 delivery. Verify ADXL345, guarded low-voltage motor, driver,
   supply, RP2040 and signal-observation tools before wiring.
5. **Bring up the official reference design before the full core.** Confirm
   the device marking, successful reference-design programming and Linux
   boot. Then prove one small fabric peripheral's register read/write.
   Record the actual APB range, interrupt source, clock/reset, pins and I/O
   voltages from the generated design. The current APB address and example
   PLIC source are provisional.
6. **Verify motor-disable electrically before powering a motor.** Confirm
   the external pull-down/driver and observe that reset, configuration and
   an unpowered FPGA all leave the output disabled. Demonstrate deliberate
   re-arm after a latched trip.

Retain the 16 -> 8 -> 16 model and single 50 MHz domain through first board
integration. Timing, utilization, power, held-out real-data performance and
physical fault-to-output response remain measurement tasks.

### Repeat the software checks

From Linux/WSL at the repository root:

```sh
make -B test
make -C sw all BUILD=../build/sw/linux
make -C sw all CROSS_COMPILE=riscv64-linux-gnu-
make -C sw test CROSS_COMPILE=riscv64-linux-gnu- BUILD=../build/sw/riscv64-static LDFLAGS=-static
qemu-riscv64 build/sw/riscv64-static/test_baseline build
make -C sw uio-test CROSS_COMPILE=riscv64-linux-gnu- BUILD=../build/sw/riscv64-static LDFLAGS=-static RUNNER=qemu-riscv64
make -C sw dtbo PLIC_IRQ=0x80
```

The final command is a syntax check with an example interrupt source. It is
not a deployable board configuration.

Linux sources checked for the mapping fix:
[platform mapping calculation](https://github.com/torvalds/linux/blob/v6.6/drivers/uio/uio_pdrv_genirq.c#L193-L197),
[UIO physical mmap size check](https://github.com/torvalds/linux/blob/v6.6/drivers/uio/uio.c#L689-L701),
[UIO userspace contract](https://www.kernel.org/doc/html/latest/driver-api/uio-howto.html).
