# kajarlabs.Framework.NativeLibraries.Audio

Prebuilt native `kl_audio` shared libraries (`miniaudio` + `stb_vorbis` + opaque C99 ABI shim) for [`kajarlabs.Framework`](https://github.com/KAJARLABORATORIES/libframework).

## Included Runtime Binaries

- `runtimes/win-x64/native/kl_audio.dll`
- `runtimes/linux-x64/native/libkl_audio.so`
- `runtimes/osx-arm64/native/libkl_audio.dylib`

## Supported Codecs & Features

- Built-in decoding for **WAV**, **OGG Vorbis**, **MP3**, and **FLAC**
- Hierarchical mixer buses (`ma_sound_group`), streaming tracks, pre-decoded polyphonic samples, and custom float32 PCM pull sources
- Stable opaque C99 ABI (`kl_audio_abi_version() == 1`) designed for .NET `[LibraryImport("kl_audio")]` and NativeAOT

## Licenses

First-party shim code is licensed under the MIT License (`LICENSE`). Third-party vendored libraries (`miniaudio`, `stb_vorbis`) retain their original licenses as documented in `THIRD-PARTY-NOTICES.md`.
