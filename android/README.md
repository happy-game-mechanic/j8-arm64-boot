# DroidDiag Android frontend (A1)

Standalone Android application module for the DroidDiag ARM32 DDVM project.
Targets Android 10 (API 29+) and builds the `armeabi-v7a` native ABI.

## Included in A1

- Native Android launcher activity and controller screen.
- Guest ELF and disk-image selection through the Storage Access Framework.
- Persistable document read grants when supported by the selected provider.
- Start, stop, and reset controls that explicitly report engine integration is
  pending. They do not claim to start or control a VM.
- JNI shared-library load/version smoke test.
- GitHub Actions debug APK build and artifact upload.

## Deliberate boundary

A1 does not execute DDVM, parse/load the selected files, or attach disk storage.
Selected document URIs are frontend state only. A2 implements the native bridge
to DDVM and connects the controls. S1/S4 address guest storage and persistence.

## Build

Requires JDK 17, Gradle 8.9, Android SDK platform 35, NDK 27.2.12479018,
and CMake 3.22.1.

```sh
gradle --no-daemon -p android :app:assembleDebug
```

The APK is produced at
`android/app/build/outputs/apk/debug/app-debug.apk`.
