#!/usr/bin/env python3
"""Validate consistency of a DroidDiag Read-Only Device Audit report.

This checks report structure and cross-field semantics only. It does not read
from Android, inspect storage, or infer physical firmware/partition layout.
Usage: python3 android/tools/verify_rda_report.py REPORT.txt
       python3 android/tools/verify_rda_report.py --self-test
"""
from pathlib import Path
import re
import sys

SECTIONS = (
    "RDA.2 · DEVICE AND BUILD IDENTIFICATION",
    "RDA.3 · BOOT SECURITY INSPECTION",
    "RDA.4 · READ-ONLY PARTITION METADATA INVENTORY",
    "RDA.5 · READ-ONLY KERNEL AND DEVICE-TREE INSPECTION",
    "RDA.9 · ANDROID-VISIBLE STORAGE VOLUMES",
    "SAFETY",
)
BOOT_FIELDS = {
    "OEM unlocking permission setting": {"ENABLED", "DISABLED", "UNKNOWN"},
    "Actual bootloader lock state": {"LOCKED", "UNLOCKED", "UNKNOWN"},
    "Verified Boot state": {"GREEN", "YELLOW", "ORANGE", "RED", "UNKNOWN"},
    "dm-verity mode": {"ENFORCING", "EIO", "LOGGING", "DISABLED", "UNKNOWN"},
}


def validate(report):
    errors = []
    if not report.startswith("READ-ONLY DEVICE AUDIT"):
        errors.append("Missing report header.")
    for section in SECTIONS:
        if section not in report:
            errors.append(f"Missing required section: {section}")

    boot = report.split("RDA.3 · BOOT SECURITY INSPECTION", 1)
    if len(boot) == 2:
        boot = boot[1].split("RDA.4 ·", 1)[0]
        for label, allowed in BOOT_FIELDS.items():
            match = re.search(
                rf"^{re.escape(label)}:\\s*(.+?)\\s*$",
                boot, re.MULTILINE
            )
            if not match:
                errors.append(f"Missing boot-security field: {label}")
                continue
            value = match.group(1).strip()
            if value not in allowed:
                errors.append(f"Invalid {label} value: {value}")
            field_tail = boot[match.end():].splitlines()
            if not any(line.strip().startswith("Status:") for line in field_tail[:2]):
                errors.append(f"Missing status for boot-security field: {label}")
            if not any(line.strip().startswith("Source:") for line in field_tail[:3]):
                errors.append(f"Missing source for boot-security field: {label}")

    partition = report.split("RDA.4 · READ-ONLY PARTITION METADATA INVENTORY", 1)
    if len(partition) == 2:
        partition = partition[1].split("RDA.9 ·", 1)[0]
        count = re.search(r"^Entries:\\s*(\\d+)\\s*$", partition, re.MULTILINE)
        if not count:
            errors.append("Missing numeric RDA.4 Entries count.")
        else:
            rows = re.findall(
                r"^[A-Za-z0-9._-]+\\s+major:minor=\\d+:\\d+\\s+size=\\d+ KiB",
                partition, re.MULTILINE
            )
            if len(rows) != int(count.group(1)):
                errors.append(
                    f"RDA.4 entry count says {count.group(1)} but found {len(rows)} rows."
                )

    volumes = report.split("RDA.9 · ANDROID-VISIBLE STORAGE VOLUMES", 1)
    if len(volumes) == 2:
        volumes = volumes[1].split("RDA.5 ·", 1)[0]
        if "Android logical storage volumes, not a physical partition map" not in volumes:
            errors.append("RDA.9 must explicitly distinguish logical volumes from physical partitions.")
        if not re.search(r"^Status:\\s*[A-Z_]+\\s*$", volumes, re.MULTILINE):
            errors.append("Missing RDA.9 status.")
        if not re.search(r"^Entries:\\s*\\d+\\s*$", volumes, re.MULTILINE):
            errors.append("Missing numeric RDA.9 Entries count.")

    safety = report.split("SAFETY", 1)
    if len(safety) == 2:
        safety = safety[1]
        for phrase in (
            "no settings changed",
            "OEM unlocking permission, bootloader lock, and Verified Boot are separate",
            "Missing or inaccessible properties are UNKNOWN, not inferred",
        ):
            if phrase.lower() not in safety.lower():
                errors.append(f"Missing safety statement: {phrase}")

    return errors


def self_test():
    sample = """READ-ONLY DEVICE AUDIT
Collected: test

RDA.2 · DEVICE AND BUILD IDENTIFICATION
Model: Example
RDA.3 · BOOT SECURITY INSPECTION
OEM unlocking permission setting: UNKNOWN
  Status: UNKNOWN
  Source: Settings.Global.oem_unlock_enabled
Actual bootloader lock state: LOCKED
  Status: READ_SUCCESS
  Source: ro.boot.flash.locked
Verified Boot state: GREEN
  Status: READ_SUCCESS
  Source: ro.boot.verifiedbootstate
dm-verity mode: UNKNOWN
  Status: UNKNOWN
  Source: ro.boot.veritymode
RDA.4 · READ-ONLY PARTITION METADATA INVENTORY
Source: /proc/partitions
Status: NOT_PRESENT_OR_HIDDEN
Entries: 0
RDA.9 · ANDROID-VISIBLE STORAGE VOLUMES
These are Android logical storage volumes, not a physical partition map.
Status: READ_SUCCESS
Entries: 0
RDA.5 · READ-ONLY KERNEL AND DEVICE-TREE INSPECTION
Kernel release: Unavailable
SAFETY
- Read-only inspection; no settings changed
- OEM unlocking permission, bootloader lock, and Verified Boot are separate
- Missing or inaccessible properties are UNKNOWN, not inferred
"""
    failures = validate(sample)
    if failures:
        raise SystemExit("Self-test failed: " + "; ".join(failures))
    broken = sample.replace("Actual bootloader lock state: LOCKED", "Actual bootloader lock state: GREEN")
    if not any("Invalid Actual bootloader lock state" in item for item in validate(broken)):
        raise SystemExit("Self-test failed: invalid boot state was not rejected.")
    print("RDA report validator self-tests: PASSED (valid and invalid fixtures)")


def main():
    if len(sys.argv) == 2 and sys.argv[1] == "--self-test":
        self_test()
        return 0
    if len(sys.argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    path = Path(sys.argv[1])
    try:
        report = path.read_text(encoding="utf-8")
    except OSError as exc:
        print(f"Cannot read report: {exc}", file=sys.stderr)
        return 2
    errors = validate(report)
    if errors:
        print(f"RDA report validation: FAILED ({len(errors)} issue(s))")
        for error in errors:
            print(f" - {error}")
        return 1
    print("RDA report validation: PASSED")
    print("Scope: report consistency only; no physical partition or firmware inference.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
