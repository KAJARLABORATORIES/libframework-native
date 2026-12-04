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

## Packages

| Package ID | Native Library | Release Tag | Contents |
| :--- | :--- | :--- | :--- |
| `kajarlabs.Framework.NativeLibraries.Audio` | `kl_audio` (`kl_audio.dll`, `libkl_audio.so`, `libkl_audio.dylib`) | `audio/v*` | `miniaudio` (`0.11.26`) + `stb_vorbis` (`1.25`) + opaque C99 shim (`ABI v1`) |

## Building & Testing Locally

```bash
# Configure and build Release
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release

# Run native C smoke tests
ctest --test-dir build -C Release --output-on-failure

# Verify exported ABI symbols (zero leaked third-party symbols)
bash scripts/verify-exports.sh <win-x64|linux-x64|osx-arm64> <path-to-kl_audio-binary>
```

## Releasing

Each native package uses its own SemVer tag prefix so subsystems can release independently via NuGet.org **OIDC Trusted Publishing** (no static API keys):

1. Ensure the organization variable `NUGET_USER` is configured and a NuGet.org Trusted Publishing policy matches `KAJARLABORATORIES/libframework-native`, workflow `release.yml`, and environment `nuget-release`.
2. Push a tag matching `audio/v<semver>` (for example, `audio/v0.1.0`).
3. GitHub Actions builds, tests, and verifies exports across `win-x64`, `linux-x64`, and `osx-arm64`, packs `kajarlabs.Framework.NativeLibraries.Audio.<semver>.nupkg`, attaches it to a GitHub Release, and publishes it to NuGet.org using `NuGet/login`.

## License

First-party shims, build scripts, and packaging files in this repository are licensed under the [MIT License](LICENSE). Third-party vendored libraries retain their original licenses as documented in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
