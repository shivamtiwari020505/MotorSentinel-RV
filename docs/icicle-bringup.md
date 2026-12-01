# First Icicle register-access build

This stage adds `motorsentinel_bringup_apb` to the official Icicle reference
design. It proves a small Linux-to-fabric register interface before the full
sensor/model/motor core is integrated. It has no sensor or motor ports and
uses polling without a fabric interrupt.

**Status:** RTL simulation, host CLI tests, build-runner tests and isolated
reference preparation passed. Actual Libero generation, DRC, synthesis,
place and route, timing, device-tree compilation for this new node and board
execution remain unverified locally. Tcl tests stub the Libero boundary;
they establish script sequencing, not vendor-tool acceptance.

## Pinned inputs and build

- Libero SoC 2025.2, production MPFS250T / FCVG484.
- Official reference tag `v2026.04`, commit
  `fd0aebb95776a726d3dc6d42c0dd7d0bec89d798`.
- Slot 6 of `FIC_3_0x4000_0xxx`, expected address `0x40000600`.
- `FIC_3_PERIPHERALS:PCLK` and `PRESETN`, inherited from the reference
  design's 50 MHz FIC3 and reset-controller path.

Fetch the reference once (already present in this workspace):

```sh
git clone --depth 1 --branch v2026.04 https://github.com/polarfire-soc/icicle-kit-reference-design.git build/vendor/icicle-kit-reference-design
python tools/fpga_build.py --target icicle-bringup --prepare-only
```

The preparation command verifies the reference commit and relevant upstream
assumptions, then creates an independent local reference clone in a fresh
run directory. It preserves the original checkout. The upstream flow writes
generated MSS files into its source tree, which is why this isolation matters.

After installing and licensing Libero, first build the complete standalone
data plane, then the small reference-design integration:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\run_libero.ps1 -Libero "C:\Microchip\Libero_SoC_2025.2\Designer\bin\libero.exe"
powershell -ExecutionPolicy Bypass -File .\scripts\run_libero.ps1 -Target icicle-bringup -Libero "C:\Microchip\Libero_SoC_2025.2\Designer\bin\libero.exe"
```

Use the actual installed executable path. The same runner is available on
Linux as `python3 tools/fpga_build.py --target icicle-bringup --libero <path>`.
Each invocation creates a new run, rather than resuming a prepared run.

The integration Tcl enables slot 6, instantiates the small peripheral,
connects its clock/reset, and requires strict memory-map/data-width DRC.
It runs synthesis, place and route and timing analysis. It does not program
the board or update HSS. Upstream IP versions are resolved by the reference
flow's catalog requests; retain generated component versions with the build
evidence. A pinned Git revision alone does not pin the installed IP catalog.

Check the generated memory map, DRC results, timing constraints and timing
reports before creating programming data. The standalone top's automatically
placed pins are not an Icicle wiring definition. Follow the reference design's
programming flow only after reviewing the generated board project and the
kit's actual silicon revision.

## Register contract

All accesses are aligned 32-bit APB3 transfers; CoreAPB3 selects the 256-byte
slot and the peripheral decodes its low address byte.

| Offset | Register | Behavior |
| --- | --- | --- |
| `0x00` | ID | Read-only `0x4d53b001`, bring-up ABI v1 |
| `0x04` | Scratch | Read/write; reset to zero |
| `0x08` | Clock count | Read-only, increments every PCLK; wraps at 32 bits |
| `0x0c` | Scratch write count | Read-only, increments on each completed scratch write; wraps |

Reset clears the counters and scratch register. Undefined reads return zero;
writes to undefined, unaligned or read-only offsets have no effect.

## Linux check after programming

Build `make -C sw all` natively, or use `CROSS_COMPILE=riscv64-linux-gnu-`.
Compile the polling-only node with `make -C sw bringup-dtbo`. Confirm the
address and the board image's overlay-loading procedure before loading it.
The bring-up node and the full-core node claim the same slot and must not
be enabled together.

Bind `uio_pdrv_genirq` with the compatible string
`shivamtiwari020505,motorsentinel-bringup`. Locate the UIO device whose sysfs
name is `motorsentinel-bringup`, then run:

```sh
msrv_bringup /dev/uioN
```

The utility checks the ID before writing, tests 64 walking-one/zero patterns,
restores the scratch value, checks the write counter and observes the clock
counter advancing. Run one instance at a time. It reports pass/fail and exits
nonzero on failure. Clock increments observed across Linux sleep are not a
calibrated frequency measurement. This check must pass before using the
full-core software; `msrvctl` is not the bring-up peripheral's application.

## Verification commands

```sh
python3 -m unittest discover -s tests -v
make -B bringup-test
make -C sw all
```

Tcl script tests require `tclsh`; CI installs Tcl. The RTL bench checks 155
conditions. Seven CLI cases cover successful access, counter wrap, wrong
device ID, failed mapping, stuck data/clock and duplicate writes.

Official inputs:
[reference release](https://github.com/polarfire-soc/icicle-kit-reference-design/releases/tag/v2026.04),
[Libero 2025.2 download instructions](https://onlinedocs.microchip.com/oxy/GUID-CDD7E62D-AEEC-40F5-B51D-176235329C71-en-US-3/GUID-A5B1BC3B-A675-4281-B5EA-CC73BC0314F9.html),
[license installation guide](https://ww1.microchip.com/downloads/aemDocuments/documents/FPGA/swdocs/libero/Libero_Installation_Licensing_Setup_User_Guide_2025_2.pdf).
