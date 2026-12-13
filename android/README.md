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


## S2 — Android-managed read-only USB storage discovery

USB attachment continues to be detected through Android USB-host descriptors.
For storage inspection, the controller now uses Android's mounted removable
volume API instead of trying to claim the USB Mass Storage interface.

The app requests Android's read-only external-storage permission when a USB
mass-storage device is detected. It then enumerates removable StorageVolume
objects and inspects the mounted volume directory where Android exposes a
public filesystem path. On API 29, the path is matched only from Android-
provided app-specific external-files paths and the reported volume UUID; the
app does not guess device paths.

Inspection is bounded to directory names: up to 512 root entries and up to 128
entries in selected EFI/boot/Ventoy directories. It looks for names that may
indicate Ventoy, EFI boot files, boot directories, or ISO images. It does not
open file contents, mount partitions itself, claim USB interfaces, issue SCSI
commands, attach the USB to DDVM, or write to the device.

This is filesystem-level discovery, not raw MBR/GPT inspection. Android may
deny access to the mounted volume root, and some Android versions or device
configurations may expose only app-specific paths. In that case the app reports
the limitation rather than bypassing Android's storage controls. Direct raw
sector access remains out of scope. Physical handset validation is required.
