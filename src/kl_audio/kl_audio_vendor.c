/*
 * Isolated third-party translation unit for miniaudio + stb_vorbis.
 * Compiled with third-party warnings suppressed and hidden symbol visibility so
 * only explicit KL_AUDIO_API symbols from kl_audio.c are exported.
 */

#include "kl_audio_config.h"

/*
 * Include stb_vorbis header declarations BEFORE miniaudio so MA_HAS_VORBIS is
 * enabled without leaking stb_vorbis implementation macros (e.g. L/C/R) into
 * platform headers (<windows.h> / <winnt.h>) included by miniaudio.h.
 */
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

/* Now compile the full stb_vorbis implementation after miniaudio. */
#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
