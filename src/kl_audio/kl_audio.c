#include "kl_audio.h"
#include "kl_audio_config.h"

#include "miniaudio.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ========================================================================= */
/* Internal Constants & Helpers                                              */
/* ========================================================================= */

#define KL_AUDIO_DEFAULT_NO_DEVICE_SAMPLE_RATE   48000u
#define KL_AUDIO_DEFAULT_NO_DEVICE_CHANNELS      2u
#define KL_AUDIO_DEFAULT_NO_DEVICE_PERIOD_FRAMES 512u
#define KL_AUDIO_DECODE_CHUNK_FRAMES             4096u
#define KL_AUDIO_SKIP_SCRATCH_FRAMES             256u

static int kl_is_valid_volume(float volume)
{
    return isfinite(volume) && volume >= 0.0f;
}

static int kl_is_valid_pan(float pan)
{
    return isfinite(pan);
}

static float kl_clamp_pan(float pan)
{
    if (pan < -1.0f) {
        return -1.0f;
    }
    if (pan > 1.0f) {
        return 1.0f;
    }
    return pan;
}

static int kl_is_valid_pitch(float pitch)
{
    return isfinite(pitch) && pitch > 0.0f;
}

static kl_audio_result kl_map_ma_result(ma_result r, kl_audio_result fallback)
{
    switch (r) {
        case MA_SUCCESS:
            return KL_AUDIO_OK;
        case MA_INVALID_ARGS:
            return KL_AUDIO_ERR_INVALID_ARG;
        case MA_OUT_OF_MEMORY:
            return KL_AUDIO_ERR_OOM;
        case MA_NO_DEVICE:
        case MA_DEVICE_NOT_INITIALIZED:
        case MA_FAILED_TO_INIT_BACKEND:
        case MA_FAILED_TO_OPEN_BACKEND_DEVICE:
        case MA_FAILED_TO_START_BACKEND_DEVICE:
        case MA_NO_BACKEND:
            return KL_AUDIO_ERR_NO_DEVICE;
        case MA_INVALID_DATA:
        case MA_FORMAT_NOT_SUPPORTED:
        case MA_INVALID_FILE:
            return KL_AUDIO_ERR_DECODE;
        default:
            return fallback;
    }
}

/* ========================================================================= */
/* Internal Struct Definitions                                               */
/* ========================================================================= */

struct kl_audio_engine {
    /*
     * MUST remain the first member so ma_device's pUserData (which ma_engine_init
     * sets to &eng->engine) converts directly back to kl_audio_engine*.
     */
    ma_engine engine;
    ma_mutex mix_lock;
    uint32_t period_frames;
    int32_t no_device;
};

struct kl_audio_bus {
    kl_audio_engine* engine;
    ma_sound_group group;
};

typedef enum {
    KL_TRACK_KIND_DECODER    = 0,
    KL_TRACK_KIND_PCM_SOURCE = 1
} kl_track_kind;

typedef struct {
    /* MUST remain the first member for ma_data_source* cast compatibility. */
    ma_data_source_base ds;
    kl_pcm_read_fn read_cb;
    kl_pcm_seek_fn seek_cb;
    void* user_data;
    uint32_t sample_rate;
    uint32_t channels;
    int64_t length_frames; /* < 0 for unbounded streams */
    uint64_t cursor_frame;
} kl_pcm_data_source;

struct kl_audio_track {
    kl_audio_engine* engine;
    ma_sound sound;
    kl_track_kind kind;
    uint32_t sample_rate;
    int64_t cached_length_frames; /* >= 0 if known, -1 if unbounded/unknown */
    union {
        struct {
            ma_decoder decoder;
            uint8_t* encoded_data;
            size_t encoded_size;
        } memory;
        kl_pcm_data_source pcm;
    } source;
};

struct kl_audio_sample {
    ma_mutex ref_lock;
    uint32_t ref_count;
    float* pcm_data;
    uint64_t frame_count;
    uint32_t sample_rate;
    uint32_t channels;
};

struct kl_audio_channel {
    kl_audio_engine* engine;
    kl_audio_sample* sample;
    ma_audio_buffer_ref buffer_ref;
    ma_sound sound;
};

/* ========================================================================= */
/* Internal Sample Refcounting                                               */
/* ========================================================================= */

static void kl_sample_retain(kl_audio_sample* sample)
{
    ma_mutex_lock(&sample->ref_lock);
    sample->ref_count += 1u;
    ma_mutex_unlock(&sample->ref_lock);
}

static void kl_sample_release(kl_audio_sample* sample)
{
    uint32_t remaining;

    if (sample == NULL) {
        return;
    }

    ma_mutex_lock(&sample->ref_lock);
    sample->ref_count -= 1u;
    remaining = sample->ref_count;
    ma_mutex_unlock(&sample->ref_lock);

    if (remaining == 0u) {
        ma_mutex_uninit(&sample->ref_lock);
        free(sample->pcm_data);
        free(sample);
    }
}

