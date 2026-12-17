#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DISK_SECTORS = 1024u, PARTITION_START = 16u,
       PARTITION_SECTORS = 512u, FS_BYTES = 256u * 1024u };

static void put16(uint8_t *p, uint16_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8);
    p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void make_ext2(uint8_t *fs) {
    memset(fs,0,FS_BYTES);
    uint8_t *sb=fs+1024u,*gd=fs+2048u;
    put32(sb,16u); put32(sb+4u,256u); put32(sb+12u,248u);
    put32(sb+16u,6u); put32(sb+20u,1u); put32(sb+32u,255u);
    put32(sb+36u,255u); put32(sb+40u,16u);
    put16(sb+56u,DDVM_EXT2_SUPER_MAGIC); put16(sb+58u,1u);
    put16(sb+60u,1u); put32(sb+76u,1u); put32(sb+84u,11u);
    put16(sb+88u,128u); put32(sb+96u,2u);
    put32(gd,3u); put32(gd+4u,4u); put32(gd+8u,5u);
    put16(gd+12u,248u); put16(gd+14u,6u); put16(gd+16u,1u);
    for(uint32_t b=1u;b<=7u;++b) fs[3u*1024u+(b-1u)/8u]|=(uint8_t)(1u<<((b-1u)%8u));
    for(uint32_t b=255u;b<8192u;++b) fs[3u*1024u+b/8u]|=(uint8_t)(1u<<(b%8u));
    for(uint32_t b=0u;b<10u;++b) fs[4u*1024u+b/8u]|=(uint8_t)(1u<<(b%8u));
    for(uint32_t b=16u;b<8192u;++b) fs[4u*1024u+b/8u]|=(uint8_t)(1u<<(b%8u));
    uint8_t *root=fs+5u*1024u+128u;
    put16(root,0x41edu); put32(root+4u,1024u); put16(root+26u,2u);
    put32(root+28u,2u); put32(root+40u,7u);
    uint8_t *dir=fs+7u*1024u;
    put32(dir,2u); put16(dir+4u,12u); dir[6]=1u; dir[7]=2u; dir[8]='.';
    put32(dir+12u,2u); put16(dir+16u,1012u); dir[18]=2u; dir[19]=2u;
    dir[20]='.'; dir[21]='.';
}

typedef struct { char bytes[8192]; size_t length; } guest_output;
static bool capture_output(void *context,uint32_t fd,const uint8_t *data,size_t length) {
    guest_output *out=(guest_output *)context;
    if(!out||fd!=1u||length>sizeof(out->bytes)-out->length)return false;
    memcpy(out->bytes+out->length,data,length);out->length+=length;return true;
}

