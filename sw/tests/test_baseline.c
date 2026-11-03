/*
 * Bit-exactness tests of the CPU baseline against the golden vectors that
 * also verify the RTL (tools/generate_feature_vectors.py and
 * tools/generate_system_vectors.py).
 *
 *   test_baseline <build_dir>
 */

#include "motorsentinel_baseline.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_WORDS 32768
#define MAX_SAMPLES 32768
#define MANIFEST_WORDS 10
#define NONE UINT32_C(0xffffffff)

static int checks;
static int failures;

static void check(int condition, const char *message)
{
    checks++;
    if (!condition) {
        failures++;
        printf("FAIL: %s\n", message);
    }
}

static size_t read_words(const char *dir, const char *name, uint32_t *out, size_t max)
{
    char path[512];
    char line[64];
    size_t count = 0;
    FILE *file;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    file = fopen(path, "r");
    if (!file) {
        fprintf(stderr, "cannot open %s\n", path);
        exit(2);
    }
    while (count < max && fgets(line, sizeof(line), file))
        if (line[0] != '\n')
            out[count++] = (uint32_t)strtoul(line, NULL, 16);
    fclose(file);
    return count;
}

/* 12 hex digits per line: X, Y, Z as 16-bit two's complement. */
static size_t read_samples(const char *dir, const char *name, int16_t (*out)[3], size_t max)
{
    char path[512];
    char line[64];
    size_t count = 0;
    FILE *file;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    file = fopen(path, "r");
    if (!file) {
        fprintf(stderr, "cannot open %s\n", path);
        exit(2);
    }
    while (count < max && fgets(line, sizeof(line), file)) {
        unsigned long long packed;
        if (sscanf(line, "%llx", &packed) != 1)
            continue;
        out[count][0] = (int16_t)(uint16_t)(packed >> 32);
        out[count][1] = (int16_t)(uint16_t)(packed >> 16);
        out[count][2] = (int16_t)(uint16_t)packed;
        count++;
    }
    fclose(file);
    return count;
}

static uint32_t words[MAX_WORDS];
static uint32_t expected[MAX_WORDS];
static int16_t samples[MAX_SAMPLES][3];

static void test_features(const char *dir)
{
    size_t count = read_samples(dir, "feature_samples.hex", samples, MAX_SAMPLES);
    size_t expected_words = read_words(dir, "feature_expected.hex", expected, MAX_WORDS);
    size_t windows = 0;
    size_t start;
    int mismatches = 0;

    for (start = 0; start + MSRV_WINDOW <= count; start += MSRV_HOP) {
        int32_t features[MSRV_AE_INPUTS];
        unsigned i;
        msrv_window_features(&samples[start][0], features);
        for (i = 0; i < MSRV_AE_INPUTS; i++)
            if ((uint32_t)features[i] != expected[windows * MSRV_AE_INPUTS + i])
                mismatches++;
        windows++;
    }
    check(windows * MSRV_AE_INPUTS == expected_words && mismatches == 0,
          "features match the Python/RTL contract");
    printf("PASS-INFO: %zu feature windows, %zu values compared\n", windows,
           windows * MSRV_AE_INPUTS);
}

static void test_inference(const char *dir, const msrv_ae_model *model)
{
    size_t feature_words = read_words(dir, "inference_features.hex", words, MAX_WORDS);
    size_t vectors = feature_words / MSRV_AE_INPUTS;
    int mismatches = 0;
    size_t v;

    read_words(dir, "inference_expected.hex", expected, MAX_WORDS);
    for (v = 0; v < vectors; v++) {
        int32_t features[MSRV_AE_INPUTS];
        int8_t q[MSRV_AE_INPUTS];
        int8_t h[MSRV_AE_HIDDEN];
        int8_t y[MSRV_AE_INPUTS];
        const uint32_t *want = &expected[v * 11];
        uint32_t score;
        unsigned i;

        for (i = 0; i < MSRV_AE_INPUTS; i++)
            features[i] = (int32_t)words[v * MSRV_AE_INPUTS + i];
        score = msrv_ae_infer(model, features, q, h, y);
        if (score != want[0])
            mismatches++;
        for (i = 0; i < MSRV_AE_INPUTS; i++) {
            if ((uint8_t)q[i] != (uint8_t)(want[1 + i / 4] >> (8 * (i % 4))))
                mismatches++;
            if ((uint8_t)y[i] != (uint8_t)(want[7 + i / 4] >> (8 * (i % 4))))
                mismatches++;
        }
        for (i = 0; i < MSRV_AE_HIDDEN; i++)
            if ((uint8_t)h[i] != (uint8_t)(want[5 + i / 4] >> (8 * (i % 4))))
                mismatches++;
    }
    check(vectors == 96 && mismatches == 0,
          "q, h, y and score match for 96 random and extreme vectors");
    printf("PASS-INFO: %zu inference vectors compared\n", vectors);
}