/* ========================================================================= */
/* Custom PCM ma_data_source VTable                                          */
/* ========================================================================= */

static ma_result kl_pcm_source_on_read(
    ma_data_source* pDataSource,
    void* pFramesOut,
    ma_uint64 frameCount,
    ma_uint64* pFramesRead)
{
    kl_pcm_data_source* src = (kl_pcm_data_source*)pDataSource;
    uint64_t frames_read = 0;

    if (pFramesRead != NULL) {
        *pFramesRead = 0;
    }

    if (src == NULL || src->read_cb == NULL) {
        return MA_INVALID_ARGS;
    }

    if (frameCount == 0) {
        return MA_SUCCESS;
    }

    if (pFramesOut == NULL) {
        /*
         * Per miniaudio's ma_data_source contract, NULL pFramesOut requests a
         * forward skip. Never pass NULL to the managed kl_pcm_read_fn callback.
         */
        if (src->seek_cb != NULL) {
            int64_t target = (int64_t)(src->cursor_frame + (uint64_t)frameCount);
            if (src->length_frames >= 0 && target > src->length_frames) {
                target = src->length_frames;
            }
            if (src->seek_cb(src->user_data, target) != 0) {
                uint64_t skipped = (uint64_t)target - src->cursor_frame;
                src->cursor_frame = (uint64_t)target;
                if (pFramesRead != NULL) {
                    *pFramesRead = skipped;
                }
                return (skipped == 0) ? MA_AT_END : MA_SUCCESS;
            }
        }

        /* Fallback: drain into a temporary scratch buffer in small chunks. */
        {
            float stack_buf[KL_AUDIO_SKIP_SCRATCH_FRAMES * 8u];
            float* scratch = stack_buf;
            uint64_t max_chunk = (uint64_t)(sizeof(stack_buf) / (sizeof(float) * src->channels));
            uint64_t remaining = (uint64_t)frameCount;
            uint64_t total_skipped = 0;

            if (max_chunk == 0) {
                /* High channel count (> 8): allocate a single-frame skip buffer. */
                scratch = (float*)malloc(sizeof(float) * src->channels);
                if (scratch == NULL) {
                    return MA_OUT_OF_MEMORY;
                }
                max_chunk = 1;
            }

            while (remaining > 0) {
                uint64_t chunk = (remaining < max_chunk) ? remaining : max_chunk;
                uint64_t got = src->read_cb(src->user_data, scratch, chunk);
                if (got > chunk) {
                    got = chunk;
                }
                total_skipped += got;
                src->cursor_frame += got;
                if (got < chunk) {
                    break;
                }
                remaining -= got;
            }

            if (scratch != stack_buf) {
                free(scratch);
            }

            if (pFramesRead != NULL) {
                *pFramesRead = total_skipped;
            }
            return (total_skipped == 0) ? MA_AT_END : MA_SUCCESS;
        }
    }

    frames_read = src->read_cb(src->user_data, (float*)pFramesOut, (uint64_t)frameCount);
    if (frames_read > (uint64_t)frameCount) {
        frames_read = (uint64_t)frameCount;
    }

    src->cursor_frame += frames_read;

    if (pFramesRead != NULL) {
        *pFramesRead = frames_read;
    }

    return (frames_read == 0) ? MA_AT_END : MA_SUCCESS;
}

static ma_result kl_pcm_source_on_seek(ma_data_source* pDataSource, ma_uint64 frameIndex)
{
    kl_pcm_data_source* src = (kl_pcm_data_source*)pDataSource;

    if (src == NULL) {
        return MA_INVALID_ARGS;
    }

    if (src->seek_cb == NULL) {
        return MA_NOT_IMPLEMENTED;
    }

    if (frameIndex > (ma_uint64)INT64_MAX) {
        return MA_INVALID_ARGS;
    }

    if (src->seek_cb(src->user_data, (int64_t)frameIndex) == 0) {
        return MA_ERROR;
    }

    src->cursor_frame = (uint64_t)frameIndex;
    return MA_SUCCESS;
}

static ma_result kl_pcm_source_on_get_data_format(
    ma_data_source* pDataSource,
    ma_format* pFormat,
    ma_uint32* pChannels,
    ma_uint32* pSampleRate,
    ma_channel* pChannelMap,
    size_t channelMapCap)
{
    kl_pcm_data_source* src = (kl_pcm_data_source*)pDataSource;

    if (src == NULL) {
        return MA_INVALID_ARGS;
    }

    if (pFormat != NULL) {
        *pFormat = ma_format_f32;
    }
    if (pChannels != NULL) {
        *pChannels = src->channels;
    }
    if (pSampleRate != NULL) {
        *pSampleRate = src->sample_rate;
    }
    if (pChannelMap != NULL) {
        ma_channel_map_init_standard(
            ma_standard_channel_map_default,
            pChannelMap,
            channelMapCap,
            src->channels);
    }

    return MA_SUCCESS;
}

