#ifndef MOTORSENTINEL_BASELINE_H
#define MOTORSENTINEL_BASELINE_H

/*
 * CPU baseline of the MotorSentinel-RV data plane.
 *
 * A pure-C, integer-only implementation of the sensor-integrity monitor, the
 * 16-feature extractor, the INT8 normalizer and autoencoder, and the
 * anomaly/integrity part of the safety policy. It is bit-exact with the
 * Python references in model/ and therefore with the RTL, and it uses the
 * same 122-word model image the FPGA loads. It exists to measure what the
 * same work costs on the PolarFire SoC RISC-V cores.
 *
 * Bus-protocol checks (NACK storms, stuck lines) need the I2C pins and are
 * not part of the baseline.
 */

#include <stdbool.h>
#include <stdint.h>

#include "motorsentinel_regs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MSRV_WINDOW 256u
#define MSRV_HOP 128u
#define MSRV_AE_INPUTS 16u
#define MSRV_AE_HIDDEN 8u
#define MSRV_REPLAY_TABLE 1024u

typedef struct msrv_ae_model {
    int32_t offset[MSRV_AE_INPUTS];
    int16_t scale[MSRV_AE_INPUTS];
    uint8_t norm_shift[MSRV_AE_INPUTS];
    int8_t w1[MSRV_AE_HIDDEN][MSRV_AE_INPUTS];
    int32_t b1[MSRV_AE_HIDDEN];
    int8_t w2[MSRV_AE_INPUTS][MSRV_AE_HIDDEN];
    int32_t b2[MSRV_AE_INPUTS];
    uint8_t s1;
    uint8_t s2;
} msrv_ae_model;

/* Decodes and validates an image exactly as the hardware commit does.
 * Returns 0, or -1 for a format or range error. */
int msrv_ae_from_image(msrv_ae_model *model,
                       const uint32_t image[MSRV_MODEL_IMAGE_WORDS]);

/* Features of one 256-sample window, in model/features.py order. xyz holds
 * 3 * MSRV_WINDOW interleaved samples: x0, y0, z0, x1, ... */
void msrv_window_features(const int16_t *xyz, int32_t features[MSRV_AE_INPUTS]);

/* Returns the 12-bit L1 score; q, h and y may be NULL. */
uint32_t msrv_ae_infer(const msrv_ae_model *model,
                       const int32_t features[MSRV_AE_INPUTS],
                       int8_t q[MSRV_AE_INPUTS], int8_t h[MSRV_AE_HIDDEN],
                       int8_t y[MSRV_AE_INPUTS]);

typedef struct msrv_integrity {
    uint16_t range_limit;
    uint16_t slew_limit;
    uint8_t frozen_limit;
    uint8_t replay_threshold;
    uint32_t table[MSRV_REPLAY_TABLE];  /* bit 31 valid, bits 21:0 tag */
    uint32_t history[16];
    uint32_t rolling;
    int16_t previous[3];
    bool have_previous;
    uint8_t run_length;
    uint32_t index;
    uint32_t block_hits;
    uint32_t last_block_hits;
} msrv_integrity;

void msrv_integrity_init(msrv_integrity *monitor, uint16_t range_limit,
                         uint16_t slew_limit, uint8_t frozen_limit,
                         uint8_t replay_threshold);
/* Returns MSRV_INTEGRITY_* event bits for this sample. */
uint32_t msrv_integrity_push(msrv_integrity *monitor, int16_t x, int16_t y,
                             int16_t z);

typedef struct msrv_baseline {
    msrv_ae_model model;
    uint32_t threshold;
    uint8_t confirm;
    msrv_integrity integrity;
    int16_t ring[MSRV_WINDOW][3];
    uint32_t samples;
    uint32_t consecutive;
    uint32_t windows;
    uint32_t last_score;
    uint32_t fault_vector;      /* MSRV_FAULT_PHYSICAL / MSRV_FAULT_ANOMALY */
    uint32_t integrity_events;  /* latched MSRV_INTEGRITY_* bits */
    bool tripped;
    uint32_t trip_sample;       /* accepted-sample count at the first trip */
} msrv_baseline;

typedef struct msrv_baseline_step {
    uint32_t events;   /* integrity events of this sample */
    bool window;       /* a window closed on this sample */
    uint32_t score;    /* its score when window is true */
    bool tripped_now;  /* the policy tripped on this sample */
} msrv_baseline_step;

void msrv_baseline_init(msrv_baseline *baseline, const msrv_ae_model *model,
                        uint32_t threshold, uint8_t confirm,
                        uint16_t range_limit, uint16_t slew_limit,
                        uint8_t frozen_limit, uint8_t replay_threshold);
void msrv_baseline_push(msrv_baseline *baseline, int16_t x, int16_t y,
                        int16_t z, msrv_baseline_step *step);

#ifdef __cplusplus
}
#endif

#endif /* MOTORSENTINEL_BASELINE_H */
