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
    assert(argc == 3 || argc == 4);
    const int create_mode = argc == 4 && strcmp(argv[3], "--create") == 0;
    const int grow_mode = argc == 4 && strcmp(argv[3], "--grow") == 0;
    const int multi_create_mode = argc == 4 && strcmp(argv[3], "--multi-create") == 0;
    const int multi_grow_mode = argc == 4 && strcmp(argv[3], "--multi-grow") == 0;
    const int rename_mode = argc == 4 && strcmp(argv[3], "--rename") == 0;
    const int delete_mode = argc == 4 && strcmp(argv[3], "--delete") == 0;
    assert(argc == 3 || create_mode || grow_mode || multi_create_mode || multi_grow_mode || rename_mode || delete_mode);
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
    if (create_mode || grow_mode) assert(fs.group_count == 1u);
    else if (multi_create_mode || multi_grow_mode) assert(fs.group_count >= 2u);
    else if (block_size < 4096u) assert(fs.group_count >= 2u);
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
    if (rename_mode) {
        uint32_t file_inode = 0u, moved_inode = 0u, docs = 0u, root = DDVM_EXT2_ROOT_INODE;
        ddvm_ext2_inode before_file, after_file, docs_before, docs_after, root_before, root_after;
        uint8_t verify[64];
        assert(ddvm_ext2_lookup(&fs, "/docs/nested/hello.txt", &file_inode));
        assert(ddvm_ext2_read_inode(&fs, file_inode, &before_file));
        assert(!ddvm_ext2_delete(&fs, "/docs/nested/hello.txt"));
        assert(!ddvm_ext2_delete(&fs, "/docs/nested"));
        assert(ddvm_ext2_lookup(&fs, "/docs", &docs));
        assert(ddvm_ext2_read_inode(&fs, docs, &docs_before));
        assert(ddvm_ext2_read_inode(&fs, root, &root_before));
        assert(ddvm_ext2_rename(&fs, "/docs/nested/hello.txt", "/docs/nested/renamed.txt"));
        assert(!ddvm_ext2_lookup(&fs, "/docs/nested/hello.txt", &moved_inode));
        assert(ddvm_ext2_lookup(&fs, "/docs/nested/renamed.txt", &moved_inode) && moved_inode == file_inode);
        assert(ddvm_ext2_rename(&fs, "/docs/nested/renamed.txt", "/docs/moved.txt"));
        assert(ddvm_ext2_lookup(&fs, "/docs/moved.txt", &moved_inode) && moved_inode == file_inode);
        assert(ddvm_ext2_read_inode(&fs, moved_inode, &after_file));
        assert(after_file.size == before_file.size && after_file.blocks_512 == before_file.blocks_512);
        assert(ddvm_ext2_read_path(&fs, "/docs/moved.txt", 0u, verify, sizeof(verify), &count));
        assert(count == sizeof(verify));
        for (size_t i = 0u; i < count; ++i) assert(verify[i] == (uint8_t)"A"[0]);
        assert(!ddvm_ext2_rename(&fs, "/docs/moved.txt", "/docs"));
        assert(ddvm_ext2_rename(&fs, "/docs/nested", "/moved-dir"));
        assert(ddvm_ext2_lookup(&fs, "/moved-dir/..", &moved_inode) && moved_inode == root);
        assert(!ddvm_ext2_rename(&fs, "/moved-dir", "/moved-dir/child"));
        assert(!ddvm_ext2_rename(&fs, "/docs/moved.txt", "/moved-dir"));
        assert(ddvm_ext2_read_inode(&fs, docs, &docs_after));
        assert(ddvm_ext2_read_inode(&fs, root, &root_after));
        assert(docs_after.links_count + 1u == docs_before.links_count);
        assert(root_after.links_count == root_before.links_count + 1u);
        FILE *output = fopen(argv[1], "wb");
        assert(output != NULL && fwrite(image, 1u, image_size, output) == image_size);
        assert(fclose(output) == 0);
        printf("mke2fs ext2 rename/move (%u-byte blocks): PASS; image updated in test workspace\n", fs.block_size);
    } else if (delete_mode) {
        static const char disposable[] = "W6 deletion acceptance";
        uint32_t docs = 0u, disposable_inode = 0u, empty_dir = 0u;
        uint32_t free_inodes = fs.free_inodes_count, free_blocks = fs.free_blocks_count;
        ddvm_ext2_inode docs_before, docs_after;
        assert(ddvm_ext2_lookup(&fs, "/docs", &docs));
        assert(ddvm_ext2_read_inode(&fs, docs, &docs_before));
        assert(ddvm_ext2_create_file(&fs, "/docs", "delete-me", 0600u,
                                     disposable, sizeof(disposable)-1u, &disposable_inode));
        assert(ddvm_ext2_lookup(&fs, "/docs/delete-me", &inode) && inode == disposable_inode);
        assert(ddvm_ext2_delete(&fs, "/docs/delete-me"));
        assert(!ddvm_ext2_lookup(&fs, "/docs/delete-me", &inode));
        assert(fs.free_inodes_count == free_inodes);
        assert(fs.free_blocks_count == free_blocks);
        assert(ddvm_ext2_lookup(&fs, "/docs/empty", &empty_dir));
        assert(ddvm_ext2_delete(&fs, "/docs/empty"));
        assert(!ddvm_ext2_lookup(&fs, "/docs/empty", &inode));
        assert(ddvm_ext2_read_inode(&fs, docs, &docs_after));
        assert(docs_after.links_count + 1u == docs_before.links_count);
        assert(fs.free_inodes_count == free_inodes + 1u);
        assert(fs.free_blocks_count == free_blocks + 1u);
        FILE *output = fopen(argv[1], "wb");
        assert(output != NULL && fwrite(image, 1u, image_size, output) == image_size);
        assert(fclose(output) == 0);
        printf("mke2fs ext2 file and empty-directory deletion (%u-byte blocks): PASS; image updated in test workspace\n", fs.block_size);
    } else if (create_mode || grow_mode || multi_create_mode || multi_grow_mode) {
        if (create_mode || multi_create_mode) {
            static const char created[] = "DDVM ext2 create acceptance";
            uint32_t created_inode = 0u;
            assert(ddvm_ext2_create_file(&fs, "/docs/nested", "ddvm-created.bin",
                                         0640u, created, sizeof(created) - 1u,
                                         &created_inode));
            uint8_t verify[sizeof(created)];
            assert(ddvm_ext2_read_path(&fs, "/docs/nested/ddvm-created.bin", 0u,
                                       verify, sizeof(verify), &count));
            assert(count == sizeof(created) - 1u);
            assert(memcmp(verify, created, count) == 0);
            if (multi_create_mode) {
                ddvm_ext2_inode created_record;
                assert((created_inode - 1u) / fs.inodes_per_group > 0u);
                assert(ddvm_ext2_read_inode(&fs, created_inode, &created_record));
                assert(created_record.block[0] != 0u);
                assert((created_record.block[0] - fs.first_data_block) /
                       fs.blocks_per_group > 0u);
            }
        } else {
            uint32_t parent_number = 0u, created_inode = 0u;
            ddvm_ext2_inode parent_inode;
            char filename[241], path[280];
            assert(ddvm_ext2_lookup(&fs, "/docs/nested", &parent_number));
            for (unsigned attempt = 0u; attempt < 40u; ++attempt) {
                int prefix = snprintf(filename, sizeof(filename), "fill-%03u-", attempt);
                assert(prefix > 0 && (size_t)prefix < sizeof(filename));
                memset(filename + prefix, 'x', 220u - (size_t)prefix);
                filename[220] = '\0';
                assert(ddvm_ext2_create_file(&fs, "/docs/nested", filename,
                                             0600u, NULL, 0u, &created_inode));
                assert(ddvm_ext2_read_inode(&fs, parent_number, &parent_inode));
                if (parent_inode.size == 2u * block_size) break;
                assert(parent_inode.size == block_size);
            }
            assert(parent_inode.size == 2u * block_size);
            assert(snprintf(path, sizeof(path), "/docs/nested/%s", filename) > 0);
            assert(ddvm_ext2_lookup(&fs, path, &inode));
            assert(inode == created_inode);
            assert(ddvm_ext2_read_inode(&fs, parent_number, &parent_inode));
            assert(parent_inode.blocks_512 == 2u * (block_size / 512u));
            if (multi_grow_mode) {
                assert((created_inode - 1u) / fs.inodes_per_group > 0u);
                assert(parent_inode.block[1] != 0u);
                assert((parent_inode.block[1] - fs.first_data_block) /
                       fs.blocks_per_group > 0u);
            }
        }
        FILE *output = fopen(argv[1], "wb");
        assert(output != NULL);
        assert(fwrite(image, 1u, image_size, output) == image_size);
        assert(fclose(output) == 0);
        printf("mke2fs ext2 %s (%u-byte blocks, %u groups): PASS; image updated in test workspace\n",
               (grow_mode || multi_grow_mode) ? "directory growth" : "create", fs.block_size, fs.group_count);
    } else {
        assert(checksum(image, image_size) == before);
        printf("mke2fs ext2 image (%u-byte blocks, %u groups): PASS; image unchanged\n",
               fs.block_size, fs.group_count);
    }
    free(image);
    return 0;
}
