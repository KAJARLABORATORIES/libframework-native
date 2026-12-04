# libframework-native

Prebuilt native libraries and C99 shims for [`kajarlabs.Framework`](https://github.com/KAJARLABORATORIES/libframework).

## Packages

| Package | Library | RIDs | Release Tag |
| :--- | :--- | :--- | :--- |
| `kajarlabs.Framework.NativeLibraries.Audio` | `kl_audio` (`miniaudio` + `stb_vorbis`) | `win-x64`, `linux-x64`, `osx-arm64` | `audio/v*` |

## Building

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
bash scripts/verify-exports.sh <win-x64|linux-x64|osx-arm64> <path-to-kl_audio-binary>
```

## Releasing

Push a tag matching `audio/v<semver>` (for example, `audio/v0.1.0`). GitHub Actions builds all RIDs, creates a GitHub Release, and publishes to NuGet.org via Trusted Publishing (`nuget-release`).

## License

MIT ([LICENSE](LICENSE)). Third-party libraries are listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
