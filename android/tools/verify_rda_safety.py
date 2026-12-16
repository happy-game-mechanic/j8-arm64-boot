#!/usr/bin/env python3
"""Static regression checks for DroidDiag Read-Only Device Audit (RDA.2–RDA.6).

Run from any working directory:
    python3 android/tools/verify_rda_safety.py

These checks inspect source/configuration only. They do not build the APK,
exercise Android framework APIs, or replace physical-device testing.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "android" / "app"
AUDIT = APP / "src/main/java/org/droiddiag/app/audit/DeviceAuditActivity.kt"
MANIFEST = APP / "src/main/AndroidManifest.xml"
GRADLE = APP / "build.gradle.kts"

errors = []
checks = 0


def require(condition, message):
    global checks
    checks += 1
    if not condition:
        errors.append(message)


def read(path):
    if not path.is_file():
        errors.append(f"Missing required file: {path.relative_to(ROOT)}")
        return ""
    return path.read_text(encoding="utf-8")


source = read(AUDIT)
manifest = read(MANIFEST)
gradle = read(GRADLE)

# Android 10 / scoped-storage baseline.
min_sdk = re.search(r"minSdk\s*=\s*(\d+)", gradle)
target_sdk = re.search(r"targetSdk\s*=\s*(\d+)", gradle)
require(bool(min_sdk) and int(min_sdk.group(1)) >= 29,
        "RDA requires minSdk 29+ for MediaStore.Downloads.")
require(bool(target_sdk) and int(target_sdk.group(1)) == 29,
        "Unexpected targetSdk change; review scoped-storage assumptions.")
for permission in (
    "READ_EXTERNAL_STORAGE", "WRITE_EXTERNAL_STORAGE",
    "MANAGE_EXTERNAL_STORAGE", "WRITE_SETTINGS",
):
    require(permission not in manifest,
            f"Forbidden broad/privileged permission declared: {permission}")

# Device identity: public Build APIs only; exclude personal identifiers.
for token in ("Build.MANUFACTURER", "Build.MODEL", "Build.VERSION.RELEASE",
              "Build.getRadioVersion()", "Build.SUPPORTED_ABIS"):
    require(token in source, f"Expected public identity source missing: {token}")
for token in ("getDeviceId(", "getImei(", "ANDROID_ID", "SERIAL",
              "TelephonyManager", "SystemProperties"):
    require(token not in source,
            f"Personal identifier or hidden API reference detected: {token}")

# Boot security: reads only; OEM preference, actual lock and verified state distinct.
for token in ("Settings.Global.getString", "oem_unlock_enabled",
              "ro.boot.flash.locked", "ro.boot.vbmeta.device_state",
              "ro.boot.verifiedbootstate", "ro.boot.veritymode"):
    require(token in source, f"Boot-security read missing: {token}")
for token in ("Settings.Global.put", "Settings.Secure.put",
              "Settings.System.put", "setprop", "su "):
    require(token not in source, f"Potential device-setting write/root command: {token}")
require('ProcessBuilder("/system/bin/getprop", key)' in source,
        "Boot property reads must invoke getprop directly without a shell.")

# Partition and device-tree inspection must remain metadata-only and allowlisted.
require('private const val SOURCE = "/proc/partitions"' in source,
        "Partition inventory must use /proc/partitions metadata.")
for token in ("/dev/" + "block", "/sys/" + "block", "mount(", "umount", "dd if="):
    require(token not in source, f"Raw storage/mount operation detected: {token}")
for token in ('"model" to "Device-tree model"',
              '"compatible" to "Device-tree compatible"',
              '"name" to "Device-tree root name"',
              '"/proc/device-tree"', '"/sys/firmware/devicetree/base"',
              "MAX_DESCRIPTOR_BYTES = 4096"):
    require(token in source, f"Device-tree allowlist/size bound missing: {token}")
for token in ('"serial-number"', '"bootargs"', '"chosen"', '"memory"'):
    require(token not in source, f"Sensitive/unapproved device-tree node present: {token}")

# Android logical storage-volume inventory must use public metadata only.
for token in ("StorageManager::class.java", "manager.storageVolumes",
              "volume.getDescription(activity)", "volume.isPrimary",
              "volume.isRemovable", "Android-visible storage volumes"):
    require(token in source, f"Android logical-volume metadata inspection missing: {token}")
require("volume.uuid" not in source and "volume.getUuid" not in source,
        "Storage-volume UUIDs must not be collected.")
require("getDirectory()" not in source and "getPath()" not in source,
        "Storage-volume filesystem paths must not be collected.")
require("Android logical storage volumes, not a physical partition map" in source,
        "Logical volumes must not be represented as a physical partition map.")

# Export: explicit Downloads collection, scoped storage, unique names, pending publish.
for token in ("MediaStore.Downloads.EXTERNAL_CONTENT_URI",
              "Environment.DIRECTORY_DOWNLOADS", "MediaStore.MediaColumns.RELATIVE_PATH",
              "MediaStore.MediaColumns.IS_PENDING", "findUnusedName",
              "MAX_NAME_ATTEMPTS = 100", "RDA-Report-Export",
              "Save audit report to Downloads"):
    require(token in source, f"RDA.6 export safeguard missing: {token}")
require("resolver.insert(collection, values)" in source,
        "Export must create a new MediaStore item.")
require("resolver.delete(" not in source,
        "Exporter must not delete files automatically.")
require("FileOutputStream" not in source and "MANAGE_EXTERNAL_STORAGE" not in source,
        "Exporter must not bypass scoped storage.")
require("latestReport = null" in source and "exportButton.isEnabled = false" in source,
        "A stale report must not remain exportable during refresh.")
require("catch (_: SecurityException)" in source and
        "catch (_: java.io.IOException)" in source,
        "Export must handle permission and I/O failures.")

if errors:
    print(f"RDA static safety checks: FAILED ({len(errors)} issue(s), {checks} checks)")
    for error in errors:
        print(f" - {error}")
    sys.exit(1)

print(f"RDA static safety checks: PASSED ({checks} checks)")
print("Scope: source/configuration only; Android build and device tests remain separate.")