static ma_result kl_pcm_source_on_get_cursor(ma_data_source* pDataSource, ma_uint64* pCursor)
{
    kl_pcm_data_source* src = (kl_pcm_data_source*)pDataSource;

    if (src == NULL || pCursor == NULL) {
        return MA_INVALID_ARGS;
    }

    *pCursor = src->cursor_frame;
    return MA_SUCCESS;
}

static ma_result kl_pcm_source_on_get_length(ma_data_source* pDataSource, ma_uint64* pLength)
{
    kl_pcm_data_source* src = (kl_pcm_data_source*)pDataSource;

    if (src == NULL || pLength == NULL) {
        return MA_INVALID_ARGS;
    }

    if (src->length_frames < 0) {
        *pLength = 0;
        return MA_NOT_IMPLEMENTED;
    }

    *pLength = (ma_uint64)src->length_frames;
    return MA_SUCCESS;
}

static const ma_data_source_vtable g_kl_pcm_source_vtable = {
    kl_pcm_source_on_read,
    kl_pcm_source_on_seek,
    kl_pcm_source_on_get_data_format,
    kl_pcm_source_on_get_cursor,
    kl_pcm_source_on_get_length,
    NULL,
    0
};

/* ========================================================================= */
/* Device Audio Thread Callback                                              */
/* ========================================================================= */

static void kl_audio_device_data_callback(
    ma_device* pDevice,
    void* pOutput,
    const void* pInput,
    ma_uint32 frameCount)
{
    kl_audio_engine* eng;

    (void)pInput;

    if (pDevice == NULL || pDevice->pUserData == NULL || pOutput == NULL) {
        return;
    }

    eng = (kl_audio_engine*)pDevice->pUserData;

    ma_mutex_lock(&eng->mix_lock);
    (void)ma_engine_read_pcm_frames(&eng->engine, pOutput, (ma_uint64)frameCount, NULL);
    ma_mutex_unlock(&eng->mix_lock);
}

/* ========================================================================= */
/* Public API: Versioning                                                    */
/* ========================================================================= */

KL_AUDIO_API int32_t kl_audio_abi_version(void)
{
    return KL_AUDIO_ABI_VERSION;
}

/* ========================================================================= */
/* Public API: Engine                                                        */
/* ========================================================================= */

KL_AUDIO_API kl_audio_result kl_audio_engine_create(
    uint32_t sample_rate,
    uint32_t channels,
    uint32_t period_frames,
    int32_t no_device,
    kl_audio_engine** out_engine)
{
    kl_audio_engine* eng;
    ma_engine_config cfg;
    ma_result res;

    if (out_engine == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }
    *out_engine = NULL;

    if (channels > MA_MAX_CHANNELS) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    eng = (kl_audio_engine*)calloc(1, sizeof(*eng));
    if (eng == NULL) {
        return KL_AUDIO_ERR_OOM;
    }

    res = ma_mutex_init(&eng->mix_lock);
    if (res != MA_SUCCESS) {
        free(eng);
        return KL_AUDIO_ERR_BACKEND;
    }

    cfg = ma_engine_config_init();
    eng->no_device = (no_device != 0) ? 1 : 0;

    if (eng->no_device != 0) {
        cfg.noDevice           = MA_TRUE;
        cfg.sampleRate         = (sample_rate != 0u) ? sample_rate : KL_AUDIO_DEFAULT_NO_DEVICE_SAMPLE_RATE;
        cfg.channels           = (channels != 0u) ? channels : KL_AUDIO_DEFAULT_NO_DEVICE_CHANNELS;
        cfg.periodSizeInFrames = (period_frames != 0u) ? period_frames : KL_AUDIO_DEFAULT_NO_DEVICE_PERIOD_FRAMES;
        eng->period_frames     = cfg.periodSizeInFrames;
    } else {
        cfg.noDevice           = MA_FALSE;
        cfg.sampleRate         = sample_rate;
        cfg.channels           = channels;
        cfg.periodSizeInFrames = period_frames;
        cfg.dataCallback       = kl_audio_device_data_callback;
        eng->period_frames     = period_frames;
    }

    res = ma_engine_init(&cfg, &eng->engine);
    if (res != MA_SUCCESS) {
        int32_t is_no_device = eng->no_device;
        ma_mutex_uninit(&eng->mix_lock);
        free(eng);
        return kl_map_ma_result(res, is_no_device ? KL_AUDIO_ERR_BACKEND : KL_AUDIO_ERR_NO_DEVICE);
    }

    if (eng->no_device == 0) {
        ma_device* dev = ma_engine_get_device(&eng->engine);
        if (dev != NULL) {
            if (dev->playback.intermediaryBufferCap > 0u) {
                eng->period_frames = dev->playback.intermediaryBufferCap;
            } else if (dev->playback.internalPeriodSizeInFrames > 0u) {
                eng->period_frames = dev->playback.internalPeriodSizeInFrames;
            }
        }
    }

    *out_engine = eng;
    return KL_AUDIO_OK;
}

