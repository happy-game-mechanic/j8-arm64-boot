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


## S1 — Guest storage integration

The Android controller can attach an optional disk image selected through the Storage Access Framework. The image is read into a bounded (maximum 64 MiB), sector-aligned in-memory copy and supplied to DDVM at machine initialization. DDVM performs its existing direct ext2, MBR, and GPT filesystem discovery over that virtual block device. The UI reports device geometry and whether ext2 mounted.

Guest block writes affect only the in-memory copy. The selected source document is never opened for writing, and changes are discarded when the engine is destroyed or the app process ends. Persistent export, USB access, and formatting are not part of S1.


## S2 — Read-only USB device detection

The Android controller automatically enumerates USB host devices when the app
starts/resumes and refreshes its status on USB attach/detach broadcasts. It
identifies USB interfaces reporting the USB mass-storage class and displays
available product and vendor/product identifiers.

This stage performs descriptor/interface discovery only. It does not request
USB-device permission, claim an interface, issue SCSI commands, read sectors,
mount partitions, attach USB storage to DDVM, or write to the device. The
existing SAF disk-image picker remains a separate S1 image-import path.

USB host support is declared optional so the APK remains installable on devices
without USB host capability. Actual detection depends on the handset, OTG
adapter, USB device, and Android USB-host stack. Some Android mass-storage
devices may be managed by the system storage stack and may not appear as
mass-storage interfaces through UsbManager; physical-device validation is
required before selecting the next USB block-access design.
