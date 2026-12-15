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

# Multi-group allocation: constrained inode groups force a new inode beyond
# group zero. All block sizes use four block groups and e2fsck checks both sides.
for block_size in 1024 2048 4096; do
    image="$work/multi-create-${block_size}.img"
    truncate -s "$((32768 * block_size))" "$image"
    mke2fs -q -t ext2 -F -b "$block_size" -g 8192 -N 128 -I 128 \
        -O none,filetype,sparse_super "$image"
    debugfs -w -R "mkdir /docs" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/nested" "$image" >/dev/null 2>&1
    debugfs -w -R "write $payload /docs/nested/hello.txt" "$image" >/dev/null 2>&1
    for n in $(seq 1 20); do
        debugfs -w -R "write /dev/null /docs/nested/fill-$n" "$image" >/dev/null 2>&1
    done
    e2fsck -fn "$image" >/dev/null
    "$root/test_ext2_image" "$image" "$block_size" --multi-create
    e2fsck -fn "$image" >/dev/null
done

for block_size in 1024 2048 4096; do
    image="$work/multi-grow-${block_size}.img"
    truncate -s "$((32768 * block_size))" "$image"
    mke2fs -q -t ext2 -F -b "$block_size" -g 8192 -N 128 -I 128 \
        -O none,filetype,sparse_super "$image"
    debugfs -w -R "mkdir /docs" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/nested" "$image" >/dev/null 2>&1
    debugfs -w -R "write $payload /docs/nested/hello.txt" "$image" >/dev/null 2>&1
    for n in $(seq 1 20); do
        debugfs -w -R "write /dev/null /docs/nested/fill-$n" "$image" >/dev/null 2>&1
    done
    e2fsck -fn "$image" >/dev/null
    "$root/test_ext2_image" "$image" "$block_size" --multi-grow
    e2fsck -fn "$image" >/dev/null
done

# Rename/move regular files and directories; e2fsck validates metadata after each run.
for block_size in 1024 2048 4096; do
    image="$work/rename-$block_size.img"
    truncate -s 40M "$image"
    mke2fs -q -t ext2 -F -b "$block_size" -I 128 \
        -O none,filetype,sparse_super "$image"
    debugfs -w -R "mkdir /docs" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/nested" "$image" >/dev/null 2>&1
    debugfs -w -R "write $payload /docs/nested/hello.txt" "$image" >/dev/null 2>&1
    e2fsck -fn "$image" >/dev/null
    "$root/test_ext2_image" "$image" "$block_size" --rename
    e2fsck -fn "$image" >/dev/null
done

# File and empty-directory deletion; independent e2fsck checks both sides.
for block_size in 1024 2048 4096; do
    image="$work/delete-$block_size.img"
    truncate -s 40M "$image"
    mke2fs -q -t ext2 -F -b "$block_size" -I 128 \
        -O none,filetype,sparse_super "$image"
    debugfs -w -R "mkdir /docs" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/nested" "$image" >/dev/null 2>&1
    debugfs -w -R "mkdir /docs/empty" "$image" >/dev/null 2>&1
    debugfs -w -R "write $payload /docs/nested/hello.txt" "$image" >/dev/null 2>&1
    e2fsck -fn "$image" >/dev/null
    "$root/test_ext2_image" "$image" "$block_size" --delete
    e2fsck -fn "$image" >/dev/null
done
