# j8-arm64-boot
Experimental ARM64 bare-metal bootloader and minimal OS for the Samsung Galaxy J8 (SM-J810GF, Qualcomm Snapdragon 450). Starting with a 64-bit Hello World prototype, then developing hardware initialization, USB storage support, and a simple reboot interface.


## M83 — ext2 double-indirect cross-branch data-pointer integrity

The read-only ext2 inode validator rejects duplicate data-block references when they appear in separate leaf blocks of a double-indirect tree. Sparse entries and distinct allocated data blocks remain valid. Regression coverage exercises both the rejected alias and a valid non-aliased control image.


## M84 — ext2 triple-indirect cross-branch data-pointer integrity

The read-only ext2 inode validator rejects duplicate data-block references when they occur in separate middle branches of a triple-indirect tree. Distinct allocated data blocks across those branches remain valid. Regression coverage exercises both the rejected alias and a valid non-aliased control image.
