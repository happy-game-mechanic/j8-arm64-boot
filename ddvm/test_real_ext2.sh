#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/ddvm-real-ext2.XXXXXX")
payload="$work/payload.bin"
dd if=/dev/zero bs=60000 count=1 2>/dev/null | tr '\000' 'A' > "$payload"
for block_size in 1024 2048 4096; do
    image="$work/ext2-${block_size}.img"
    truncate -s 40M "$image"
    mke2fs -q -t ext2 -F -b "$block_size" -I 128 \
        -O none,filetype,sparse_super "$image"
    debugfs -w -R "mkdir /docs" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/nested" "$image" >/dev/null 2>&1
    debugfs -w -R "write $payload /docs/nested/hello.txt" "$image" >/dev/null 2>&1
    e2fsck -fn "$image" >/dev/null
    "$root/test_ext2_image" "$image" "$block_size"
done

# Writable creation is tested separately on a deliberately single-group image.
for block_size in 1024 2048 4096; do
    image="$work/create-${block_size}.img"
    truncate -s "$((8192 * block_size))" "$image"
    mke2fs -q -t ext2 -F -b "$block_size" -g 8192 -I 128 \
        -O none,filetype,sparse_super "$image"
    debugfs -w -R "mkdir /docs" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/nested" "$image" >/dev/null 2>&1
    debugfs -w -R "write $payload /docs/nested/hello.txt" "$image" >/dev/null 2>&1
    e2fsck -fn "$image" >/dev/null
    "$root/test_ext2_image" "$image" "$block_size" --create
    e2fsck -fn "$image" >/dev/null
done

# Directory growth is exercised on single-group images after filling the
# original directory block with long, zero-length filenames.
for block_size in 1024 2048 4096; do
    image="$work/grow-${block_size}.img"
    truncate -s "$((8192 * block_size))" "$image"
    mke2fs -q -t ext2 -F -b "$block_size" -g 8192 -I 128 \
        -O none,filetype,sparse_super "$image"
    debugfs -w -R "mkdir /docs" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/nested" "$image" >/dev/null 2>&1
    debugfs -w -R "write $payload /docs/nested/hello.txt" "$image" >/dev/null 2>&1
    e2fsck -fn "$image" >/dev/null
    "$root/test_ext2_image" "$image" "$block_size" --grow
    e2fsck -fn "$image" >/dev/null
done
