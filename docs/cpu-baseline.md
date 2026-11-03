# CPU baseline

The proposal promises a CPU-versus-FPGA comparison. The CPU side is a C
implementation of the same data plane, built to run on the PolarFire SoC's
RISC-V application cores. It computes exactly what the fabric computes:

| Stage | C function | Reference |
| --- | --- | --- |
| Range, slew, frozen and replay checks per sample | `msrv_integrity_push` | `model/integrity.py` |
| 16 features per 256-sample window | `msrv_window_features` | `model/features.py` |
| INT8 normalizer and 16 -> 8 -> 16 autoencoder | `msrv_ae_infer` | `model/edgematrix.py` |
| Anomaly confirmation and integrity trips | `msrv_baseline_push` | `tools/generate_system_vectors.py` |

The baseline decodes the same 492-byte model file that `msrvctl load` writes
into the FPGA, with the same validation, so both sides always run an
identical model. Bus-protocol checks (NACK storms, stuck lines) need the I2C
pins and exist only in the fabric.

Sources: `sw/include/motorsentinel_baseline.h`,
`sw/lib/motorsentinel_baseline.c`, `sw/tools/msrv_bench.c`.

## Bit-exactness

`sw/tests/test_baseline.c` checks the baseline against the golden vectors
that also verify the RTL:

| Check | Result |
| --- | --- |
| Feature values (7 overlapping windows, signed extremes, all Haar bands) | 112 of 112 exact |
| Inference: q, h, y and score for 96 random and extreme vectors | all exact |
| Nine attack scenarios: every window score, integrity events, fault vector and trip sample | 189 scores exact; all 8 data-level decisions identical to the RTL |
| Model image decode and range validation | matches the hardware commit |

The ninth scenario, the I2C NACK storm, is a bus attack. The CPU baseline
correctly sees healthy data there, which illustrates why the protocol guard
has to live next to the pins.

CI compiles the baseline for `riscv64-linux-gnu` and runs the same test as a
RISC-V binary under QEMU, so the RISC-V build is checked to make identical
decisions.

## Measuring on the Icicle Kit

```sh
make -C sw CROSS_COMPILE=riscv64-linux-gnu-     # builds msrv_bench
python3 tools/export_model_bin.py               # build/motorsentinel_ae_v1.bin
python3 tools/generate_system_vectors.py        # build/system_samples.hex
# copy msrv_bench and both files to the board, then:
./msrv_bench motorsentinel_ae_v1.bin system_samples.hex 20
```

On Linux, `msrv_bench` times every sample and every window-closing sample
with `CLOCK_MONOTONIC`, and reports mean, minimum and **maximum**. The
maximum is the number that matters for a safety response, because the CPU
path is subject to scheduling, cache and interrupt jitter. The FPGA path is
fixed at 348 cycles (6.96 us at 50 MHz) from the window-closing sample to
the safety decision.

To fill in the comparison:

| Metric | FPGA fabric | U54 CPU baseline |
| --- | --- | --- |
| Window-closing sample to decision, worst case | 6.96 us (RTL simulation; fixed) | measure with `msrv_bench` |
| Variation | none: fixed cycle count | measure (max minus min) |
| Depends on Linux scheduling | no | yes |
| Bus-protocol attack detection | yes | no |
| Energy per window | measure with the PAC1934 | measure with the PAC1934 |

No CPU timing is claimed until it has been measured on the board. A desktop
x86 processor is much faster than the U54 cores and is not a stand-in.
