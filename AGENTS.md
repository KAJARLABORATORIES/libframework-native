# kajarlabs.Framework.NativeLibraries — working conventions

## Language
English for everything in the repository and on GitHub: code, comments, docs, commit messages, issues, PRs.

## Purpose & Repository Layout
This repository builds and packages native C/C++ libraries and opaque C99 ABI shims per RID (`win-x64`, `linux-x64`, `osx-arm64`) as NuGet packages consumed by `kajarlabs.Framework` (`KAJARLABORATORIES/libframework`), keeping core .NET builds free of C/C++ toolchain requirements.

- `src/<lib>/` — First-party opaque C99 ABI shims (`<lib>.h`, `<lib>.c`, `CMakeLists.txt`).
- `vendor/` — Pinned upstream third-party C/C++ sources (each registered in `THIRD-PARTY-NOTICES.md`).
- `tests/<lib>/` — Native C smoke tests executed on every CI platform (`ctest`).
- `packaging/` — Per-library NuGet packaging definitions (`kajarlabs.Framework.NativeLibraries.<Area>.csproj` / `.nuspec`).
- `scripts/` — Local build and verification scripts.

## Workflow & Gates
- Every change starts from an issue.
- When creating GitHub issues, always populate **Type** (`Task`, `Feature`, or `Bug`), **Fields** (`Priority`), **Milestone** (when applicable), and **Relationships** (`Blocked by` / `Blocking` dependencies).
- **Plan first:** When asked to work on an issue, inspect the affected files and output an implementation plan (files to touch, ABI changes, test/packaging strategy). Wait for explicit approval before editing files.
- Branch name: `<type>/<issue-number>-<short-slug>`, e.g. `feat/2-kl-audio-shim`.
- Target branch for all PRs is `develop` (`gh pr create --base develop`). One issue per PR when possible.
- PR body must follow `.github/pull_request_template.md` and include `Closes #<issue-number>`.
- Never push directly to `develop` after bootstrap. Never force-push a pushed branch. Never merge a PR unless explicitly instructed.

## Commits & Labels
- Conventional Commits: `feat`, `fix`, `docs`, `ci`, `chore`, `test`, `refactor`. Append `!` for breaking ABI changes (`feat!:`).
- **Atomic commits:** Never bundle large or multi-concern changes into a single monolithic commit. Split work into small, logical, cohesive commits (e.g., vendored dependency update, ABI header/shim, CMake/tests, packaging/CI) so each commit is focused and reviewable.
- Exactly one primary label per PR: `feature`, `fix`, `docs`, `ci`, `chore`, or `dependencies`.
- Add `breaking-change` when introducing an incompatible ABI change (and bump the exported `*_abi_version()`).
- Add relevant `area:*` labels (required for `feature`, `fix`, `ci`, or `chore` touching code/build).
- Labels exist only in `.github/labels.yml`. Never create labels via CLI or UI.

## Native ABI & Build Rules
- **Opaque C99 ABI:** Public headers in `src/<lib>/<lib>.h` must expose only opaque handle pointers (`typedef struct foo foo;`), fixed-width C99 integers (`int32_t`, `int64_t`, `uint64_t`, `uint8_t`, `size_t`), IEEE-754 floats (`float`, `double`), and flat C function pointers. Never expose platform-dependent third-party structs across the DLL/shared-library boundary.
- **Explicit ABI versioning:** Every library exports an `int32_t <lib>_abi_version(void)` function checked at load time by managed `[LibraryImport]` callers.
- **Explicit symbol export:** Build with `-fvisibility=hidden` on Linux/macOS and explicit `KL_*_API` (`__declspec(dllexport)` / `__attribute__((visibility("default")))`) annotations on exported symbols only.
- **Strict compiler warnings:** Enable `-Wall -Wextra -Werror` (GCC/Clang) and `/W4 /WX` (MSVC) on first-party shim code (`src/` and `tests/`). Isolate third-party vendor warnings cleanly.
- **Memory & callback safety:** Never require managed callers to pin GC arrays across async playback; copy buffers when ownership crosses the boundary, and guarantee synchronous stop/teardown inside `*_destroy` before returning so managed `GCHandle` callbacks cannot fire after destruction.
- **Third-party notices:** Every vendored library and its license must be pinned to a documented upstream version/commit and recorded in `THIRD-PARTY-NOTICES.md`.
- **Per-library NuGet packaging:** Package each native subsystem independently (`kajarlabs.Framework.NativeLibraries.Audio`, future `*.FFmpeg`, etc.) under `runtimes/{rid}/native/` (`win-x64`, `linux-x64`, `osx-arm64`) so consumers only pull the native binaries they actually use.
