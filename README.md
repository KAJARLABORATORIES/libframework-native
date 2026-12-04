# libframework-native

Prebuilt native C/C++ libraries and opaque C99 ABI shims packaged per Runtime Identifier (RID) for [`kajarlabs.Framework`](https://github.com/KAJARLABORATORIES/libframework).

## Goals

- **Zero C/C++ toolchain required in `libframework`:** Core .NET builds, tests, and NativeAOT publishes consume prebuilt NuGet packages (`runtimes/{rid}/native/`) rather than compiling C/C++ on every commit.
- **Stable, NativeAOT-friendly C99 ABIs:** Every native library exposes flat functions, opaque handle pointers, fixed-width integer types, and explicit ABI versioning (`*_abi_version()`), allowing identical `[LibraryImport]` P/Invoke declarations across platforms.
- **Per-subsystem packaging:** Each native library ships in its own NuGet package so downstream applications only download what they use.

## Supported Runtime Identifiers (RIDs)

- `win-x64`
- `linux-x64`
- `osx-arm64`

## Planned Packages

| Package ID | Native Library | Contents |
| :--- | :--- | :--- |
| `kajarlabs.Framework.NativeLibraries.Audio` | `kl_audio` (`kl_audio.dll`, `libkl_audio.so`, `libkl_audio.dylib`) | `miniaudio` + `stb_vorbis` + opaque C99 shim |

## License

First-party shims, build scripts, and packaging files in this repository are licensed under the [MIT License](LICENSE). Third-party vendored libraries retain their original licenses as documented in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
