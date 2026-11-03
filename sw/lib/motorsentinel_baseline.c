/* CPU baseline of the MotorSentinel-RV data plane. See motorsentinel_baseline.h.
 *
 * Every operation mirrors model/features.py, model/edgematrix.py and
 * model/integrity.py. Right shifts of negative values use floor_shift() so
 * the result does not depend on the compiler's implementation-defined
 * behavior for signed shifts. */

#include "motorsentinel_baseline.h"

#include <string.h>

/* floor(value / 2^shift) for any sign. */
static int64_t floor_shift(int64_t value, unsigned shift)
{
    uint64_t magnitude;

    if (value >= 0)
        return value >> shift;
    magnitude = (uint64_t)(-value);
    return -(int64_t)((magnitude + ((UINT64_C(1) << shift) - 1u)) >> shift);
}

static int64_t round_shift(int64_t value, unsigned shift)
{
    if (shift == 0)
        return value;
    return floor_shift(value + (INT64_C(1) << (shift - 1u)), shift);
}

static int8_t sat8(int64_t value)
{
    if (value > 127)
        return 127;
    if (value < -128)
        return -128;
    return (int8_t)value;
}

/* ------------------------------------------------------------------ */
/* Model image                                                         */
/* ------------------------------------------------------------------ */

enum {
    OFFSET_BASE = 1,
    NORM_BASE = 17,
    W1_BASE = 33,
    W2_BASE = 65,
    B1_BASE = 97,
    B2_BASE = 105,
    SHIFT_WORD = 121
};

static int8_t image_byte(const uint32_t *image, unsigned base, unsigned index)
{
    return (int8_t)(uint8_t)(image[base + index / 4u] >> (8u * (index % 4u)));
}

static bool bias_in_range(uint32_t word)
{
    uint32_t top = word >> 24;
    return top == 0x00u || top == 0xffu;
}

