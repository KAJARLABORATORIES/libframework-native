#ifndef KL_AUDIO_H
#define KL_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
    #if defined(KL_AUDIO_BUILD_SHARED)
        #define KL_AUDIO_API __declspec(dllexport)
    #elif defined(KL_AUDIO_STATIC)
        #define KL_AUDIO_API
    #else
        #define KL_AUDIO_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #define KL_AUDIO_API __attribute__((visibility("default")))
#else
    #define KL_AUDIO_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================= */
/* ABI Version & Result Codes                                                */
/* ========================================================================= */

#define KL_AUDIO_ABI_VERSION 1

typedef int32_t kl_audio_result;

enum {
    KL_AUDIO_OK              = 0,
    KL_AUDIO_ERR_INVALID_ARG = 1,
    KL_AUDIO_ERR_NO_DEVICE   = 2,
    KL_AUDIO_ERR_DECODE      = 3,
    KL_AUDIO_ERR_OOM         = 4,
    KL_AUDIO_ERR_BACKEND     = 5
};

/* ========================================================================= */
/* Opaque Handle Types                                                       */
/* ========================================================================= */

typedef struct kl_audio_engine  kl_audio_engine;
typedef struct kl_audio_bus     kl_audio_bus;
typedef struct kl_audio_track   kl_audio_track;
typedef struct kl_audio_sample  kl_audio_sample;
typedef struct kl_audio_channel kl_audio_channel;

/* ========================================================================= */
/* Custom PCM Pull-Source Callbacks                                          */
/* ========================================================================= */

/*
 * Reads up to frame_count interleaved IEEE-754 float32 PCM frames into
 * dst_frames (dst_frames has capacity frame_count * channels floats).
 * Returns the number of frames actually written; 0 signals end-of-stream.
 * Executed on the real-time OS audio thread (or caller thread in no_device
 * mode). Must be lock-free, allocation-free, and must not call destroy APIs.
 */
typedef uint64_t (*kl_pcm_read_fn)(void* user_data, float* dst_frames, uint64_t frame_count);

/*
 * Seeks the custom PCM source to frame_index.
 * Returns non-zero on success, 0 on failure. May be NULL for non-seekable
 * sources.
 */
typedef int32_t (*kl_pcm_seek_fn)(void* user_data, int64_t frame_index);

/* ========================================================================= */
/* Versioning                                                                */
/* ========================================================================= */

KL_AUDIO_API int32_t kl_audio_abi_version(void);

/* ========================================================================= */
/* Engine                                                                    */
/* ========================================================================= */

/*
 * Creates an audio engine.
 * - sample_rate, channels, period_frames: pass 0 to use device defaults
 *   (in no_device mode, defaults to 48000 Hz, 2 channels, 512 frames).
 * - no_device: 0 opens the OS audio playback device (returns
 *   KL_AUDIO_ERR_NO_DEVICE if unavailable); non-zero initializes an offline
 *   no-device engine driven via kl_audio_engine_read_pcm_frames().
 */
KL_AUDIO_API kl_audio_result kl_audio_engine_create(
    uint32_t sample_rate,
    uint32_t channels,
    uint32_t period_frames,
    int32_t no_device,
    kl_audio_engine** out_engine);

/*
 * Stops the audio device (if active) and destroys the engine.
 * All buses, tracks, and channels created on this engine must be destroyed
 * prior to destroying the engine. Safe to call with NULL.
 */
KL_AUDIO_API void kl_audio_engine_destroy(kl_audio_engine* engine);

/*
 * Retrieves the active engine format parameters. Any out_* pointer may be NULL.
 */
KL_AUDIO_API kl_audio_result kl_audio_engine_get_info(
    const kl_audio_engine* engine,
    uint32_t* out_sample_rate,
    uint32_t* out_channels,
    uint32_t* out_period_frames);

/*
 * Renders frame_count interleaved float32 PCM frames from a no_device engine.
 * Returns KL_AUDIO_ERR_INVALID_ARG if the engine was created with a live
 * audio device. out_frames_read may be NULL.
 */
KL_AUDIO_API kl_audio_result kl_audio_engine_read_pcm_frames(
    kl_audio_engine* engine,
    float* out_frames,
    uint64_t frame_count,
    uint64_t* out_frames_read);

/* ========================================================================= */
/* Bus (Hierarchical Mixer Group)                                            */
/* ========================================================================= */

/*
 * Creates a mixer bus attached to parent_bus, or directly to the engine
 * endpoint when parent_bus is NULL.
 */
KL_AUDIO_API kl_audio_result kl_audio_bus_create(
    kl_audio_engine* engine,
    kl_audio_bus* parent_bus,
    kl_audio_bus** out_bus);

/*
 * Synchronously detaches and destroys a mixer bus. Safe to call with NULL.
 */
KL_AUDIO_API void kl_audio_bus_destroy(kl_audio_bus* bus);

KL_AUDIO_API kl_audio_result kl_audio_bus_set_volume(kl_audio_bus* bus, float volume);
KL_AUDIO_API kl_audio_result kl_audio_bus_set_pan(kl_audio_bus* bus, float pan);
KL_AUDIO_API kl_audio_result kl_audio_bus_set_pitch(kl_audio_bus* bus, float pitch);

/* ========================================================================= */
/* Track (Streaming Decoded File or Custom PCM Source)                       */
/* ========================================================================= */

/*
 * Creates a streaming track from encoded audio bytes in memory (WAV, OGG
 * Vorbis, MP3, FLAC). Copies data into native memory owned by the track;
 * the caller does not need to keep or pin data after this call returns.
 * bus may be NULL to attach directly to the engine endpoint.
 */