static void test_scenarios(const char *dir, const msrv_ae_model *model)
{
    uint32_t config[6];
    uint32_t manifest[9 * MANIFEST_WORDS];
    size_t scenario_count;
    size_t sample_base = 0;
    size_t score_base = 0;
    size_t s;

    read_words(dir, "system_config.hex", config, 6);
    scenario_count = config[4];
    read_words(dir, "system_manifest.hex", manifest, 9 * MANIFEST_WORDS);
    read_samples(dir, "system_samples.hex", samples, MAX_SAMPLES);
    read_words(dir, "system_scores.hex", expected, MAX_WORDS);

    printf("\nScenario   Windows  Scores   TripSample  Faults  Integrity  CPU baseline\n");
    for (s = 0; s < scenario_count; s++) {
        const uint32_t *m = &manifest[s * MANIFEST_WORDS];
        char name[9];
        char trip_text[16];
        msrv_baseline baseline;
        uint32_t window = 0;
        int score_mismatches = 0;
        uint32_t n;
        bool bus_fault = m[4] != NONE;  /* NACK storm: needs the I2C pins */
        uint32_t want_trip = bus_fault ? NONE : m[6];
        uint32_t want_faults = m[7] & ~MSRV_FAULT_NACK_LIMIT;
        bool ok;
        int i;

        for (i = 0; i < 4; i++) {
            name[i] = (char)(m[0] >> (24 - 8 * i));
            name[4 + i] = (char)(m[1] >> (24 - 8 * i));
        }
        name[8] = '\0';

        msrv_baseline_init(&baseline, model, config[1], (uint8_t)config[5],
                           (uint16_t)config[2], (uint16_t)(config[2] >> 16),
                           (uint8_t)config[3], (uint8_t)(config[3] >> 8));
        for (n = 0; n < m[2]; n++) {
            msrv_baseline_step step;
            const int16_t *x = samples[sample_base + n];
            msrv_baseline_push(&baseline, x[0], x[1], x[2], &step);
            if (step.window) {
                if (step.score != expected[score_base + window])
                    score_mismatches++;
                window++;
            }
        }
        ok = window == m[5] && score_mismatches == 0 &&
             (baseline.tripped ? baseline.trip_sample : NONE) == want_trip &&
             baseline.fault_vector == want_faults &&
             baseline.integrity_events == (m[8] & 0xfu);
        check(ok, "scenario decisions match the RTL expectations");
        if (baseline.tripped)
            snprintf(trip_text, sizeof(trip_text), "%u", baseline.trip_sample);
        else
            snprintf(trip_text, sizeof(trip_text), "none");
        printf("%s  %7u  %-7s  %10s  0x%03x  0x%x        %s%s\n", name, window,
               score_mismatches ? "DIFF" : "exact", trip_text,
               (unsigned)baseline.fault_vector,
               (unsigned)baseline.integrity_events, ok ? "PASS" : "FAIL",
               bus_fault ? " (bus fault: FPGA pins only)" : "");
        sample_base += m[2];
        score_base += m[5];
    }
}

int main(int argc, char **argv)
{
    msrv_ae_model model;
    const char *dir = argc > 1 ? argv[1] : "build";
    uint32_t image[MSRV_MODEL_IMAGE_WORDS];

    read_words(dir, "model_image.hex", image, MSRV_MODEL_IMAGE_WORDS);
    check(msrv_ae_from_image(&model, image) == 0, "model image decodes and validates");
    image[121] |= 0x3fu;  /* s1 = 63: out of range */
    {
        msrv_ae_model rejected;
        check(msrv_ae_from_image(&rejected, image) != 0,
              "out-of-range layer shift is rejected like the hardware");
    }

    test_features(dir);
    test_inference(dir, &model);
    test_scenarios(dir, &model);

    printf("\n%s: CPU baseline %d of %d checks bit-exact with Python and RTL\n",
           failures ? "FAIL" : "PASS", checks - failures, checks);
    return failures ? 1 : 0;
}
