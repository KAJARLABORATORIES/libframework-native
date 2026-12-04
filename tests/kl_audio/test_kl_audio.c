#include "kl_audio.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ========================================================================= */
/* Minimal Test Harness                                                      */
/* ========================================================================= */

static int g_failures = 0;

#define KL_ASSERT(cond)                                                          \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);    \
            g_failures++;                                                        \
            return;                                                              \
        }                                                                        \
    } while (0)

#define KL_ASSERT_EQ_INT(actual, expected)                                       \
    do {                                                                         \
        long long _a = (long long)(actual);                                      \
        long long _e = (long long)(expected);                                    \
        if (_a != _e) {                                                          \
            fprintf(stderr, "FAIL [%s:%d]: %s == %lld (expected %lld)\n",        \
                    __FILE__, __LINE__, #actual, _a, _e);                        \
            g_failures++;                                                        \
            return;                                                              \
        }                                                                        \
    } while (0)

static uint8_t* read_fixture_file(const char* filename, size_t* out_size)
{
    char path[1024];
    FILE* f;
    long len;
    uint8_t* buf;
    size_t nread;

    *out_size = 0;
    if (snprintf(path, sizeof(path), "%s/%s", KL_TEST_FIXTURES_DIR, filename) <= 0) {
        return NULL;
    }

#if defined(_MSC_VER)
    if (fopen_s(&f, path, "rb") != 0) {
        f = NULL;
    }
#else
    f = fopen(path, "rb");
#endif
    if (f == NULL) {
        fprintf(stderr, "Failed to open fixture: %s\n", path);
        return NULL;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }

    len = ftell(f);
    if (len <= 0) {
        fclose(f);
        return NULL;
    }

    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }

    buf = (uint8_t*)malloc((size_t)len);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }

    nread = fread(buf, 1, (size_t)len, f);
    fclose(f);

    if (nread != (size_t)len) {
        free(buf);
        return NULL;
    }

    *out_size = nread;
    return buf;
}

static double compute_rms(const float* samples, size_t sample_count)
{
    double sum_sq = 0.0;
    size_t i;

    if (sample_count == 0) {
        return 0.0;
    }

    for (i = 0; i < sample_count; ++i) {
        double v = (double)samples[i];
        sum_sq += v * v;
    }
    return sqrt(sum_sq / (double)sample_count);
}

static double compute_channel_rms(
    const float* interleaved,
    uint64_t frame_count,
    uint32_t channels,
    uint32_t ch)
{
    double sum_sq = 0.0;
    uint64_t i;

    if (frame_count == 0 || ch >= channels) {
        return 0.0;
    }

    for (i = 0; i < frame_count; ++i) {
        double v = (double)interleaved[i * (uint64_t)channels + (uint64_t)ch];
        sum_sq += v * v;
    }
    return sqrt(sum_sq / (double)frame_count);
}

static float make_nan(void)
{
    return strtof("NAN", NULL);
}

/* ========================================================================= */
/* Test 1: ABI Version, Null Safety, & Argument Validation                   */
/* ========================================================================= */