KL_AUDIO_API kl_audio_result kl_audio_track_create_from_memory(
    kl_audio_engine* engine,
    kl_audio_bus* bus,
    const uint8_t* data,
    size_t data_size,
    kl_audio_track** out_track);

/*
 * Creates a streaming track backed by a custom interleaved float32 PCM pull
 * source. miniaudio automatically resamples sample_rate to the engine rate.
 * - length_frames: total length in PCM frames, or < 0 for unbounded streams.
 * - seek_cb: optional seek callback; NULL marks the source as non-seekable.
 * - bus: optional mixer bus (NULL attaches to the engine endpoint).
 */
KL_AUDIO_API kl_audio_result kl_audio_track_create_from_pcm_source(
    kl_audio_engine* engine,
    kl_audio_bus* bus,
    uint32_t sample_rate,
    uint32_t channels,
    int64_t length_frames,
    kl_pcm_read_fn read_cb,
    kl_pcm_seek_fn seek_cb,
    void* user_data,
    kl_audio_track** out_track);

/*
 * Synchronously stops, detaches, and destroys a track before returning.
 * Guarantees that any custom kl_pcm_read_fn / kl_pcm_seek_fn callbacks are no
 * longer running and will never fire again once this call returns, so callers
 * can safely free user_data / GCHandle immediately afterward.
 * Must NOT be called from inside a kl_pcm_read_fn / kl_pcm_seek_fn callback.
 * Safe to call with NULL.
 */
KL_AUDIO_API void kl_audio_track_destroy(kl_audio_track* track);

KL_AUDIO_API kl_audio_result kl_audio_track_start(kl_audio_track* track);
KL_AUDIO_API kl_audio_result kl_audio_track_stop(kl_audio_track* track);

/*
 * Seeks the track to frame_index in the track's native PCM sample rate.
 * Returns KL_AUDIO_ERR_INVALID_ARG for non-seekable custom PCM sources.
 */
KL_AUDIO_API kl_audio_result kl_audio_track_seek_pcm(kl_audio_track* track, uint64_t frame_index);

/*
 * Reads batched playback state for the track. Any out_* pointer may be NULL.
 * - out_frame: current cursor in native PCM frames.
 * - out_length_frames: total native PCM frames, or -1 if unbounded/unknown.
 * - out_sample_rate: track's native PCM sample rate in Hz.
 * - out_is_playing: 1 if currently playing, 0 otherwise.
 * - out_at_end: 1 if playback reached the end, 0 otherwise.
 */
KL_AUDIO_API kl_audio_result kl_audio_track_get_cursor_state(
    kl_audio_track* track,
    uint64_t* out_frame,
    int64_t* out_length_frames,
    uint32_t* out_sample_rate,
    int32_t* out_is_playing,
    int32_t* out_at_end);

KL_AUDIO_API kl_audio_result kl_audio_track_set_looping(kl_audio_track* track, int32_t looping);
KL_AUDIO_API kl_audio_result kl_audio_track_set_volume(kl_audio_track* track, float volume);
KL_AUDIO_API kl_audio_result kl_audio_track_set_pan(kl_audio_track* track, float pan);
KL_AUDIO_API kl_audio_result kl_audio_track_set_pitch(kl_audio_track* track, float pitch);

/* ========================================================================= */
/* Sample & Channel (Pre-Decoded Float32 PCM + Polyphonic Voices)            */
/* ========================================================================= */

/*
 * Decodes an entire audio asset from memory (WAV, OGG Vorbis, MP3, FLAC) into
 * an immutable native float32 PCM buffer suitable for zero-copy polyphonic
 * playback via kl_audio_sample_play().
 */
KL_AUDIO_API kl_audio_result kl_audio_sample_create_from_memory(
    const uint8_t* data,
    size_t data_size,
    kl_audio_sample** out_sample);

/*
 * Releases the caller's handle to the sample. Underlying PCM memory is kept
 * alive until any active channels spawned from this sample are destroyed.
 * Safe to call with NULL.
 */
KL_AUDIO_API void kl_audio_sample_destroy(kl_audio_sample* sample);

/*
 * Retrieves decoded PCM metadata for a sample. Any out_* pointer may be NULL.
 */
KL_AUDIO_API kl_audio_result kl_audio_sample_get_info(
    const kl_audio_sample* sample,
    uint64_t* out_frame_count,
    uint32_t* out_sample_rate,
    uint32_t* out_channels);

/*
 * Starts a new polyphonic playback voice for sample on engine (optionally
 * routed to bus). Initial volume, pan, and pitch are applied before starting
 * playback to avoid first-quantum glitches.
 */
KL_AUDIO_API kl_audio_result kl_audio_sample_play(
    kl_audio_engine* engine,
    kl_audio_sample* sample,
    kl_audio_bus* bus,
    float volume,
    float pan,
    float pitch,
    kl_audio_channel** out_channel);

/*
 * Synchronously stops, detaches, and destroys a sample channel.
 * Safe to call with NULL.
 */
KL_AUDIO_API void kl_audio_channel_destroy(kl_audio_channel* channel);

KL_AUDIO_API kl_audio_result kl_audio_channel_stop(kl_audio_channel* channel);

/*
 * Returns 1 if the channel is currently playing, or 0 if stopped, finished,
 * or channel is NULL.
 */
KL_AUDIO_API int32_t kl_audio_channel_is_playing(kl_audio_channel* channel);

KL_AUDIO_API kl_audio_result kl_audio_channel_set_volume(kl_audio_channel* channel, float volume);
KL_AUDIO_API kl_audio_result kl_audio_channel_set_pan(kl_audio_channel* channel, float pan);
KL_AUDIO_API kl_audio_result kl_audio_channel_set_pitch(kl_audio_channel* channel, float pitch);

#ifdef __cplusplus
}
#endif

#endif /* KL_AUDIO_H */
