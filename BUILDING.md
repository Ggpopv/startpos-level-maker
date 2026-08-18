# Building Better Practice

This project targets Geometry Dash **2.2081** and is configured for the official Geode **5.9.0 SDK**. The source is platform-neutral at the mod layer, but each Geode binary must be compiled for its target platform.

## Requirements

Install the official Geode CLI and SDK, then install the matching loader binaries for the target platform. The project also requires CMake, Ninja, a C++23-capable compiler, and the platform SDK. Android builds require an Android NDK with Clang 19 or newer. The generated manifest requires `blueblock6.cleanstartpos` version 2.0.6 or newer.

## Windows 64-bit

Use Geode’s clang-msvc cross-toolchain on Linux or a native supported Windows toolchain. Configure the project with `GEODE_TARGET_PLATFORM=Win64`, then build and package the resulting `manus.better-practice.dll`.

## Android64

Configure with the Android NDK toolchain, `GEODE_TARGET_PLATFORM=Android64`, `ANDROID_ABI=arm64-v8a`, and an Android API level accepted by the Geode SDK. Package the resulting `manus.better-practice.android64.so`.

## Android32

Configure with `GEODE_TARGET_PLATFORM=Android32`, `ANDROID_ABI=armeabi-v7a`, and the same NDK/API requirements. Package the resulting `manus.better-practice.android32.so`.

## macOS and iOS

These targets require Apple SDKs and platform-specific signing/build environments. They were not compiled in the Linux sandbox. Do not add a fabricated Apple binary to the package; instead, build the existing source project on the appropriate Apple host and pass the resulting binary to `geode package new`.

## Implementation notes

The export path creates and populates one `LevelEditorLayer`, obtains the editor’s serialized level string, saves the copy, and places that same initialized editor layer into the destination scene. It intentionally does not create a second editor instance for the same level, which avoids the one-time return-to-editor crash reported against the earlier build.

The generated Start Position writes Clean Startpos-compatible values into existing Geometry Dash fields: the captured vertical velocity is bit-preserved in `LevelSettingsObject::m_spawnGroup`, free-camera state uses `GJGameState::m_isFreeMode` through the Start Position object’s recognized field, and camera offset is stored in the Start Position control-ID field using Clean Startpos’s 30-pixel unit convention.

## Packaging

The platform-specific packages are produced with Geode CLI. A combined archive can be assembled by placing the manifest and resources together with the three platform binaries under their platform-specific names:

```sh
geode package new . \
  --binary path/to/manus.better-practice.dll \
  --output BetterPractice-win64.geode

geode package new . \
  --binary path/to/manus.better-practice.android32.so \
  --output BetterPractice-android32.geode

geode package new . \
  --binary path/to/manus.better-practice.android64.so \
  --output BetterPractice-android64.geode
```

The official documentation used during implementation is available at [Geode CLI setup](https://docs.geode-sdk.org/getting-started/geode-cli/), [SDK setup](https://docs.geode-sdk.org/getting-started/sdk/), and [IDE/cross-compilation setup](https://docs.geode-sdk.org/getting-started/ide-setup/).
