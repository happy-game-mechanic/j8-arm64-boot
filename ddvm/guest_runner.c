#include "machine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { char bytes[8192]; size_t length; uint32_t fd; } guest_capture;
static bool capture_guest_output(void *context,uint32_t fd,const uint8_t *data,size_t length) {
 guest_capture *c=(guest_capture *)context;
 if(!c||length>sizeof(c->bytes)-c->length)return false;
 memcpy(c->bytes+c->length,data,length);c->length+=length;c->fd=fd;return true;
}
static uint8_t *read_file(const char *path,size_t *size) {
 FILE *f=fopen(path,"rb");if(!f)return NULL;
 if(fseek(f,0,SEEK_END)!=0){fclose(f);return NULL;}long n=ftell(f);
 if(n<0||fseek(f,0,SEEK_SET)!=0){fclose(f);return NULL;}
 uint8_t *b=malloc((size_t)n);if(!b){fclose(f);return NULL;}
 if(fread(b,1u,(size_t)n,f)!=(size_t)n){free(b);fclose(f);return NULL;}
 fclose(f);*size=(size_t)n;return b;
}
static size_t run_guest_commands(ddvm_machine *m,const char *input,uint64_t limit) {
 size_t off=0u;uint64_t steps=0u;size_t len=strlen(input);
 while(m->running&&steps<limit) {
  if(!m->uart.rx_ready&&off<len){assert(ddvm_machine_uart_receive(m,(uint8_t)input[off]));++off;}
  if(!ddvm_machine_step(m)){
   fprintf(stderr,"DDVM guest step failed: pc=%08x cpsr=%08x stop=%u exception=%u exception_pc=%08x\n",
    m->cpu.r[15],m->cpu.cpsr,(unsigned)m->stop_reason,(unsigned)m->last_exception,m->last_exception_address);
   return off;
  } ++steps;
 }
 if(m->running||m->stop_reason!=DDVM_STOP_GUEST_EXIT){fprintf(stderr,"DDVM guest did not exit: input=%zu/%zu pc=%08x cpsr=%08x stop=%u exception=%u fault_addr=%08x abort_lr=%08x fault_pc=%08x dfsr=%08x bus_fault=%u bus_access=%u bus_addr=%08x bus_width=%zu rx_ready=%u steps=%llu\\n",off,len,m->cpu.r[15],m->cpu.cpsr,(unsigned)m->stop_reason,(unsigned)m->last_exception,m->last_exception_address,m->cpu.r[14],m->cpu.r[14]-8u,m->cpu.mmu_dfsr,(unsigned)m->cpu.bus.fault.kind,(unsigned)m->cpu.bus.fault.access,m->cpu.bus.fault.address,m->cpu.bus.fault.size,(unsigned)m->uart.rx_ready,(unsigned long long)steps);guest_capture*c=(guest_capture*)m->guest_io_context;if(c&&c->length){fprintf(stderr,"Captured guest output (%zu bytes):\\n%.*s\\n",c->length,(int)c->length,c->bytes);}return off;}return off;
}
static void put16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t*p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static void inode_set(uint8_t*d,uint32_t n,uint16_t mode,uint32_t size,uint32_t block,uint32_t bs){
 uint8_t*p=d+5u*bs+(size_t)(n-1u)*128u;put16(p,mode);put32(p+4u,size);put16(p+26u,(mode&0xf000u)==0x4000u?2u:1u);
 put32(p+28u,bs/512u);put32(p+40u,block);
}
static void dir_entry(uint8_t*p,uint32_t ino,uint16_t rec,uint8_t nl,uint8_t type,const char*name){
 put32(p,ino);put16(p+4u,rec);p[6]=nl;p[7]=type;memcpy(p+8u,name,nl);
}
static void make_ext2_fixture(uint8_t*d){
 const uint32_t bs=1024u;uint8_t*s=d+1024u,*g=d+2048u;
 const char file[]="DDVM ext2 file read: PASS\n";
 const char script[]="# diagnostic script\nGREETING=Hello\nNAME=World\necho \"$GREETING $NAME\"\necho 'literal $NAME'\npwd\nreturn\necho after-return\n";
 const char natural[]="echo natural-complete\n";memset(d,0,64u*512u);
 put32(s,16u);put32(s+4u,32u);put32(s+12u,20u);put32(s+16u,6u);put32(s+20u,1u);
 put32(s+24u,0u);put32(s+28u,0u);put32(s+32u,31u);put32(s+36u,31u);put32(s+40u,16u);put16(s+56u,0xef53u);put16(s+58u,1u);put16(s+60u,1u);
 put32(s+76u,1u);put32(s+84u,11u);put16(s+88u,128u);put32(s+96u,2u);
 put32(g,3u);put32(g+4u,4u);put32(g+8u,5u);put16(g+12u,20u);put16(g+14u,6u);put16(g+16u,3u);
 for(uint32_t block=3u;block<=11u;block++){uint32_t bit=block-1u;d[3u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));}
 for(uint32_t block=1u;block<=2u;block++){uint32_t bit=block-1u;d[3u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));}
 for(uint32_t ino=1u;ino<=10u;ino++){uint32_t bit=ino-1u;d[4u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));}
 for(uint32_t bit=31u;bit<bs*8u;bit++)d[3u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 for(uint32_t bit=16u;bit<bs*8u;bit++)d[4u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 inode_set(d,2u,0040755u,bs,6u,bs);inode_set(d,3u,0040755u,bs,7u,bs);
 put16(d+5u*bs+128u+26u,4u);
 inode_set(d,4u,0100644u,(uint32_t)(sizeof(file)-1u),8u,bs);
 dir_entry(d+6u*bs,2u,12u,1u,2u,".");dir_entry(d+6u*bs+12u,2u,12u,2u,2u,"..");
 dir_entry(d+6u*bs+24u,3u,12u,4u,2u,"docs");
 dir_entry(d+6u*bs+36u,5u,(uint16_t)(bs-36u),6u,2u,"script");
 dir_entry(d+7u*bs,3u,12u,1u,2u,".");dir_entry(d+7u*bs+12u,2u,12u,2u,2u,"..");
 dir_entry(d+7u*bs+24u,4u,(uint16_t)(bs-24u),9u,1u,"hello.txt");
 inode_set(d,5u,0040755u,bs,9u,bs);
 inode_set(d,6u,0100755u,(uint32_t)(sizeof(script)-1u),10u,bs);
 dir_entry(d+9u*bs,5u,12u,1u,2u,".");
 dir_entry(d+9u*bs+12u,2u,12u,2u,2u,"..");
 dir_entry(d+9u*bs+24u,6u,24u,13u,1u,"diagnostic.sh");
 dir_entry(d+9u*bs+48u,7u,(uint16_t)(bs-48u),10u,1u,"natural.sh");
 inode_set(d,7u,0100755u,(uint32_t)(sizeof(natural)-1u),11u,bs);
 memcpy(d+8u*bs,file,sizeof(file)-1u);
 memcpy(d+10u*bs,script,sizeof(script)-1u);
 memcpy(d+11u*bs,natural,sizeof(natural)-1u);
}
int main(int argc,char**argv){
 assert(argc==2);size_t elf_size=0u;uint8_t*elf=read_file(argv[1],&elf_size);assert(elf);
 uint8_t*ram=calloc(1u,64u*1024u);uint8_t*disk=calloc(64u,DDVM_BLOCK_SECTOR_SIZE);assert(ram&&disk);
 make_ext2_fixture(disk);guest_capture output={{0},0u,0u};
 const ddvm_machine_config cfg={.ram=ram,.ram_size=64u*1024u,.block_storage=disk,
  .block_storage_size=64u*DDVM_BLOCK_SECTOR_SIZE,.ram_base=0x1000u,.timer_base=0x20000u,
  .irqc_base=0x20100u,.uart_base=0x20200u,.timer_irq=4u,.uart_irq=5u,
  .guest_io_context=&output,.guest_write=capture_guest_output};
 ddvm_machine m;assert(ddvm_machine_init(&m,&cfg,0x1000u));ddvm_machine_stop(&m);
 assert(ddvm_machine_load_elf32(&m,elf,elf_size));
 assert(m.reset_entry==((uint32_t)elf[24]|((uint32_t)elf[25]<<8)|
                         ((uint32_t)elf[26]<<16)|((uint32_t)elf[27]<<24)));
 assert(ddvm_machine_start(&m)&&m.cpu.r[13]==0x11000u);
 const char first[]="help\nversion\nbash diagnostic\npwd\nbash ../bad\nbash missing\nbash natural\nexec\nexec ../docs/hello\nexec bad.name\nexec missing extra\nexec missing\npwd\nls /\ncd docs\npwd\nls\nstat hello.txt\nfile hello.txt\ncat hello.txt\ncat /docs/hello.txt\ncat .\ncd ..\npwd\ncd /tmp\npwd\nmkdir /tmp/logs\nfile /tmp/logs\nls /tmp\ncd /\nmkdir /docs/newdir\nfile /docs/newdir\nls /docs\ncd /missing\npwd\ncat /missing\nls /docs\nls /docs/hello.txt\nstat /docs\nstat /missing\nexit\n";
 size_t first_count=run_guest_commands(&m,first,700000u);assert(first_count==sizeof(first)-1u);
 assert(ddvm_machine_start(&m));const char second[]="touch /tmp/v4.tmp\nwrite /tmp/v4.tmp 0 V4\ncat /tmp/v4.tmp\nmv /tmp/v4.tmp /tmp/v4-renamed.tmp\nstat /tmp/v4-renamed.tmp\nrm /tmp/v4-renamed.tmp\ntouch /docs/v4.tmp\nwrite /docs/hello.txt 0 PERS\nrm /docs/hello.txt\nmkdir /docs/newdir\nexit\n";
 size_t second_count=run_guest_commands(&m,second,200000u);assert(second_count==sizeof(second)-1u);
 assert(output.fd==1u&&output.length<sizeof(output.bytes));output.bytes[output.length]='\0';
 assert(strstr(output.bytes,"DroidDiag DDVM console\n"));
 assert(strstr(output.bytes,"Commands: help, version, clock, pwd, cd <path>, ls [path], stat [path], file <path>, cat <path>, exec program, bash script, mkdir <path>, touch <path>, write <path> <offset> <text>, mv <source> <dest>, rm <path>, return, exit\n"));
 assert(!strstr(output.bytes,"disk,")&&!strstr(output.bytes,"mutate")&&!strstr(output.bytes,"verify"));
 if(!strstr(output.bytes,"dd> cd docs\nDirectory changed.\ndd> pwd\n/docs\n")){fprintf(stderr,"guest output (%zu bytes):\n%.*s\n",output.length,(int)output.length,output.bytes);abort();}
 assert(strstr(output.bytes,"hello.txt\n"));
 assert(strstr(output.bytes,"Directory change: FAIL\n"));
 assert(strstr(output.bytes,"Directory list: FAIL\n"));
 assert(strstr(output.bytes,"File metadata: PASS\n"));
 assert(strstr(output.bytes,"File metadata: FAIL\n"));
 assert(strstr(output.bytes,"DroidDiag guest 0.1 (ARM32)\n"));
 assert(strstr(output.bytes,"Script started.\n"));
 assert(strstr(output.bytes,"Script returned.\n"));
 assert(strstr(output.bytes,"Hello World\n"));
 assert(strstr(output.bytes,"literal $NAME\n"));
 assert(strstr(output.bytes,"natural-complete\n"));
 assert(!strstr(output.bytes,"after-return"));
 assert(strstr(output.bytes,"Script load failed: use /script/name.sh (maximum 4096 bytes).\n"));
 assert(strstr(output.bytes,"Usage: exec program\n"));
 assert(strstr(output.bytes,"Invalid program name. Use: exec program\n"));
 assert(strstr(output.bytes,"Execution failed: program not found or invalid.\n"));
  assert(strstr(output.bytes,"Type: regular file\n"));
 assert(strstr(output.bytes,"Type: directory\n"));
 assert(strstr(output.bytes,"Allocated blocks: "));
 assert(strstr(output.bytes,"Directory created.\n"));
 assert(strstr(output.bytes,"logs\n"));
 assert(strstr(output.bytes,"Created.\n"));
 assert(strstr(output.bytes,"Create failed.\n"));
 assert(strstr(output.bytes,"Written.\n"));
 assert(strstr(output.bytes,"V4"));
 assert(strstr(output.bytes,"DDVM ext2 file read: PASS\n"));
 assert(strstr(output.bytes,"Write failed.\n"));
 assert(strstr(output.bytes,"Moved.\n"));
 assert(strstr(output.bytes,"Removed.\n"));
 assert(!strstr(output.bytes,"Guest filesystem syscalls: FAIL\n"));
 assert(strstr(output.bytes,"Directory creation: FAIL\n"));
 printf("DDVM ARM32 guest navigation, volatile /tmp and persistent USB read-only behavior: PASS (%zu + %zu input bytes)\n",first_count,second_count);
 output.length=0u;output.fd=0u;memset(output.bytes,0,sizeof(output.bytes));
 ddvm_machine rebooted;assert(ddvm_machine_init(&rebooted,&cfg,0x1000u));
 assert(rebooted.filesystem_mounted);ddvm_machine_stop(&rebooted);
 assert(ddvm_machine_load_elf32(&rebooted,elf,elf_size));
 assert(ddvm_machine_start(&rebooted));
 const char reboot_input[]="cat /docs/hello.txt\nexit\n";
 size_t reboot_count=run_guest_commands(&rebooted,reboot_input,100000u);
 assert(reboot_count==sizeof(reboot_input)-1u);
 assert(output.fd==1u&&output.length<sizeof(output.bytes));
 output.bytes[output.length]='\0';
 assert(strstr(output.bytes,"DroidDiag DDVM console\n"));
 assert(strstr(output.bytes,"DDVM ext2 file read: PASS\n"));
 assert(!strstr(output.bytes,"File display: FAIL\n"));
 printf("DDVM guest filesystem survives complete machine reinitialization: PASS (%zu input bytes)\n",reboot_count);
 printf("DDVM ARM32 guest end-to-end shell and filesystem tests: PASS (%zu + %zu input bytes)\n",first_count,second_count);
 free(disk);free(ram);free(elf);return 0;
}
