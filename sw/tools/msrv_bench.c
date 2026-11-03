/*
 * msrv_bench: time the CPU baseline of the MotorSentinel-RV data plane.
 *
 *   msrv_bench <model.bin> <samples.hex> [passes]
 *
 * model.bin is the 492-byte file that msrvctl loads into the FPGA
 * (tools/export_model_bin.py); samples.hex holds one X/Y/Z sample per line as
 * 12 hex digits (build/system_samples.hex from tools/generate_system_vectors.py).
 * Every sample goes through the integrity monitor; every closing window also
 * runs feature extraction, normalization and the autoencoder. On Linux each
 * call is timed with CLOCK_MONOTONIC to report min / mean / max; elsewhere only
 * the mean is available.
 *
 * Run it on the Icicle Kit's U54 cores for the CPU side of the comparison;
 * numbers from other machines are not representative of PolarFire SoC.
 */

#if defined(__linux__)
#define _POSIX_C_SOURCE 199309L
#endif

#include "motorsentinel.h"
#include "motorsentinel_baseline.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__linux__)
#define FINE_CLOCK 1
static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}
#else
#define FINE_CLOCK 0
static double now_us(void)
{
    return (double)clock() * 1e6 / (double)CLOCKS_PER_SEC;
}
#endif

#if defined(__riscv)
#define ARCH "RISC-V"
#elif defined(__x86_64__) || defined(_M_X64)
#define ARCH "x86-64"
#elif defined(__aarch64__)
#define ARCH "AArch64"
#else
#define ARCH "unknown"
#endif

/* FPGA reference from the RTL regression (tb/tb_motorsentinel_core.sv). */
#define FPGA_DECISION_CYCLES 348
#define FPGA_CLOCK_MHZ 50.0

#define MAX_SAMPLES 65536

typedef struct stats {
    double total;
    double min;
    double max;
    unsigned long count;
} stats;

static void stats_add(stats *s, double value)
{
    if (s->count == 0 || value < s->min)
        s->min = value;
    if (s->count == 0 || value > s->max)
        s->max = value;
    s->total += value;
    s->count++;
}

static int16_t samples[MAX_SAMPLES][3];

int main(int argc, char **argv)
{
    unsigned char buffer[600];
    msrv_model file_model;
    msrv_ae_model model;
    msrv_baseline baseline;
    stats per_sample = { 0, 0, 0, 0 };
    stats per_window = { 0, 0, 0, 0 };
    double run_start;
    double run_us;
    size_t count = 0;
    size_t length;
    long passes;
    long pass;
    unsigned long windows = 0;
    unsigned long trips = 0;
    volatile uint32_t sink = 0;
    char line[64];
    FILE *file;

    if (argc < 3) {
        fprintf(stderr, "usage: msrv_bench <model.bin> <samples.hex> [passes]\n");
        return 2;
    }
    passes = argc > 3 ? strtol(argv[3], NULL, 10) : 20;
    if (passes < 1)
        passes = 1;

    file = fopen(argv[1], "rb");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    length = fread(buffer, 1, sizeof(buffer), file);
    fclose(file);
    if (msrv_model_parse(&file_model, buffer, length) != MSRV_OK ||
        msrv_ae_from_image(&model, file_model.image) != 0 ||
        !file_model.has_threshold) {
        fprintf(stderr, "%s: not a MotorSentinel-RV model file with threshold\n", argv[1]);
        return 1;
    }

    file = fopen(argv[2], "r");
    if (!file) {
        perror(argv[2]);
        return 1;
    }
    while (count < MAX_SAMPLES && fgets(line, sizeof(line), file)) {
        unsigned long long packed;
        if (sscanf(line, "%llx", &packed) != 1)
            continue;
        samples[count][0] = (int16_t)(uint16_t)(packed >> 32);
        samples[count][1] = (int16_t)(uint16_t)(packed >> 16);
        samples[count][2] = (int16_t)(uint16_t)packed;
        count++;
    }
    fclose(file);
    if (count < MSRV_WINDOW) {
        fprintf(stderr, "%s: need at least %u samples\n", argv[2], MSRV_WINDOW);
        return 1;
    }

    run_start = now_us();
    for (pass = 0; pass < passes; pass++) {
        size_t n;
        msrv_baseline_init(&baseline, &model, file_model.threshold, 2,
                           4000, 1024, 32, 16);
        for (n = 0; n < count; n++) {
            msrv_baseline_step step;
            double start = FINE_CLOCK ? now_us() : 0.0;
            msrv_baseline_push(&baseline, samples[n][0], samples[n][1],
                               samples[n][2], &step);
            if (FINE_CLOCK) {
                double elapsed = now_us() - start;
                if (step.window)
                    stats_add(&per_window, elapsed);
                else
                    stats_add(&per_sample, elapsed);
            }
            if (step.window) {
                windows++;
                sink ^= step.score;
            }
        }
        trips += baseline.tripped;
    }
    run_us = now_us() - run_start;

    printf("MotorSentinel-RV CPU baseline on %s\n", ARCH);
    printf("  input           %zu samples x %ld passes, %lu windows, %lu trips\n",
           count, passes, windows / (unsigned long)passes,
           trips / (unsigned long)passes);
    if (FINE_CLOCK) {
        printf("  per sample      mean %8.2f us   min %8.2f   max %8.2f  (integrity only)\n",
               per_sample.total / (double)per_sample.count, per_sample.min, per_sample.max);
        printf("  per window      mean %8.2f us   min %8.2f   max %8.2f  (integrity + features + inference)\n",
               per_window.total / (double)per_window.count, per_window.min, per_window.max);
    } else {
        printf("  mean per sample %8.3f us across all samples (coarse clock: no min/max)\n",
               run_us / (double)(count * (size_t)passes));
    }
    printf("  FPGA reference  %d cycles = %.2f us fixed, window-closing sample to "
           "safety decision (RTL simulation)\n",
           FPGA_DECISION_CYCLES, FPGA_DECISION_CYCLES / FPGA_CLOCK_MHZ);
    return sink == 0xffffffffu ? 3 : 0;
}
