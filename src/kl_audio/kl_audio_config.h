#ifndef KL_AUDIO_CONFIG_H
#define KL_AUDIO_CONFIG_H

/*
 * Shared miniaudio build configuration included by both kl_audio_vendor.c and
 * kl_audio.c so every translation unit sees identical miniaudio struct layouts.
 */
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_ENCODING

#endif /* KL_AUDIO_CONFIG_H */
