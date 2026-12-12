#include "ext2.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t checksum(const uint8_t *p, size_t n) {
    uint64_t h = UINT64_C(1469598103934665603);
    for (size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    FILE *input = fopen(argv[1], "rb");
    assert(input != NULL);
    assert(fseek(input, 0, SEEK_END) == 0);
    long end = ftell(input);
    assert(end > 0 && fseek(input, 0, SEEK_SET) == 0);
    size_t image_size = (size_t)end;
    uint8_t *image = (uint8_t *)malloc(image_size);
    assert(image != NULL);
    assert(fread(image, 1u, image_size, input) == image_size);
    assert(fclose(input) == 0);

    uint32_t block_size = (uint32_t)strtoul(argv[2], NULL, 10);
    assert(block_size == 1024u || block_size == 2048u || block_size == 4096u);
    uint64_t before = checksum(image, image_size);
    ddvm_block_device device;
    ddvm_ext2_fs fs;
    assert(ddvm_block_device_init(&device, image, image_size));
    memset(&fs, 0, sizeof(fs));
    assert(ddvm_ext2_mount(&fs, &device));
    assert(fs.block_size == block_size);
    if (block_size < 4096u) assert(fs.group_count >= 2u);
    else assert(fs.group_count >= 1u);
    for (uint32_t group = 0u; group < fs.group_count; ++group) {
        ddvm_ext2_group descriptor;
        assert(ddvm_ext2_read_group(&fs, group, &descriptor));
    }

    uint32_t inode = 0u;
    assert(ddvm_ext2_lookup(&fs, "/docs/nested/hello.txt", &inode));
    assert(inode > DDVM_EXT2_ROOT_INODE);
    uint8_t contents[60000];
    size_t count = 0u;
    assert(ddvm_ext2_read_path(&fs, "/docs/nested/hello.txt", 0u,
                               contents, sizeof(contents), &count));
    assert(count == sizeof(contents));
    for (size_t i = 0; i < count; ++i) assert(contents[i] == (uint8_t)'A');

    uint8_t boundary[32];
    assert(ddvm_ext2_read_path(&fs, "/docs/nested/hello.txt",
                               12u * block_size - 7u, boundary, sizeof(boundary), &count));
    assert(count == sizeof(boundary));
    for (size_t i = 0; i < count; ++i) assert(boundary[i] == (uint8_t)'A');
    assert(ddvm_ext2_read_path(&fs, "/docs/nested/hello.txt", 60000u,
                               boundary, sizeof(boundary), &count));
    assert(count == 0u);
    assert(!ddvm_ext2_lookup(&fs, "/docs/nested/missing", &inode));
    assert(!ddvm_ext2_read_path(&fs, "/docs/nested", 0u,
                                boundary, sizeof(boundary), &count));
    assert(checksum(image, image_size) == before);

    printf("mke2fs ext2 image (%u-byte blocks, %u groups): PASS; image unchanged\n",
           fs.block_size, fs.group_count);
    free(image);
    return 0;
}