static void test_abi_and_validation(void)
{
    kl_audio_engine* engine = NULL;
    kl_audio_bus* bus = NULL;
    kl_audio_track* track = NULL;
    kl_audio_sample* sample = NULL;
    kl_audio_channel* channel = NULL;
    float nan_val = make_nan();
    uint8_t dummy[4] = { 1, 2, 3, 4 };

    KL_ASSERT_EQ_INT(kl_audio_abi_version(), KL_AUDIO_ABI_VERSION);

    /* NULL-safe destroys must not crash. */
    kl_audio_engine_destroy(NULL);
    kl_audio_bus_destroy(NULL);
    kl_audio_track_destroy(NULL);
    kl_audio_sample_destroy(NULL);
    kl_audio_channel_destroy(NULL);
    KL_ASSERT_EQ_INT(kl_audio_channel_is_playing(NULL), 0);

    /* Invalid args */
    KL_ASSERT_EQ_INT(kl_audio_engine_create(0, 0, 0, 1, NULL), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_engine_get_info(NULL, NULL, NULL, NULL), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(NULL, NULL, 16, NULL), KL_AUDIO_ERR_INVALID_ARG);

    KL_ASSERT_EQ_INT(kl_audio_bus_create(NULL, NULL, &bus), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_volume(NULL, 1.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pan(NULL, 0.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pitch(NULL, 1.0f), KL_AUDIO_ERR_INVALID_ARG);

    KL_ASSERT_EQ_INT(kl_audio_track_create_from_memory(NULL, NULL, dummy, sizeof(dummy), &track), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_start(NULL), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_stop(NULL), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_seek_pcm(NULL, 0), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_get_cursor_state(NULL, NULL, NULL, NULL, NULL, NULL), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_set_looping(NULL, 1), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_set_volume(NULL, 1.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_set_pan(NULL, 0.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_track_set_pitch(NULL, 1.0f), KL_AUDIO_ERR_INVALID_ARG);

    KL_ASSERT_EQ_INT(kl_audio_sample_create_from_memory(NULL, 10, &sample), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_sample_create_from_memory(dummy, 0, &sample), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_sample_get_info(NULL, NULL, NULL, NULL), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_sample_play(NULL, NULL, NULL, 1.0f, 0.0f, 1.0f, &channel), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_channel_stop(NULL), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_channel_set_volume(NULL, 1.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_channel_set_pan(NULL, 0.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_channel_set_pitch(NULL, 1.0f), KL_AUDIO_ERR_INVALID_ARG);

    /* Create engine and test NaN / out-of-range setters on bus. */
    KL_ASSERT_EQ_INT(kl_audio_engine_create(0, 0, 0, 1, &engine), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_bus_create(engine, NULL, &bus), KL_AUDIO_OK);

    KL_ASSERT_EQ_INT(kl_audio_bus_set_volume(bus, -0.5f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_volume(bus, nan_val), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pan(bus, nan_val), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pitch(bus, 0.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pitch(bus, -1.0f), KL_AUDIO_ERR_INVALID_ARG);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pitch(bus, nan_val), KL_AUDIO_ERR_INVALID_ARG);

    kl_audio_bus_destroy(bus);
    kl_audio_engine_destroy(engine);
}

/* ========================================================================= */
/* Test 2: Engine Lifecycle (No-Device Mode)                                 */
/* ========================================================================= */

static void test_engine_lifecycle(void)
{
    kl_audio_engine* engine = NULL;
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    uint32_t period_frames = 0;
    float pcm[512 * 2];
    uint64_t frames_read = 0;

    /* Default no-device configuration */
    KL_ASSERT_EQ_INT(kl_audio_engine_create(0, 0, 0, 1, &engine), KL_AUDIO_OK);
    KL_ASSERT(engine != NULL);
    KL_ASSERT_EQ_INT(
        kl_audio_engine_get_info(engine, &sample_rate, &channels, &period_frames),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(sample_rate, 48000);
    KL_ASSERT_EQ_INT(channels, 2);
    KL_ASSERT_EQ_INT(period_frames, 512);

    /* Idle engine produces silence. */
    KL_ASSERT_EQ_INT(
        kl_audio_engine_read_pcm_frames(engine, pcm, 512, &frames_read),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(frames_read, 512);
    KL_ASSERT(compute_rms(pcm, 512 * 2) < 1e-6);
    kl_audio_engine_destroy(engine);

    /* Explicit custom no-device configuration */
    engine = NULL;
    KL_ASSERT_EQ_INT(kl_audio_engine_create(44100, 2, 256, 1, &engine), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(
        kl_audio_engine_get_info(engine, &sample_rate, &channels, &period_frames),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(sample_rate, 44100);
    KL_ASSERT_EQ_INT(channels, 2);
    KL_ASSERT_EQ_INT(period_frames, 256);
    kl_audio_engine_destroy(engine);
}

/* ========================================================================= */
/* Test 3: Bus Hierarchy, Volume, Pan, & Pitch                               */
/* ========================================================================= */

static void test_bus_hierarchy(void)
{
    kl_audio_engine* engine = NULL;
    kl_audio_bus* master = NULL;
    kl_audio_bus* music = NULL;
    kl_audio_track* track = NULL;
    size_t data_size = 0;
    uint8_t* data = NULL;
    float pcm[1024 * 2];
    double rms_full;
    double rms_muted;
    double rms_left_ch;
    double rms_right_ch;

    data = read_fixture_file("tone_440hz.wav", &data_size);
    KL_ASSERT(data != NULL && data_size > 0);

    KL_ASSERT_EQ_INT(kl_audio_engine_create(48000, 2, 512, 1, &engine), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_bus_create(engine, NULL, &master), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_bus_create(engine, master, &music), KL_AUDIO_OK);

    KL_ASSERT_EQ_INT(
        kl_audio_track_create_from_memory(engine, music, data, data_size, &track),
        KL_AUDIO_OK);
    free(data);
    data = NULL;

    KL_ASSERT_EQ_INT(kl_audio_track_set_looping(track, 1), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_track_start(track), KL_AUDIO_OK);

    /* Full volume through master -> music -> track */
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 1024, NULL), KL_AUDIO_OK);
    rms_full = compute_rms(pcm, 1024 * 2);
    KL_ASSERT(rms_full > 0.1);

    /* Mute parent master bus -> output must drop to silence. */
    KL_ASSERT_EQ_INT(kl_audio_bus_set_volume(master, 0.0f), KL_AUDIO_OK);
    /* Drain one smoothing quantum, then measure. */
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 1024, NULL), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 1024, NULL), KL_AUDIO_OK);
    rms_muted = compute_rms(pcm, 1024 * 2);
    KL_ASSERT(rms_muted < 1e-4);

    /* Unmute master, hard-pan child bus right (+1.0), adjust pitch. */
    KL_ASSERT_EQ_INT(kl_audio_bus_set_volume(master, 1.0f), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pan(music, 1.0f), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_bus_set_pitch(music, 1.25f), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 1024, NULL), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 1024, NULL), KL_AUDIO_OK);

    rms_left_ch  = compute_channel_rms(pcm, 1024, 2, 0);
    rms_right_ch = compute_channel_rms(pcm, 1024, 2, 1);
    KL_ASSERT(rms_right_ch > 0.1);
    KL_ASSERT(rms_left_ch < rms_right_ch * 0.05);

    kl_audio_track_destroy(track);
    kl_audio_bus_destroy(music);
    kl_audio_bus_destroy(master);
    kl_audio_engine_destroy(engine);
}

/* ========================================================================= */
/* Test 4: Memory Tracks for WAV, OGG Vorbis, MP3, & FLAC                    */
/* ========================================================================= */

static void verify_memory_track_format(kl_audio_engine* engine, const char* filename)
{
    size_t data_size = 0;
    uint8_t* data = NULL;
    kl_audio_track* track = NULL;
    uint64_t frame = 0;
    int64_t length_frames = 0;
    uint32_t sample_rate = 0;
    int32_t is_playing = 0;
    int32_t at_end = 0;
    float pcm[512 * 2];
    double max_rms = 0.0;
    int i;

    data = read_fixture_file(filename, &data_size);
    KL_ASSERT(data != NULL && data_size > 0);

    KL_ASSERT_EQ_INT(
        kl_audio_track_create_from_memory(engine, NULL, data, data_size, &track),
        KL_AUDIO_OK);
    KL_ASSERT(track != NULL);

    /* Free caller buffer immediately to prove the shim owns a native copy. */
    memset(data, 0xAA, data_size);
    free(data);
    data = NULL;

    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(
            track, &frame, &length_frames, &sample_rate, &is_playing, &at_end),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(sample_rate, 44100);
    KL_ASSERT(length_frames > 4000);
    KL_ASSERT_EQ_INT(frame, 0);
    KL_ASSERT_EQ_INT(is_playing, 0);
    KL_ASSERT_EQ_INT(at_end, 0);

    /* Play through to completion (~0.12s @ 48kHz = ~5760 frames -> 20 * 512 = 10240 frames). */
    KL_ASSERT_EQ_INT(kl_audio_track_start(track), KL_AUDIO_OK);
    for (i = 0; i < 20; ++i) {
        double r;
        KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
        r = compute_rms(pcm, 512 * 2);
        if (r > max_rms) {
            max_rms = r;
        }
    }
    KL_ASSERT(max_rms > 0.1);

    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(
            track, &frame, &length_frames, &sample_rate, &is_playing, &at_end),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(at_end, 1);
    KL_ASSERT_EQ_INT(is_playing, 0);
    KL_ASSERT(frame > 0);

    /* Seek back to start, enable looping, and verify continuous playback past 2x length. */
    KL_ASSERT_EQ_INT(kl_audio_track_set_looping(track, 1), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_track_seek_pcm(track, 0), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_track_start(track), KL_AUDIO_OK);

    for (i = 0; i < 30; ++i) {
        KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    }
    KL_ASSERT(compute_rms(pcm, 512 * 2) > 0.1);

    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(
            track, &frame, NULL, NULL, &is_playing, &at_end),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(is_playing, 1);
    KL_ASSERT_EQ_INT(at_end, 0);

    KL_ASSERT_EQ_INT(kl_audio_track_stop(track), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(track, NULL, NULL, NULL, &is_playing, NULL),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(is_playing, 0);

    kl_audio_track_destroy(track);
}

static void test_memory_tracks_all_formats(void)
{
    kl_audio_engine* engine = NULL;
    kl_audio_track* bad_track = NULL;
    const uint8_t garbage[32] = {
        0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x00,
        0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80
    };

    KL_ASSERT_EQ_INT(kl_audio_engine_create(48000, 2, 512, 1, &engine), KL_AUDIO_OK);

    verify_memory_track_format(engine, "tone_440hz.wav");
    verify_memory_track_format(engine, "tone_440hz.ogg");
    verify_memory_track_format(engine, "tone_440hz.mp3");
    verify_memory_track_format(engine, "tone_440hz.flac");

    /* Corrupt input must fail with KL_AUDIO_ERR_DECODE. */
    KL_ASSERT_EQ_INT(
        kl_audio_track_create_from_memory(engine, NULL, garbage, sizeof(garbage), &bad_track),
        KL_AUDIO_ERR_DECODE);
    KL_ASSERT(bad_track == NULL);

    kl_audio_engine_destroy(engine);
}

/* ========================================================================= */
/* Test 5: Custom PCM Pull Source (Bounded/Seekable & Unbounded/Sync Destroy)*/
/* ========================================================================= */

typedef struct {
    uint32_t sample_rate;
    uint32_t channels;
    int64_t length_frames; /* -1 for unbounded */
    int64_t position;
    int read_calls;
    int seek_calls;
    int destroyed;
    int callbacks_after_destroy;
} test_pcm_context;

static uint64_t test_pcm_read(void* user_data, float* dst_frames, uint64_t frame_count)
{
    test_pcm_context* ctx = (test_pcm_context*)user_data;
    uint64_t to_write = frame_count;
    uint64_t i;

    ctx->read_calls++;
    if (ctx->destroyed != 0) {
        ctx->callbacks_after_destroy++;
        return 0;
    }

    if (ctx->length_frames >= 0) {
        if (ctx->position >= ctx->length_frames) {
            return 0;
        }
        if ((uint64_t)(ctx->length_frames - ctx->position) < to_write) {
            to_write = (uint64_t)(ctx->length_frames - ctx->position);
        }
    }

    for (i = 0; i < to_write; ++i) {
        double t = (double)(ctx->position + (int64_t)i) / (double)ctx->sample_rate;
        float s = (float)(0.5 * sin(2.0 * M_PI * 440.0 * t));
        uint32_t ch;
        for (ch = 0; ch < ctx->channels; ++ch) {
            dst_frames[i * (uint64_t)ctx->channels + (uint64_t)ch] = s;
        }
    }

    ctx->position += (int64_t)to_write;
    return to_write;
}

static int32_t test_pcm_seek(void* user_data, int64_t frame_index)
{
    test_pcm_context* ctx = (test_pcm_context*)user_data;

    ctx->seek_calls++;
    if (ctx->destroyed != 0) {
        ctx->callbacks_after_destroy++;
        return 0;
    }

    if (frame_index < 0) {
        return 0;
    }
    if (ctx->length_frames >= 0 && frame_index > ctx->length_frames) {
        return 0;
    }

    ctx->position = frame_index;
    return 1;
}

static void test_custom_pcm_sources(void)
{
    kl_audio_engine* engine = NULL;
    kl_audio_track* track = NULL;
    test_pcm_context ctx;
    float pcm[512 * 2];
    uint64_t frame = 0;
    int64_t length_frames = 0;
    uint32_t sample_rate = 0;
    int32_t is_playing = 0;
    int32_t at_end = 0;
    int calls_before_destroy;
    int i;

    KL_ASSERT_EQ_INT(kl_audio_engine_create(48000, 2, 512, 1, &engine), KL_AUDIO_OK);

    /* Part A: Bounded & seekable 32 kHz stereo source (SPC700-like rate). */
    memset(&ctx, 0, sizeof(ctx));
    ctx.sample_rate = 32000;
    ctx.channels = 2;
    ctx.length_frames = 3200; /* 0.1 s */

    KL_ASSERT_EQ_INT(
        kl_audio_track_create_from_pcm_source(
            engine, NULL, ctx.sample_rate, ctx.channels, ctx.length_frames,
            test_pcm_read, test_pcm_seek, &ctx, &track),
        KL_AUDIO_OK);

    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(
            track, &frame, &length_frames, &sample_rate, &is_playing, &at_end),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(sample_rate, 32000);
    KL_ASSERT_EQ_INT(length_frames, 3200);
    KL_ASSERT_EQ_INT(frame, 0);
    KL_ASSERT_EQ_INT(is_playing, 0);
    KL_ASSERT_EQ_INT(at_end, 0);

    KL_ASSERT_EQ_INT(kl_audio_track_start(track), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    KL_ASSERT(ctx.read_calls > 0);
    KL_ASSERT(compute_rms(pcm, 512 * 2) > 0.1);

    /* Explicit seek */
    KL_ASSERT_EQ_INT(kl_audio_track_seek_pcm(track, 1600), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    KL_ASSERT(ctx.seek_calls > 0);
    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(track, &frame, NULL, NULL, NULL, NULL),
        KL_AUDIO_OK);
    KL_ASSERT(frame >= 1600);

    /* Looping wraps around seamlessly past 2x total duration. */
    KL_ASSERT_EQ_INT(kl_audio_track_set_looping(track, 1), KL_AUDIO_OK);
    for (i = 0; i < 25; ++i) {
        KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    }
    KL_ASSERT(compute_rms(pcm, 512 * 2) > 0.1);
    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(track, NULL, NULL, NULL, &is_playing, &at_end),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(is_playing, 1);
    KL_ASSERT_EQ_INT(at_end, 0);

    /* Turn off looping and drain to EOF. */
    KL_ASSERT_EQ_INT(kl_audio_track_set_looping(track, 0), KL_AUDIO_OK);
    for (i = 0; i < 20; ++i) {
        KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    }
    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(track, NULL, NULL, NULL, &is_playing, &at_end),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(at_end, 1);
    KL_ASSERT_EQ_INT(is_playing, 0);

    kl_audio_track_destroy(track);
    track = NULL;

    /* Part B: Unbounded, non-seekable live stream + synchronous destroy guarantee. */
    memset(&ctx, 0, sizeof(ctx));
    ctx.sample_rate = 32000;
    ctx.channels = 2;
    ctx.length_frames = -1;

    KL_ASSERT_EQ_INT(
        kl_audio_track_create_from_pcm_source(
            engine, NULL, ctx.sample_rate, ctx.channels, -1,
            test_pcm_read, NULL, &ctx, &track),
        KL_AUDIO_OK);

    KL_ASSERT_EQ_INT(
        kl_audio_track_get_cursor_state(track, NULL, &length_frames, &sample_rate, NULL, NULL),
        KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(length_frames, -1);
    KL_ASSERT_EQ_INT(sample_rate, 32000);
    KL_ASSERT_EQ_INT(kl_audio_track_seek_pcm(track, 100), KL_AUDIO_ERR_INVALID_ARG);

    KL_ASSERT_EQ_INT(kl_audio_track_start(track), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    KL_ASSERT(ctx.read_calls > 0);
    KL_ASSERT(compute_rms(pcm, 512 * 2) > 0.1);

    /* Destroy while playing; verify zero callbacks fire afterward. */
    kl_audio_track_destroy(track);
    track = NULL;
    ctx.destroyed = 1;
    calls_before_destroy = ctx.read_calls;

    for (i = 0; i < 5; ++i) {
        KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    }
    KL_ASSERT_EQ_INT(ctx.read_calls, calls_before_destroy);
    KL_ASSERT_EQ_INT(ctx.callbacks_after_destroy, 0);
    KL_ASSERT(compute_rms(pcm, 512 * 2) < 1e-6);

    kl_audio_engine_destroy(engine);
}

/* ========================================================================= */
/* Test 6: Sample Pre-Decoding & Polyphonic Channels                         */
/* ========================================================================= */

static void test_samples_and_polyphony(void)
{
    static const char* const k_formats[4] = {
        "tone_440hz.wav",
        "tone_440hz.ogg",
        "tone_440hz.mp3",
        "tone_440hz.flac"
    };
    kl_audio_engine* engine = NULL;
    kl_audio_bus* sfx_bus = NULL;
    kl_audio_sample* sample = NULL;
    kl_audio_channel* channels[4] = { NULL, NULL, NULL, NULL };
    uint8_t* data = NULL;
    size_t data_size = 0;
    float pcm[512 * 2];
    const uint8_t bad_bytes[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    size_t f;
    int i;

    /* Verify decoding across all 4 formats via kl_audio_sample_create_from_memory. */
    for (f = 0; f < 4; ++f) {
        uint64_t frame_count = 0;
        uint32_t sample_rate = 0;
        uint32_t ch = 0;
        kl_audio_sample* s = NULL;

        data = read_fixture_file(k_formats[f], &data_size);
        KL_ASSERT(data != NULL && data_size > 0);
        KL_ASSERT_EQ_INT(kl_audio_sample_create_from_memory(data, data_size, &s), KL_AUDIO_OK);
        free(data);
        data = NULL;

        KL_ASSERT_EQ_INT(kl_audio_sample_get_info(s, &frame_count, &sample_rate, &ch), KL_AUDIO_OK);
        KL_ASSERT(frame_count > 4000);
        KL_ASSERT_EQ_INT(sample_rate, 44100);
        KL_ASSERT_EQ_INT(ch, 2);
        kl_audio_sample_destroy(s);
    }

    /* Invalid sample data returns KL_AUDIO_ERR_DECODE. */
    KL_ASSERT_EQ_INT(
        kl_audio_sample_create_from_memory(bad_bytes, sizeof(bad_bytes), &sample),
        KL_AUDIO_ERR_DECODE);
    KL_ASSERT(sample == NULL);

    /* Polyphonic voice playback + refcounted lifetime safety. */
    data = read_fixture_file("tone_440hz.ogg", &data_size);
    KL_ASSERT(data != NULL && data_size > 0);
    KL_ASSERT_EQ_INT(kl_audio_sample_create_from_memory(data, data_size, &sample), KL_AUDIO_OK);
    free(data);
    data = NULL;

    KL_ASSERT_EQ_INT(kl_audio_engine_create(48000, 2, 512, 1, &engine), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_bus_create(engine, NULL, &sfx_bus), KL_AUDIO_OK);

    KL_ASSERT_EQ_INT(kl_audio_sample_play(engine, sample, sfx_bus, 0.5f, -0.5f, 1.0f, &channels[0]), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_sample_play(engine, sample, sfx_bus, 0.5f,  0.5f, 1.1f, &channels[1]), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_sample_play(engine, sample, sfx_bus, 0.25f, 0.0f, 0.9f, &channels[2]), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_sample_play(engine, sample, NULL,    0.25f, 0.0f, 1.0f, &channels[3]), KL_AUDIO_OK);

    for (i = 0; i < 4; ++i) {
        KL_ASSERT_EQ_INT(kl_audio_channel_is_playing(channels[i]), 1);
    }

    KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    KL_ASSERT(compute_rms(pcm, 512 * 2) > 0.1);

    /* Explicit stop + dynamic channel controls. */
    KL_ASSERT_EQ_INT(kl_audio_channel_stop(channels[0]), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_channel_is_playing(channels[0]), 0);
    KL_ASSERT_EQ_INT(kl_audio_channel_set_volume(channels[1], 0.8f), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_channel_set_pan(channels[1], -0.25f), KL_AUDIO_OK);
    KL_ASSERT_EQ_INT(kl_audio_channel_set_pitch(channels[1], 1.2f), KL_AUDIO_OK);

    /* Release sample handle while channels 1..3 are still active (refcount keeps PCM alive). */
    kl_audio_sample_destroy(sample);
    sample = NULL;

    /* Render until all remaining channels finish naturally. */
    for (i = 0; i < 25; ++i) {
        KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 512, NULL), KL_AUDIO_OK);
    }
    for (i = 0; i < 4; ++i) {
        KL_ASSERT_EQ_INT(kl_audio_channel_is_playing(channels[i]), 0);
        kl_audio_channel_destroy(channels[i]);
    }

    kl_audio_bus_destroy(sfx_bus);
    kl_audio_engine_destroy(engine);
}

/* ========================================================================= */
/* Test 7: Repeated Create/Destroy Lifecycle Stress                          */
/* ========================================================================= */

static void test_lifecycle_stress(void)
{
    kl_audio_engine* engine = NULL;
    size_t data_size = 0;
    uint8_t* data = NULL;
    float pcm[128 * 2];
    int i;

    data = read_fixture_file("tone_440hz.wav", &data_size);
    KL_ASSERT(data != NULL && data_size > 0);

    KL_ASSERT_EQ_INT(kl_audio_engine_create(48000, 2, 128, 1, &engine), KL_AUDIO_OK);

    for (i = 0; i < 32; ++i) {
        kl_audio_bus* bus = NULL;
        kl_audio_track* track = NULL;
        kl_audio_sample* sample = NULL;
        kl_audio_channel* channel = NULL;

        KL_ASSERT_EQ_INT(kl_audio_bus_create(engine, NULL, &bus), KL_AUDIO_OK);
        KL_ASSERT_EQ_INT(kl_audio_track_create_from_memory(engine, bus, data, data_size, &track), KL_AUDIO_OK);
        KL_ASSERT_EQ_INT(kl_audio_sample_create_from_memory(data, data_size, &sample), KL_AUDIO_OK);
        KL_ASSERT_EQ_INT(kl_audio_track_start(track), KL_AUDIO_OK);
        KL_ASSERT_EQ_INT(kl_audio_sample_play(engine, sample, bus, 0.5f, 0.0f, 1.0f, &channel), KL_AUDIO_OK);
        KL_ASSERT_EQ_INT(kl_audio_engine_read_pcm_frames(engine, pcm, 128, NULL), KL_AUDIO_OK);

        kl_audio_channel_destroy(channel);
        kl_audio_sample_destroy(sample);
        kl_audio_track_destroy(track);
        kl_audio_bus_destroy(bus);
    }

    kl_audio_engine_destroy(engine);
    free(data);
}

int main(void)
{
    test_abi_and_validation();
    test_engine_lifecycle();
    test_bus_hierarchy();
    test_memory_tracks_all_formats();
    test_custom_pcm_sources();
    test_samples_and_polyphony();
    test_lifecycle_stress();

    if (g_failures > 0) {
        fprintf(stderr, "kl_audio smoke tests failed with %d failure(s).\n", g_failures);
        return 1;
    }

    printf("All kl_audio smoke tests passed.\n");
    return 0;
}
