# RDA.10 — Report consistency validation

## Purpose

RDA.10 adds an offline validator for exported Read-Only Device Audit reports.
It checks report structure and selected cross-field semantics. It does not
collect device data, access Android APIs, inspect storage, or infer firmware
and physical partition layout.

## Validation rules

- Require the RDA.2, RDA.3, RDA.4, RDA.5, RDA.9, and SAFETY sections.
- Restrict OEM-unlock permission, bootloader-lock, Verified Boot, and dm-verity
  values to their documented states.
- Require a status and source alongside each boot-security field.
- Compare the RDA.4 entry count with the number of emitted partition metadata
  rows.
- Require RDA.9 to identify its entries as Android logical storage volumes,
  not a physical partition map.
- Require the report's read-only and unknown-is-not-inferred safety statements.

Run the validator against an exported report:

```sh
python3 android/tools/verify_rda_report.py /path/to/DroidDiag_Device_Audit.txt
```

Run its positive and negative fixtures:

```sh
python3 android/tools/verify_rda_report.py --self-test
```

The self-test is included in the existing RDA debug workflow. It does not
trigger an Android APK workflow by itself.

## Physical-device observation baseline

The report `DroidDiag_Device_Audit_20261216_214141.txt`, collected on
2026-12-16 at 21:41:28 +0530, records these observations for the Samsung
SM-J810GF running Android 10:

| Area | Observed result |
|---|---|
| OEM unlocking permission setting | UNKNOWN |
| Actual bootloader lock state | LOCKED |
| Verified Boot | GREEN |
| dm-verity mode | UNKNOWN |
| `/proc/partitions` | NOT_PRESENT_OR_HIDDEN; zero entries exposed |
| Android-visible storage | Two logical volumes: internal shared storage and SD card |
| Kernel/device-tree descriptors | Unavailable or permission denied |

These are observations from the app's accessible Android interfaces at that
collection time. They do not establish the complete physical partition map,
firmware layout, ability to unlock the bootloader, or ability to boot from USB.
The two Android-visible storage volumes are not evidence of two physical
partitions.

## Safety boundary

RDA.10 is report-only. It does not request root, use hidden APIs, read raw
block devices or partition contents, change settings, unlock the bootloader,
flash firmware, or modify user files. A validator pass means only that the
report satisfies the implemented consistency rules; it is not a hardware
integrity attestation or a substitute for physical-device testing.