KL_AUDIO_API void kl_audio_engine_destroy(kl_audio_engine* engine)
{
    if (engine == NULL) {
        return;
    }

    /*
     * Uninit the engine BEFORE destroying mix_lock and WITHOUT holding mix_lock:
     * ma_engine_uninit stops and closes the OS audio device and joins the audio
     * thread, ensuring kl_audio_device_data_callback can no longer run.
     */
    ma_engine_uninit(&engine->engine);
    ma_mutex_uninit(&engine->mix_lock);
    free(engine);
}

KL_AUDIO_API kl_audio_result kl_audio_engine_get_info(
    const kl_audio_engine* engine,
    uint32_t* out_sample_rate,
    uint32_t* out_channels,
    uint32_t* out_period_frames)
{
    if (engine == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (out_sample_rate != NULL) {
        *out_sample_rate = ma_engine_get_sample_rate(&engine->engine);
    }
    if (out_channels != NULL) {
        *out_channels = ma_engine_get_channels(&engine->engine);
    }
    if (out_period_frames != NULL) {
        *out_period_frames = engine->period_frames;
    }

    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_engine_read_pcm_frames(
    kl_audio_engine* engine,
    float* out_frames,
    uint64_t frame_count,
    uint64_t* out_frames_read)
{
    ma_uint64 frames_read = 0;
    ma_result res;

    if (out_frames_read != NULL) {
        *out_frames_read = 0;
    }

    if (engine == NULL || engine->no_device == 0) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (frame_count == 0) {
        return KL_AUDIO_OK;
    }

    if (out_frames == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_mutex_lock(&engine->mix_lock);
    res = ma_engine_read_pcm_frames(&engine->engine, out_frames, (ma_uint64)frame_count, &frames_read);
    ma_mutex_unlock(&engine->mix_lock);

    if (res == MA_SUCCESS && out_frames_read != NULL) {
        /*
         * ma_engine_read_pcm_frames() always writes all frame_count frames to
         * out_frames (zero-filling silence when no active nodes are attached).
         */
        *out_frames_read = frame_count;
    }

    (void)frames_read;
    return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
}

/* ========================================================================= */
/* Public API: Bus                                                           */
/* ========================================================================= */

KL_AUDIO_API kl_audio_result kl_audio_bus_create(
    kl_audio_engine* engine,
    kl_audio_bus* parent_bus,
    kl_audio_bus** out_bus)
{
    kl_audio_bus* bus;
    ma_sound_group* parent_group;
    ma_result res;

    if (out_bus == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }
    *out_bus = NULL;

    if (engine == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (parent_bus != NULL && parent_bus->engine != engine) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    bus = (kl_audio_bus*)calloc(1, sizeof(*bus));
    if (bus == NULL) {
        return KL_AUDIO_ERR_OOM;
    }

    bus->engine = engine;
    parent_group = (parent_bus != NULL) ? &parent_bus->group : NULL;

    ma_mutex_lock(&engine->mix_lock);
    res = ma_sound_group_init(
        &engine->engine,
        MA_SOUND_FLAG_NO_SPATIALIZATION,
        parent_group,
        &bus->group);
    ma_mutex_unlock(&engine->mix_lock);

    if (res != MA_SUCCESS) {
        free(bus);
        return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
    }

    *out_bus = bus;
    return KL_AUDIO_OK;
}

KL_AUDIO_API void kl_audio_bus_destroy(kl_audio_bus* bus)
{
    kl_audio_engine* engine;

    if (bus == NULL) {
        return;
    }

    engine = bus->engine;
    ma_mutex_lock(&engine->mix_lock);
    (void)ma_sound_group_stop(&bus->group);
    ma_sound_group_uninit(&bus->group);
    ma_mutex_unlock(&engine->mix_lock);

    free(bus);
}

KL_AUDIO_API kl_audio_result kl_audio_bus_set_volume(kl_audio_bus* bus, float volume)
{
    if (bus == NULL || !kl_is_valid_volume(volume)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_group_set_volume(&bus->group, volume);
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_bus_set_pan(kl_audio_bus* bus, float pan)
{
    if (bus == NULL || !kl_is_valid_pan(pan)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_group_set_pan(&bus->group, kl_clamp_pan(pan));
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_bus_set_pitch(kl_audio_bus* bus, float pitch)
{
    if (bus == NULL || !kl_is_valid_pitch(pitch)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_group_set_pitch(&bus->group, pitch);
    return KL_AUDIO_OK;
}

/* ========================================================================= */
/* Public API: Track                                                         */
/* ========================================================================= */

KL_AUDIO_API kl_audio_result kl_audio_track_create_from_memory(
    kl_audio_engine* engine,
    kl_audio_bus* bus,
    const uint8_t* data,
    size_t data_size,
    kl_audio_track** out_track)
{
    kl_audio_track* track;
    ma_decoder_config dec_cfg;
    ma_sound_group* group;
    ma_uint64 length_frames = 0;
    ma_result res;

    if (out_track == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }
    *out_track = NULL;

    if (engine == NULL || data == NULL || data_size == 0) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (bus != NULL && bus->engine != engine) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    track = (kl_audio_track*)calloc(1, sizeof(*track));
    if (track == NULL) {
        return KL_AUDIO_ERR_OOM;
    }

    track->engine = engine;
    track->kind = KL_TRACK_KIND_DECODER;
    track->cached_length_frames = -1;

    track->source.memory.encoded_data = (uint8_t*)malloc(data_size);
    if (track->source.memory.encoded_data == NULL) {
        free(track);
        return KL_AUDIO_ERR_OOM;
    }
    memcpy(track->source.memory.encoded_data, data, data_size);
    track->source.memory.encoded_size = data_size;

    dec_cfg = ma_decoder_config_init(ma_format_f32, 0, 0);
    res = ma_decoder_init_memory(
        track->source.memory.encoded_data,
        track->source.memory.encoded_size,
        &dec_cfg,
        &track->source.memory.decoder);
    if (res != MA_SUCCESS) {
        free(track->source.memory.encoded_data);
        free(track);
        return kl_map_ma_result(res, KL_AUDIO_ERR_DECODE);
    }

    track->sample_rate = track->source.memory.decoder.outputSampleRate;

    if (ma_decoder_get_length_in_pcm_frames(&track->source.memory.decoder, &length_frames) == MA_SUCCESS) {
        track->cached_length_frames = (int64_t)length_frames;
    }

    group = (bus != NULL) ? &bus->group : NULL;

    ma_mutex_lock(&engine->mix_lock);
    res = ma_sound_init_from_data_source(
        &engine->engine,
        &track->source.memory.decoder,
        MA_SOUND_FLAG_NO_SPATIALIZATION,
        group,
        &track->sound);
    ma_mutex_unlock(&engine->mix_lock);

    if (res != MA_SUCCESS) {
        (void)ma_decoder_uninit(&track->source.memory.decoder);
        free(track->source.memory.encoded_data);
        free(track);
        return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
    }

    *out_track = track;
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_track_create_from_pcm_source(
    kl_audio_engine* engine,
    kl_audio_bus* bus,
    uint32_t sample_rate,
    uint32_t channels,
    int64_t length_frames,
    kl_pcm_read_fn read_cb,
    kl_pcm_seek_fn seek_cb,
    void* user_data,
    kl_audio_track** out_track)
{
    kl_audio_track* track;
    ma_data_source_config ds_cfg;
    ma_sound_group* group;
    ma_result res;

    if (out_track == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }
    *out_track = NULL;

    if (engine == NULL || sample_rate == 0u || channels == 0u ||
        channels > MA_MAX_CHANNELS || read_cb == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (bus != NULL && bus->engine != engine) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    track = (kl_audio_track*)calloc(1, sizeof(*track));
    if (track == NULL) {
        return KL_AUDIO_ERR_OOM;
    }

    track->engine = engine;
    track->kind = KL_TRACK_KIND_PCM_SOURCE;
    track->sample_rate = sample_rate;
    track->cached_length_frames = (length_frames >= 0) ? length_frames : -1;

    track->source.pcm.read_cb       = read_cb;
    track->source.pcm.seek_cb       = seek_cb;
    track->source.pcm.user_data     = user_data;
    track->source.pcm.sample_rate   = sample_rate;
    track->source.pcm.channels      = channels;
    track->source.pcm.length_frames = (length_frames >= 0) ? length_frames : -1;
    track->source.pcm.cursor_frame  = 0;

    ds_cfg = ma_data_source_config_init();
    ds_cfg.vtable = &g_kl_pcm_source_vtable;

    res = ma_data_source_init(&ds_cfg, &track->source.pcm);
    if (res != MA_SUCCESS) {
        free(track);
        return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
    }

    group = (bus != NULL) ? &bus->group : NULL;

    ma_mutex_lock(&engine->mix_lock);
    res = ma_sound_init_from_data_source(
        &engine->engine,
        &track->source.pcm,
        MA_SOUND_FLAG_NO_SPATIALIZATION,
        group,
        &track->sound);
    ma_mutex_unlock(&engine->mix_lock);

    if (res != MA_SUCCESS) {
        ma_data_source_uninit(&track->source.pcm);
        free(track);
        return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
    }

    *out_track = track;
    return KL_AUDIO_OK;
}

KL_AUDIO_API void kl_audio_track_destroy(kl_audio_track* track)
{
    kl_audio_engine* engine;

    if (track == NULL) {
        return;
    }

    engine = track->engine;

    /*
     * Acquiring mix_lock waits for any in-flight ma_engine_read_pcm_frames()
     * quantum on the OS audio thread to finish, then stops and uninits the
     * sound before releasing the lock. Once unlocked, no further callbacks can
     * ever be invoked for this track.
     */
    ma_mutex_lock(&engine->mix_lock);
    (void)ma_sound_stop(&track->sound);
    ma_sound_uninit(&track->sound);
    if (track->kind == KL_TRACK_KIND_DECODER) {
        (void)ma_decoder_uninit(&track->source.memory.decoder);
    } else {
        track->source.pcm.read_cb = NULL;
        track->source.pcm.seek_cb = NULL;
        ma_data_source_uninit(&track->source.pcm);
    }
    ma_mutex_unlock(&engine->mix_lock);

    if (track->kind == KL_TRACK_KIND_DECODER) {
        free(track->source.memory.encoded_data);
    }
    free(track);
}

KL_AUDIO_API kl_audio_result kl_audio_track_start(kl_audio_track* track)
{
    ma_result res;

    if (track == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    res = ma_sound_start(&track->sound);
    return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
}

KL_AUDIO_API kl_audio_result kl_audio_track_stop(kl_audio_track* track)
{
    ma_result res;

    if (track == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    res = ma_sound_stop(&track->sound);
    return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
}

KL_AUDIO_API kl_audio_result kl_audio_track_seek_pcm(kl_audio_track* track, uint64_t frame_index)
{
    ma_result res;

    if (track == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (track->kind == KL_TRACK_KIND_PCM_SOURCE && track->source.pcm.seek_cb == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_mutex_lock(&track->engine->mix_lock);
    res = ma_sound_seek_to_pcm_frame(&track->sound, (ma_uint64)frame_index);
    ma_mutex_unlock(&track->engine->mix_lock);
    return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
}

KL_AUDIO_API kl_audio_result kl_audio_track_get_cursor_state(
    kl_audio_track* track,
    uint64_t* out_frame,
    int64_t* out_length_frames,
    uint32_t* out_sample_rate,
    int32_t* out_is_playing,
    int32_t* out_at_end)
{
    ma_uint64 cursor = 0;

    if (track == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_mutex_lock(&track->engine->mix_lock);

    if (out_frame != NULL) {
        if (ma_sound_get_cursor_in_pcm_frames(&track->sound, &cursor) == MA_SUCCESS) {
            *out_frame = (uint64_t)cursor;
        } else {
            *out_frame = 0;
        }
    }

    if (out_length_frames != NULL) {
        if (track->cached_length_frames >= 0) {
            *out_length_frames = track->cached_length_frames;
        } else if (track->kind == KL_TRACK_KIND_DECODER) {
            ma_uint64 length = 0;
            if (ma_sound_get_length_in_pcm_frames(&track->sound, &length) == MA_SUCCESS) {
                track->cached_length_frames = (int64_t)length;
                *out_length_frames = track->cached_length_frames;
            } else {
                *out_length_frames = -1;
            }
        } else {
            *out_length_frames = -1;
        }
    }

    if (out_sample_rate != NULL) {
        *out_sample_rate = track->sample_rate;
    }

    if (out_is_playing != NULL) {
        *out_is_playing = ma_sound_is_playing(&track->sound) ? 1 : 0;
    }

    if (out_at_end != NULL) {
        *out_at_end = ma_sound_at_end(&track->sound) ? 1 : 0;
    }

    ma_mutex_unlock(&track->engine->mix_lock);

    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_track_set_looping(kl_audio_track* track, int32_t looping)
{
    if (track == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_set_looping(&track->sound, (looping != 0) ? MA_TRUE : MA_FALSE);
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_track_set_volume(kl_audio_track* track, float volume)
{
    if (track == NULL || !kl_is_valid_volume(volume)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_set_volume(&track->sound, volume);
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_track_set_pan(kl_audio_track* track, float pan)
{
    if (track == NULL || !kl_is_valid_pan(pan)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_set_pan(&track->sound, kl_clamp_pan(pan));
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_track_set_pitch(kl_audio_track* track, float pitch)
{
    if (track == NULL || !kl_is_valid_pitch(pitch)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_set_pitch(&track->sound, pitch);
    return KL_AUDIO_OK;
}

/* ========================================================================= */
/* Public API: Sample & Channel                                              */
/* ========================================================================= */

KL_AUDIO_API kl_audio_result kl_audio_sample_create_from_memory(
    const uint8_t* data,
    size_t data_size,
    kl_audio_sample** out_sample)
{
    ma_decoder decoder;
    ma_decoder_config dec_cfg;
    ma_result res;
    uint32_t channels;
    uint32_t sample_rate;
    float* pcm_buf = NULL;
    uint64_t capacity_frames = 0;
    uint64_t total_frames = 0;
    kl_audio_sample* sample;

    if (out_sample == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }
    *out_sample = NULL;

    if (data == NULL || data_size == 0) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    dec_cfg = ma_decoder_config_init(ma_format_f32, 0, 0);
    res = ma_decoder_init_memory(data, data_size, &dec_cfg, &decoder);
    if (res != MA_SUCCESS) {
        return kl_map_ma_result(res, KL_AUDIO_ERR_DECODE);
    }

    channels    = decoder.outputChannels;
    sample_rate = decoder.outputSampleRate;

    if (channels == 0u || sample_rate == 0u) {
        (void)ma_decoder_uninit(&decoder);
        return KL_AUDIO_ERR_DECODE;
    }

    {
        ma_uint64 hinted_length = 0;
        if (ma_decoder_get_length_in_pcm_frames(&decoder, &hinted_length) == MA_SUCCESS &&
            hinted_length > 0) {
            capacity_frames = (uint64_t)hinted_length;
        } else {
            capacity_frames = KL_AUDIO_DECODE_CHUNK_FRAMES;
        }
    }

    for (;;) {
        if (total_frames + KL_AUDIO_DECODE_CHUNK_FRAMES > capacity_frames) {
            uint64_t new_cap = capacity_frames;
            if (new_cap == 0) {
                new_cap = KL_AUDIO_DECODE_CHUNK_FRAMES;
            }
            while (new_cap < total_frames + KL_AUDIO_DECODE_CHUNK_FRAMES) {
                if (new_cap > (UINT64_MAX / 2u)) {
                    free(pcm_buf);
                    (void)ma_decoder_uninit(&decoder);
                    return KL_AUDIO_ERR_OOM;
                }
                new_cap *= 2u;
            }

            if (new_cap > (SIZE_MAX / (sizeof(float) * (size_t)channels))) {
                free(pcm_buf);
                (void)ma_decoder_uninit(&decoder);
                return KL_AUDIO_ERR_OOM;
            }

            {
                float* grown = (float*)realloc(
                    pcm_buf,
                    (size_t)new_cap * (size_t)channels * sizeof(float));
                if (grown == NULL) {
                    free(pcm_buf);
                    (void)ma_decoder_uninit(&decoder);
                    return KL_AUDIO_ERR_OOM;
                }
                pcm_buf = grown;
                capacity_frames = new_cap;
            }
        } else if (pcm_buf == NULL) {
            if (capacity_frames > (SIZE_MAX / (sizeof(float) * (size_t)channels))) {
                (void)ma_decoder_uninit(&decoder);
                return KL_AUDIO_ERR_OOM;
            }
            pcm_buf = (float*)malloc((size_t)capacity_frames * (size_t)channels * sizeof(float));
            if (pcm_buf == NULL) {
                (void)ma_decoder_uninit(&decoder);
                return KL_AUDIO_ERR_OOM;
            }
        }

        {
            ma_uint64 frames_read = 0;
            res = ma_decoder_read_pcm_frames(
                &decoder,
                pcm_buf + (total_frames * (uint64_t)channels),
                KL_AUDIO_DECODE_CHUNK_FRAMES,
                &frames_read);

            total_frames += (uint64_t)frames_read;

            if (res == MA_AT_END || frames_read == 0) {
                break;
            }
            if (res != MA_SUCCESS) {
                free(pcm_buf);
                (void)ma_decoder_uninit(&decoder);
                return kl_map_ma_result(res, KL_AUDIO_ERR_DECODE);
            }
        }
    }

    (void)ma_decoder_uninit(&decoder);

    if (total_frames == 0) {
        free(pcm_buf);
        return KL_AUDIO_ERR_DECODE;
    }

    /* Shrink allocation to exact decoded frame count if larger. */
    if (total_frames < capacity_frames) {
        float* shrunk = (float*)realloc(
            pcm_buf,
            (size_t)total_frames * (size_t)channels * sizeof(float));
        if (shrunk != NULL) {
            pcm_buf = shrunk;
        }
    }

    sample = (kl_audio_sample*)calloc(1, sizeof(*sample));
    if (sample == NULL) {
        free(pcm_buf);
        return KL_AUDIO_ERR_OOM;
    }

    if (ma_mutex_init(&sample->ref_lock) != MA_SUCCESS) {
        free(pcm_buf);
        free(sample);
        return KL_AUDIO_ERR_BACKEND;
    }

    sample->ref_count   = 1u;
    sample->pcm_data    = pcm_buf;
    sample->frame_count = total_frames;
    sample->sample_rate = sample_rate;
    sample->channels    = channels;

    *out_sample = sample;
    return KL_AUDIO_OK;
}

KL_AUDIO_API void kl_audio_sample_destroy(kl_audio_sample* sample)
{
    kl_sample_release(sample);
}

KL_AUDIO_API kl_audio_result kl_audio_sample_get_info(
    const kl_audio_sample* sample,
    uint64_t* out_frame_count,
    uint32_t* out_sample_rate,
    uint32_t* out_channels)
{
    if (sample == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (out_frame_count != NULL) {
        *out_frame_count = sample->frame_count;
    }
    if (out_sample_rate != NULL) {
        *out_sample_rate = sample->sample_rate;
    }
    if (out_channels != NULL) {
        *out_channels = sample->channels;
    }

    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_sample_play(
    kl_audio_engine* engine,
    kl_audio_sample* sample,
    kl_audio_bus* bus,
    float volume,
    float pan,
    float pitch,
    kl_audio_channel** out_channel)
{
    kl_audio_channel* channel;
    ma_sound_group* group;
    ma_result res;

    if (out_channel == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }
    *out_channel = NULL;

    if (engine == NULL || sample == NULL ||
        !kl_is_valid_volume(volume) || !kl_is_valid_pan(pan) || !kl_is_valid_pitch(pitch)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    if (bus != NULL && bus->engine != engine) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    channel = (kl_audio_channel*)calloc(1, sizeof(*channel));
    if (channel == NULL) {
        return KL_AUDIO_ERR_OOM;
    }

    res = ma_audio_buffer_ref_init(
        ma_format_f32,
        sample->channels,
        sample->pcm_data,
        sample->frame_count,
        &channel->buffer_ref);
    if (res != MA_SUCCESS) {
        free(channel);
        return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
    }

    /*
     * miniaudio 0.11.x does not accept sampleRate in ma_audio_buffer_ref_init();
     * set it explicitly so ma_sound resamples to the engine sample rate.
     */
    channel->buffer_ref.sampleRate = sample->sample_rate;

    channel->engine = engine;
    channel->sample = sample;
    kl_sample_retain(sample);

    group = (bus != NULL) ? &bus->group : NULL;

    ma_mutex_lock(&engine->mix_lock);
    res = ma_sound_init_from_data_source(
        &engine->engine,
        &channel->buffer_ref,
        MA_SOUND_FLAG_NO_SPATIALIZATION,
        group,
        &channel->sound);
    if (res == MA_SUCCESS) {
        ma_sound_set_volume(&channel->sound, volume);
        ma_sound_set_pan(&channel->sound, kl_clamp_pan(pan));
        ma_sound_set_pitch(&channel->sound, pitch);
        res = ma_sound_start(&channel->sound);
        if (res != MA_SUCCESS) {
            ma_sound_uninit(&channel->sound);
        }
    }
    ma_mutex_unlock(&engine->mix_lock);

    if (res != MA_SUCCESS) {
        ma_audio_buffer_ref_uninit(&channel->buffer_ref);
        kl_sample_release(sample);
        free(channel);
        return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
    }

    *out_channel = channel;
    return KL_AUDIO_OK;
}

KL_AUDIO_API void kl_audio_channel_destroy(kl_audio_channel* channel)
{
    kl_audio_engine* engine;
    kl_audio_sample* sample;

    if (channel == NULL) {
        return;
    }

    engine = channel->engine;
    sample = channel->sample;

    ma_mutex_lock(&engine->mix_lock);
    (void)ma_sound_stop(&channel->sound);
    ma_sound_uninit(&channel->sound);
    ma_audio_buffer_ref_uninit(&channel->buffer_ref);
    ma_mutex_unlock(&engine->mix_lock);

    kl_sample_release(sample);
    free(channel);
}

KL_AUDIO_API kl_audio_result kl_audio_channel_stop(kl_audio_channel* channel)
{
    ma_result res;

    if (channel == NULL) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    res = ma_sound_stop(&channel->sound);
    return kl_map_ma_result(res, KL_AUDIO_ERR_BACKEND);
}

KL_AUDIO_API int32_t kl_audio_channel_is_playing(kl_audio_channel* channel)
{
    if (channel == NULL) {
        return 0;
    }

    return ma_sound_is_playing(&channel->sound) ? 1 : 0;
}

KL_AUDIO_API kl_audio_result kl_audio_channel_set_volume(kl_audio_channel* channel, float volume)
{
    if (channel == NULL || !kl_is_valid_volume(volume)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_set_volume(&channel->sound, volume);
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_channel_set_pan(kl_audio_channel* channel, float pan)
{
    if (channel == NULL || !kl_is_valid_pan(pan)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_set_pan(&channel->sound, kl_clamp_pan(pan));
    return KL_AUDIO_OK;
}

KL_AUDIO_API kl_audio_result kl_audio_channel_set_pitch(kl_audio_channel* channel, float pitch)
{
    if (channel == NULL || !kl_is_valid_pitch(pitch)) {
        return KL_AUDIO_ERR_INVALID_ARG;
    }

    ma_sound_set_pitch(&channel->sound, pitch);
    return KL_AUDIO_OK;
}