static uint16_t raw16(const uint8_t *p) {
    return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);
}
static uint32_t raw32(const uint8_t *p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|
           ((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static bool diagnostic_block_allocated(const ddvm_ext2_fs *fs,uint32_t number) {
    ddvm_ext2_group group; uint8_t bitmap[4096];
    if(number<fs->first_data_block||number>=fs->block_count)return false;
    uint32_t group_index=(number-fs->first_data_block)/fs->blocks_per_group;
    if(!ddvm_ext2_read_group(fs,group_index,&group)||
       !ddvm_ext2_read_block(fs,group.block_bitmap,bitmap,sizeof(bitmap)))return false;
    uint32_t bit=number-(fs->first_data_block+group_index*fs->blocks_per_group);
    return (bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u)))!=0u;
}
static void diagnose_inode(const ddvm_ext2_fs *fs,uint32_t number,const char *name) {
    ddvm_ext2_group group; ddvm_ext2_inode inode;
    uint8_t raw[4096],bitmap[4096],indirect[4096];
    bool read_ok=false,bitmap_ok=false,allocated=false;
    uint32_t gi,bit,block,off; uint64_t bo;
    if(!fs||!number||number>fs->inode_count) {
        fprintf(stderr,"inode %s: invalid number %u\n",name,number); return;
    }
    gi=(number-1u)/fs->inodes_per_group; bit=(number-1u)%fs->inodes_per_group;
    if(!ddvm_ext2_read_group(fs,gi,&group)) {
        fprintf(stderr,"inode %s #%u: group read failed\n",name,number); return;
    }
    bo=(uint64_t)bit*fs->inode_size;
    block=group.inode_table+(uint32_t)(bo/fs->block_size); off=(uint32_t)(bo%fs->block_size);
    if(off+fs->inode_size>fs->block_size||
       !ddvm_ext2_read_block(fs,block,raw,sizeof(raw))) {
        fprintf(stderr,"inode %s #%u: raw read failed table=%u block=%u offset=%u\n",
                name,number,group.inode_table,block,off); return;
    }
    bitmap_ok=ddvm_ext2_read_block(fs,group.inode_bitmap,bitmap,sizeof(bitmap));
    if(bitmap_ok)allocated=(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u)))!=0u;
    read_ok=ddvm_ext2_read_inode(fs,number,&inode);
    const uint8_t *p=raw+off;
    uint16_t mode=raw16(p); uint32_t size=raw32(p+4u);
    uint32_t sectors=raw32(p+28u),flags=raw32(p+32u);
    uint32_t pointers[15]; uint64_t file_blocks=((uint64_t)size+fs->block_size-1u)/fs->block_size;
    uint32_t data_count=0u,metadata_count=0u; bool pointer_error=false;
    for(unsigned i=0u;i<15u;i++)pointers[i]=raw32(p+40u+i*4u);
    fprintf(stderr,"inode %s #%u read=%u mode=%06o size=%u links=%u blocks512=%u flags=%08x bitmap=%u bit=%u bitmap_read=%u allocated=%u file_blocks=%llu\n",
            name,number,read_ok?1u:0u,(unsigned)mode,size,
            (unsigned)raw16(p+26u),sectors,flags,group.inode_bitmap,bit,
            bitmap_ok?1u:0u,allocated?1u:0u,(unsigned long long)file_blocks);
    fprintf(stderr,"  raw i_block[0..14]:");
    for(unsigned i=0u;i<15u;i++)fprintf(stderr," %u",pointers[i]);
    fputc('\n',stderr);
    for(unsigned i=0u;i<12u;i++) {
        uint32_t value=pointers[i];
        if(!value)continue;
        ++data_count;
        bool valid=(uint64_t)i<file_blocks&&value<fs->block_count&&
                   diagnostic_block_allocated(fs,value);
        fprintf(stderr,"  direct[%u]=%u valid=%u\n",i,value,valid?1u:0u);
        if(!valid)pointer_error=true;
        for(unsigned j=0u;j<i;j++)if(value==pointers[j]) {
            fprintf(stderr,"  REJECT candidate: direct[%u] duplicates direct[%u]\n",i,j);
            pointer_error=true;
        }
    }
    if(pointers[12]) {
        uint32_t root=pointers[12];
        bool root_valid=12u<file_blocks&&root<fs->block_count&&
                        diagnostic_block_allocated(fs,root);
        fprintf(stderr,"  single_indirect root=%u valid=%u\n",root,root_valid?1u:0u);
        if(!root_valid)pointer_error=true;
        else if(ddvm_ext2_read_block(fs,root,indirect,sizeof(indirect))) {
            ++metadata_count;
            for(uint32_t i=0u;i<fs->block_size/4u;i++) {
                uint32_t value=raw32(indirect+i*4u);
                if(!value)continue;
                ++data_count;
                bool valid=(12u+(uint64_t)i)<file_blocks&&
                           value<fs->block_count&&diagnostic_block_allocated(fs,value);
                fprintf(stderr,"  indirect[%u]=%u logical=%llu valid=%u\n",
                        i,value,(unsigned long long)(12u+i),valid?1u:0u);
                if(!valid)pointer_error=true;
                for(unsigned j=0u;j<12u;j++)if(value==pointers[j]) {
                    fprintf(stderr,"  REJECT candidate: indirect[%u] duplicates direct[%u]\n",i,j);
                    pointer_error=true;
                }
                for(uint32_t j=0u;j<i;j++)if(raw32(indirect+j*4u)==value) {
                    fprintf(stderr,"  REJECT candidate: indirect[%u] duplicates indirect[%u]\n",i,j);
                    pointer_error=true;
                }
            }
        } else {
            fprintf(stderr,"  REJECT candidate: indirect block read failed\n");
            pointer_error=true;
        }
    }
    for(unsigned i=13u;i<15u;i++)if(pointers[i])
        fprintf(stderr,"  REJECT candidate: unsupported fixture double/triple indirect pointer[%u]=%u\n",i,pointers[i]);
    uint64_t expected_sectors=(uint64_t)(data_count+metadata_count)*(fs->block_size/512u);
    fprintf(stderr,"  validation summary: data_blocks=%u indirect_metadata=%u expected_sectors=%llu actual_sectors=%u sectors_aligned=%u pointer_error=%u acl_block=%u\n",
            data_count,metadata_count,(unsigned long long)expected_sectors,sectors,
            (sectors%(fs->block_size/512u))==0u?1u:0u,pointer_error?1u:0u,raw32(p+104u));
    if(expected_sectors>sectors)
        fprintf(stderr,"  REJECT candidate: allocated block sectors exceed i_blocks (%llu > %u)\n",
                (unsigned long long)expected_sectors,sectors);
    if((sectors%(fs->block_size/512u))!=0u)
        fprintf(stderr,"  REJECT candidate: i_blocks is not block-size aligned\n");
}
static uint8_t *read_file(const char *path,size_t *length) {
    FILE *f=fopen(path,"rb"); if(!f)return NULL;
    if(fseek(f,0,SEEK_END)!=0){fclose(f);return NULL;}
    long n=ftell(f); if(n<52||fseek(f,0,SEEK_SET)!=0){fclose(f);return NULL;}
    uint8_t *data=(uint8_t *)malloc((size_t)n);
    if(!data||fread(data,1u,(size_t)n,f)!=(size_t)n){free(data);fclose(f);return NULL;}
    fclose(f);*length=(size_t)n;return data;
}