int msrv_ae_from_image(msrv_ae_model *model,
                       const uint32_t image[MSRV_MODEL_IMAGE_WORDS])
{
    unsigned i;
    unsigned j;

    if (image[0] != MSRV_MODEL_FORMAT_WORD)
        return -1;
    for (i = 0; i < MSRV_AE_INPUTS; i++) {
        uint32_t norm = image[NORM_BASE + i];
        model->offset[i] = (int32_t)image[OFFSET_BASE + i];
        model->scale[i] = (int16_t)(uint16_t)norm;
        model->norm_shift[i] = (uint8_t)((norm >> 16) & 0x3fu);
        if ((norm >> 22) != 0 || model->norm_shift[i] > 47)
            return -1;
    }
    for (j = 0; j < MSRV_AE_HIDDEN; j++)
        for (i = 0; i < MSRV_AE_INPUTS; i++)
            model->w1[j][i] = image_byte(image, W1_BASE, j * MSRV_AE_INPUTS + i);
    for (i = 0; i < MSRV_AE_INPUTS; i++)
        for (j = 0; j < MSRV_AE_HIDDEN; j++)
            model->w2[i][j] = image_byte(image, W2_BASE, i * MSRV_AE_HIDDEN + j);
    for (j = 0; j < MSRV_AE_HIDDEN; j++) {
        if (!bias_in_range(image[B1_BASE + j]))
            return -1;
        model->b1[j] = (int32_t)image[B1_BASE + j];
    }
    for (i = 0; i < MSRV_AE_INPUTS; i++) {
        if (!bias_in_range(image[B2_BASE + i]))
            return -1;
        model->b2[i] = (int32_t)image[B2_BASE + i];
    }
    model->s1 = (uint8_t)(image[SHIFT_WORD] & 0x3fu);
    model->s2 = (uint8_t)((image[SHIFT_WORD] >> 8) & 0x3fu);
    if ((image[SHIFT_WORD] & UINT32_C(0xffffc0c0)) != 0 || model->s1 > 24 ||
        model->s2 > 24)
        return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Features                                                            */
/* ------------------------------------------------------------------ */

void msrv_window_features(const int16_t *xyz, int32_t features[MSRV_AE_INPUTS])
{
    static const unsigned half_lengths[4] = { 1, 2, 4, 8 };
    int64_t sums[3] = { 0, 0, 0 };
    int64_t energies[3] = { 0, 0, 0 };
    int32_t minima[3] = { 32767, 32767, 32767 };
    int32_t maxima[3] = { -32768, -32768, -32768 };
    int64_t haar[4] = { 0, 0, 0, 0 };
    unsigned n;
    unsigned a;
    unsigned band;

    for (n = 0; n < MSRV_WINDOW; n++) {
        for (a = 0; a < 3; a++) {
            int32_t v = xyz[3 * n + a];
            sums[a] += v;
            energies[a] += (int64_t)v * v;
            if (v < minima[a])
                minima[a] = v;
            if (v > maxima[a])
                maxima[a] = v;
        }
    }

    for (a = 0; a < 3; a++) {
        int crossings = 0;
        int previous = 0;  /* 0 = none, -1 negative, +1 positive */

        features[a] = (int32_t)floor_shift(sums[a], 8);
        features[3 + a] = (int32_t)(energies[a] >> 8);
        features[6 + a] = maxima[a] - minima[a];
        for (n = 0; n < MSRV_WINDOW; n++) {
            int64_t centered = (int64_t)MSRV_WINDOW * xyz[3 * n + a] - sums[a];
            int sign;
            if (centered == 0)
                continue;
            sign = centered < 0 ? -1 : 1;
            if (previous != 0 && sign != previous)
                crossings++;
            previous = sign;
        }
        features[9 + a] = crossings;
    }

    for (band = 0; band < 4; band++) {
        unsigned half = half_lengths[band];
        unsigned block;
        for (block = 0; block < MSRV_WINDOW; block += 2u * half) {
            for (a = 0; a < 3; a++) {
                int64_t first = 0;
                int64_t second = 0;
                for (n = 0; n < half; n++) {
                    first += xyz[3 * (block + n) + a];
                    second += xyz[3 * (block + half + n) + a];
                }
                haar[band] += (first - second) * (first - second);
            }
        }
    }
    /* Low-to-high band order; divide by 2 * 256 * (2L). */
    features[12] = (int32_t)(haar[3] >> 13);
    features[13] = (int32_t)(haar[2] >> 12);
    features[14] = (int32_t)(haar[1] >> 11);
    features[15] = (int32_t)(haar[0] >> 10);
}

/* ------------------------------------------------------------------ */
/* INT8 normalizer and autoencoder                                     */
/* ------------------------------------------------------------------ */

uint32_t msrv_ae_infer(const msrv_ae_model *model,
                       const int32_t features[MSRV_AE_INPUTS],
                       int8_t q_out[MSRV_AE_INPUTS], int8_t h_out[MSRV_AE_HIDDEN],
                       int8_t y_out[MSRV_AE_INPUTS])
{
    int8_t q[MSRV_AE_INPUTS];
    int8_t h[MSRV_AE_HIDDEN];
    int8_t y[MSRV_AE_INPUTS];
    uint32_t score = 0;
    unsigned i;
    unsigned j;

    for (i = 0; i < MSRV_AE_INPUTS; i++) {
        int64_t centered = (int64_t)features[i] - model->offset[i];
        q[i] = sat8(round_shift(centered * model->scale[i], model->norm_shift[i]));
    }
    for (j = 0; j < MSRV_AE_HIDDEN; j++) {
        int64_t acc = model->b1[j];
        int64_t value;
        for (i = 0; i < MSRV_AE_INPUTS; i++)
            acc += (int32_t)model->w1[j][i] * q[i];
        value = round_shift(acc, model->s1);
        h[j] = sat8(value < 0 ? 0 : value);
    }
    for (i = 0; i < MSRV_AE_INPUTS; i++) {
        int64_t acc = model->b2[i];
        int diff;
        for (j = 0; j < MSRV_AE_HIDDEN; j++)
            acc += (int32_t)model->w2[i][j] * h[j];
        y[i] = sat8(round_shift(acc, model->s2));
        diff = (int)y[i] - (int)q[i];
        score += (uint32_t)(diff < 0 ? -diff : diff);
    }
    if (q_out)
        memcpy(q_out, q, sizeof(q));
    if (h_out)
        memcpy(h_out, h, sizeof(h));
    if (y_out)
        memcpy(y_out, y, sizeof(y));
    return score;
}

/* ------------------------------------------------------------------ */
/* Sensor-integrity monitor                                            */
/* ------------------------------------------------------------------ */

#define TABLE_VALID UINT32_C(0x80000000)

static uint32_t rotl32(uint32_t value, unsigned amount)
{
    amount &= 31u;
    return amount ? (value << amount) | (value >> (32u - amount)) : value;
}

static uint32_t mix_sample(int16_t x, int16_t y, int16_t z)
{
    uint32_t ux = (uint16_t)x;
    uint32_t uy = (uint16_t)y;
    uint32_t uz = (uint16_t)z;
    return ((ux << 16) | uy) ^ rotl32((uz << 16) | (uz ^ 0xa5c3u), 7);
}

static uint32_t magnitude(int32_t value)
{
    return (uint32_t)(value < 0 ? -value : value);
}

void msrv_integrity_init(msrv_integrity *monitor, uint16_t range_limit,
                         uint16_t slew_limit, uint8_t frozen_limit,
                         uint8_t replay_threshold)
{
    memset(monitor, 0, sizeof(*monitor));
    monitor->range_limit = range_limit;
    monitor->slew_limit = slew_limit;
    monitor->frozen_limit = frozen_limit;
    monitor->replay_threshold = replay_threshold;
}

uint32_t msrv_integrity_push(msrv_integrity *monitor, int16_t x, int16_t y,
                             int16_t z)
{
    const int32_t sample[3] = { x, y, z };
    uint32_t events = 0;
    uint32_t word;
    uint32_t outgoing;
    unsigned a;
    bool same;

    for (a = 0; a < 3; a++) {
        if (monitor->range_limit && magnitude(sample[a]) > monitor->range_limit)
            events |= MSRV_INTEGRITY_RANGE;
        if (monitor->have_previous && monitor->slew_limit &&
            magnitude(sample[a] - monitor->previous[a]) > monitor->slew_limit)
            events |= MSRV_INTEGRITY_SLEW;
    }

    same = monitor->have_previous && monitor->previous[0] == x &&
           monitor->previous[1] == y && monitor->previous[2] == z;
    if (!same)
        monitor->run_length = 1;
    else if (monitor->run_length < 255)
        monitor->run_length++;
    if (monitor->frozen_limit && monitor->run_length >= monitor->frozen_limit)
        events |= MSRV_INTEGRITY_FROZEN;
    monitor->previous[0] = x;
    monitor->previous[1] = y;
    monitor->previous[2] = z;
    monitor->have_previous = true;

    /* Cyclic-polynomial rolling hash over the last 16 samples. */
    word = mix_sample(x, y, z);
    outgoing = monitor->history[monitor->index % 16u];
    monitor->history[monitor->index % 16u] = word;
    monitor->rolling = rotl32(monitor->rolling, 1) ^ word ^ rotl32(outgoing, 16);

    if (monitor->index >= 15u) {
        uint32_t slot = monitor->rolling & (MSRV_REPLAY_TABLE - 1u);
        uint32_t entry = TABLE_VALID | (monitor->rolling >> 10);
        if (monitor->table[slot] == entry)
            monitor->block_hits++;
        monitor->table[slot] = entry;
    }
    if (monitor->index % MSRV_HOP == MSRV_HOP - 1u) {
        monitor->last_block_hits = monitor->block_hits;
        if (monitor->replay_threshold &&
            monitor->block_hits >= monitor->replay_threshold)
            events |= MSRV_INTEGRITY_REPLAY;
        monitor->block_hits = 0;
    }
    monitor->index++;
    return events;
}

/* ------------------------------------------------------------------ */
/* Streaming pipeline and policy                                       */
/* ------------------------------------------------------------------ */

void msrv_baseline_init(msrv_baseline *baseline, const msrv_ae_model *model,
                        uint32_t threshold, uint8_t confirm,
                        uint16_t range_limit, uint16_t slew_limit,
                        uint8_t frozen_limit, uint8_t replay_threshold)
{
    memset(baseline, 0, sizeof(*baseline));
    baseline->model = *model;
    baseline->threshold = threshold;
    baseline->confirm = confirm ? confirm : 1u;  /* as the RTL policy */
    msrv_integrity_init(&baseline->integrity, range_limit, slew_limit,
                        frozen_limit, replay_threshold);
}

static void trip(msrv_baseline *baseline, uint32_t fault, msrv_baseline_step *step)
{
    baseline->fault_vector |= fault;
    if (!baseline->tripped) {
        baseline->tripped = true;
        baseline->trip_sample = baseline->samples;
        step->tripped_now = true;
    }
}

void msrv_baseline_push(msrv_baseline *baseline, int16_t x, int16_t y,
                        int16_t z, msrv_baseline_step *step)
{
    unsigned slot = baseline->samples % MSRV_WINDOW;

    memset(step, 0, sizeof(*step));
    baseline->ring[slot][0] = x;
    baseline->ring[slot][1] = y;
    baseline->ring[slot][2] = z;
    baseline->samples++;

    step->events = msrv_integrity_push(&baseline->integrity, x, y, z);
    if (step->events) {
        baseline->integrity_events |= step->events;
        trip(baseline, MSRV_FAULT_PHYSICAL, step);
    }

    /* A window closes on sample 256 and every 128 samples after it. */
    if (baseline->samples >= MSRV_WINDOW && baseline->samples % MSRV_HOP == 0) {
        int16_t window[3 * MSRV_WINDOW];
        int32_t features[MSRV_AE_INPUTS];
        unsigned n;

        /* Oldest sample first: the ring slot after the newest one. */
        for (n = 0; n < MSRV_WINDOW; n++) {
            unsigned source = (baseline->samples + n) % MSRV_WINDOW;
            window[3 * n + 0] = baseline->ring[source][0];
            window[3 * n + 1] = baseline->ring[source][1];
            window[3 * n + 2] = baseline->ring[source][2];
        }
        msrv_window_features(window, features);
        step->window = true;
        step->score = msrv_ae_infer(&baseline->model, features, NULL, NULL, NULL);
        baseline->last_score = step->score;
        baseline->windows++;
        if (step->score > baseline->threshold) {
            baseline->consecutive++;
            if (baseline->consecutive >= baseline->confirm)
                trip(baseline, MSRV_FAULT_ANOMALY, step);
        } else {
            baseline->consecutive = 0;
        }
    }
}