int main(int argc,char **argv) {
    assert(argc==2);
    size_t kernel_size=0u;
    uint8_t *kernel=read_file(argv[1],&kernel_size);
    assert(kernel!=NULL);

    uint8_t *disk=(uint8_t *)calloc(DISK_SECTORS,512u);
    uint8_t *ram=(uint8_t *)calloc(1u,DDVM_MACHINE_VB1_RAM_SIZE);
    uint8_t *exec_ram=(uint8_t *)calloc(1u,DDVM_MACHINE_EXEC_RAM_SIZE);
    uint8_t fs[FS_BYTES];
    static const uint8_t bin[]={0x42u,0x40u,0xa0u,0xe3u,0x0cu,0x00u,0x00u,0xefu,
                                0x55u,0x50u,0xa0u,0xe3u};
    assert(disk&&ram&&exec_ram);
    make_ext2(fs);
    ddvm_block_device device;
    assert(ddvm_block_device_init(&device,fs,sizeof(fs)));
    ddvm_ext2_fs ext2;
    assert(ddvm_ext2_mount(&ext2,&device));
    assert(ddvm_ext2_create_file(&ext2,"/","DroidDiag.bin",0755u,bin,sizeof(bin),NULL));
    assert(ddvm_ext2_create_file(&ext2,"/","kernel.elf",0644u,kernel,kernel_size,NULL));
    {
        uint32_t source_bin_inode=0u,source_kernel_inode=0u,root_inode=0u;
        bool bin_found=ddvm_ext2_lookup(&ext2,"/DroidDiag.bin",&source_bin_inode);
        bool kernel_found=ddvm_ext2_lookup(&ext2,"/kernel.elf",&source_kernel_inode);
        if(!bin_found || !kernel_found) {
            diagnose_inode(&ext2,11u,"DroidDiag.bin");
            diagnose_inode(&ext2,12u,"kernel.elf");
            ddvm_ext2_inode root_info;
            uint8_t directory[4096];
            if(ddvm_ext2_lookup(&ext2,"/",&root_inode) &&
               ddvm_ext2_read_inode(&ext2,root_inode,&root_info) &&
               ddvm_ext2_read_block(&ext2,root_info.block[0],directory,sizeof(directory))) {
                fprintf(stderr,"Firmware fixture root: inode=%u size=%u links=%u block0=%u block1=%u\\n",
                        root_inode,root_info.size,root_info.links_count,
                        root_info.block[0],root_info.block[1]);
                for(uint32_t pos=0u;pos<ext2.block_size;) {
                    uint32_t child=(uint32_t)directory[pos]|
                        ((uint32_t)directory[pos+1u]<<8)|
                        ((uint32_t)directory[pos+2u]<<16)|
                        ((uint32_t)directory[pos+3u]<<24);
                    uint16_t rec=(uint16_t)directory[pos+4u]|
                        (uint16_t)((uint16_t)directory[pos+5u]<<8);
                    uint8_t nl=directory[pos+6u];
                    fprintf(stderr,"  dirent pos=%u inode=%u rec=%u name_len=%u name=%.*s\\n",
                            pos,child,rec,nl,(int)nl,(const char *)&directory[pos+8u]);
                    if(rec<8u || (rec&3u) || rec>ext2.block_size-pos) break;
                    pos+=rec;
                }
            }
            fprintf(stderr,"Firmware fixture lookup failure: BIN=%u inode=%u kernel=%u inode=%u\\n",
                    bin_found?1u:0u,source_bin_inode,kernel_found?1u:0u,source_kernel_inode);
            return 2;
        }
        fprintf(stderr,"Firmware test fixture: source lookup BIN inode=%u kernel inode=%u\\n",
                source_bin_inode,source_kernel_inode);
    }
    memcpy(disk+(size_t)PARTITION_START*512u,fs,sizeof(fs));
    if(memcmp(disk+(size_t)PARTITION_START*512u,fs,sizeof(fs))!=0) {
        fputs("Firmware test fixture: partition copy mismatch\\n",stderr);
        return 2;
    }
    disk[510]=0x55u;disk[511]=0xaau;disk[450]=0x83u;
    put32(disk+454u,PARTITION_START);put32(disk+458u,PARTITION_SECTORS);

    /* Validate the exact on-disk boot path before involving the machine. */
    ddvm_block_device disk_device;
    uint32_t detected_start=0u,detected_sectors=0u;
    assert(ddvm_block_device_init(&disk_device,disk,
                                  (size_t)DISK_SECTORS*512u));
    if(!ddvm_mbr_find_linux_partition_index(&disk_device,0u,
                                             &detected_start,&detected_sectors)) {
        fprintf(stderr,"Firmware test preflight: MBR Linux partition detection failed "
                       "(signature=%02x%02x type=%02x start=%u sectors=%u)\\n",
                disk[510],disk[511],disk[450],
                (unsigned)(disk[454]|((uint32_t)disk[455]<<8)|
                           ((uint32_t)disk[456]<<16)|((uint32_t)disk[457]<<24)),
                (unsigned)(disk[458]|((uint32_t)disk[459]<<8)|
                           ((uint32_t)disk[460]<<16)|((uint32_t)disk[461]<<24)));
        return 2;
    }
    if(detected_start!=PARTITION_START || detected_sectors!=PARTITION_SECTORS) {
        fprintf(stderr,"Firmware test preflight: unexpected partition bounds "
                       "(start=%u sectors=%u)\\n",
                detected_start,detected_sectors);
        return 2;
    }
    ddvm_block_device boot_partition;
    ddvm_ext2_fs boot_fs;
    uint32_t bin_inode=0u,kernel_inode=0u;
    ddvm_ext2_inode bin_info,kernel_info;
    if(!ddvm_block_device_init_view(&boot_partition,&disk_device,
                                     detected_start,detected_sectors)) {
        fputs("Firmware test preflight: partition view initialization failed\\n",stderr);
        return 2;
    }
    if(!ddvm_ext2_mount(&boot_fs,&boot_partition)) {
        fputs("Firmware test preflight: ext2 mount failed\\n",stderr);
        return 2;
    }
    if(!ddvm_ext2_lookup(&boot_fs,"/DroidDiag.bin",&bin_inode) ||
       !ddvm_ext2_read_inode(&boot_fs,bin_inode,&bin_info) ||
       (bin_info.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_REG ||
       bin_info.size!=sizeof(bin)) {
        fprintf(stderr,"Firmware test preflight: /DroidDiag.bin invalid "
                       "(inode=%u mode=%06o size=%u expected=%zu)\\n",
                bin_inode,(unsigned)bin_info.mode,bin_info.size,sizeof(bin));
        return 2;
    }
    if(!ddvm_ext2_lookup(&boot_fs,"/kernel.elf",&kernel_inode) ||
       !ddvm_ext2_read_inode(&boot_fs,kernel_inode,&kernel_info) ||
       (kernel_info.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_REG ||
       kernel_info.size!=kernel_size) {
        fprintf(stderr,"Firmware test preflight: /kernel.elf invalid "
                       "(inode=%u mode=%06o size=%u expected=%zu)\\n",
                kernel_inode,(unsigned)kernel_info.mode,kernel_info.size,kernel_size);
        return 2;
    }
    fprintf(stderr,"Firmware test preflight: MBR/ext2 valid; "
                   "partition=%u+%u sectors BIN=%u bytes kernel=%u bytes\\n",
            detected_start,detected_sectors,bin_info.size,kernel_info.size);

    guest_output captured={{0},0u};
    ddvm_machine_config config;
    assert(ddvm_machine_config_init_vb1(&config,ram,DDVM_MACHINE_VB1_RAM_SIZE));
    config.block_storage=disk;config.block_storage_size=DISK_SECTORS*512u;
    config.exec_ram=exec_ram;config.exec_ram_size=DDVM_MACHINE_EXEC_RAM_SIZE;
    config.exec_ram_base=DDVM_MACHINE_EXEC_RAM_BASE;
    config.guest_io_context=&captured;config.guest_write=capture_output;
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine,&config,DDVM_MACHINE_VB1_RESET_ENTRY));
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(machine.firmware.status==DDVM_FIRMWARE_HANDED_OFF);
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    if(!machine.exec_program_active) {
        fprintf(stderr,
                "Firmware kernel launch diagnostic: pc=0x%08x r0=0x%08x "
                "cpsr=0x%08x running=%u stop=%u firmware=%u "
                "boot_loaded=%u device_status=%u target=%u "
                "partition_sectors=%u exec_entry=0x%08x "
                "caller_depth=%u exception=%u exception_pc=0x%08x\\n",
                machine.cpu.r[15],machine.cpu.r[0],machine.cpu.cpsr,
                machine.running?1u:0u,(unsigned)machine.stop_reason,
                (unsigned)machine.firmware.status,
                machine.firmware.boot_image_loaded?1u:0u,
                (unsigned)machine.firmware.boot_device_status,
                (unsigned)machine.firmware.boot_target,
                machine.firmware.boot_partition_sector_count,
                machine.exec_entry,machine.caller_context_depth,
                (unsigned)machine.last_exception,
                machine.last_exception_address);
    }
    assert(machine.exec_program_active);
    assert(machine.cpu.r[15]==DDVM_MACHINE_EXEC_RAM_BASE);
    assert(machine.cpu.r[13]>=DDVM_MACHINE_EXEC_RAM_BASE);
    assert(machine.cpu.r[13]<(uint64_t)DDVM_MACHINE_EXEC_RAM_BASE+DDVM_MACHINE_EXEC_RAM_SIZE);

    static const char input[]="version\nreturn\n";
    size_t sent=0u;
    for(uint64_t steps=0u;steps<3000000u && machine.exec_program_active;++steps) {
        if(!machine.uart.rx_ready && sent<sizeof(input)-1u) {
            assert(ddvm_machine_uart_receive(&machine,(uint8_t)input[sent++]));
        }
        assert(ddvm_machine_step(&machine));
    }
    assert(sent==sizeof(input)-1u);
    assert(!machine.exec_program_active);
    assert(machine.caller_context_depth==0u);
    assert(machine.cpu.r[15]==DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS+8u);
    captured.bytes[captured.length]='\0';
    assert(strstr(captured.bytes,"DroidDiag DDVM console")!=NULL);
    assert(strstr(captured.bytes,"DroidDiag guest 0.1 (ARM32)")!=NULL);
    assert(machine.cpu.r[4]==0x42u);
    assert(ddvm_machine_step(&machine));
    assert(machine.cpu.r[5]==0x55u);
    puts("DDVM firmware boot with real guest kernel ELF and return: PASS");
    free(kernel);free(exec_ram);free(ram);free(disk);
    return 0;
}
