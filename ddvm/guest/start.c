#include "runtime.h"
#include <stddef.h>

static const char banner[] = "DroidDiag DDVM console\n";
static const char prompt[] = "dd> ";
static const char help[] = "Commands: help, version, pwd, cd <path>, ls [path], stat [path], cat <path>, touch <path>, write <path> <offset> <text>, mv <source> <dest>, rm <path>, disk, file, mutate, verify, return, exit\n";
static const char version[] = "DroidDiag guest 0.1 (ARM32)\n";
static const char unknown[] = "Unknown command. Type help.\n";
static const char disk_pass[] = "Disk read/write: PASS\n";
static const char disk_fail[] = "Disk read/write: FAIL\n";
static const char verify_pass[] = "Disk persistence: PASS\n";
static const char verify_fail[] = "Disk persistence: FAIL\n";
static const char file_fail[] = "Filesystem read: FAIL\n";
static const char cat_fail[] = "File display: FAIL\n";
static const char list_fail[] = "Directory list: FAIL\n";
static const char stat_pass[] = "File metadata: PASS\n";
static const char stat_fail[] = "File metadata: FAIL\n";
static const char cd_pass[] = "Directory changed.\n";
static const char cd_fail[] = "Directory change: FAIL\n";

static const char mutate_pass[] = "Guest filesystem syscalls: PASS\n";
static const char mutate_fail[] = "Guest filesystem syscalls: FAIL\n";

static int equal(const char *left, const char *right) {
    while (*left && *right) {
        if (*left != *right) return 0;
        ++left; ++right;
    }
    return *left == *right;
}
static uint32_t length_of(const char *s) {
    uint32_t n=0u; while(s[n]) ++n; return n;
}
static int copy_text(char *dst, const char *src, uint32_t cap) {
    uint32_t n=length_of(src); if(n>=cap) return 0;
    for(uint32_t i=0u;i<=n;++i) dst[i]=src[i];
    return 1;
}
static int resolve_path(const char *cwd, const char *path, char *out, uint32_t cap) {
    char joined[512]; uint32_t n=0u;
    if(path[0]=='/') {
        if(!copy_text(joined,path,sizeof(joined))) return 0;
    } else {
        uint32_t c=length_of(cwd), p=length_of(path);
        if(c+p+2u>sizeof(joined)) return 0;
        for(uint32_t i=0u;i<c;++i) joined[n++]=cwd[i];
        if(n>1u) joined[n++]='/';
        else if(n==0u) joined[n++]='/';
        for(uint32_t i=0u;i<p;++i) joined[n++]=path[i];
        joined[n]='\0';
    }
    char normalized[256]; uint32_t used=1u;
    normalized[0]='/'; normalized[1]='\0';
    const char *p=joined;
    while(*p) {
        while(*p=='/') ++p;
        if(!*p) break;
        const char *segment=p; uint32_t len=0u;
        while(*p && *p!='/') { ++p; ++len; }
        if(len==1u && segment[0]=='.') continue;
        if(len==2u && segment[0]=='.' && segment[1]=='.') {
            if(used>1u) {
                --used;
                while(used>1u && normalized[used-1u]!='/') --used;
                normalized[used]='\0';
            }
            continue;
        }
        if(used>1u) {
            if(used+1u>=sizeof(normalized)) return 0;
            normalized[used++]='/';
        }
        if(used+len>=sizeof(normalized)) return 0;
        for(uint32_t i=0u;i<len;++i) normalized[used++]=segment[i];
        normalized[used]='\0';
    }
    return copy_text(out,normalized,cap);
}

static char *next_word(char **cursor) {
    char *p=*cursor;
    while(*p==' ') ++p;
    if(!*p) { *cursor=p; return (char *)0; }
    char *word=p;
    while(*p && *p!=' ') ++p;
    if(*p) *p++='\0';
    *cursor=p;
    return word;
}
static int parse_u32(const char *text, uint32_t *value) {
    uint32_t result=0u;
    if(!text || !*text) return 0;
    for(;*text;++text) {
        if(*text<'0' || *text>'9') return 0;
        const uint32_t digit=(uint32_t)(*text-'0');
        if(result>429496729u || (result==429496729u && digit>5u)) return 0;
        result=(result<<3u)+(result<<1u)+digit;
    }
    *value=result;
    return 1;
}
static char *skip_spaces(char *p) {
    while(*p==' ') ++p;
    return p;
}

static void make_disk_pattern(unsigned char *sector) {
    for (uint32_t i=0u;i<512u;++i) sector[i]=(unsigned char)(i^0xa5u);
}
static int disk_pattern_matches(const unsigned char *sector) {
    for (uint32_t i=0u;i<512u;++i)
        if(sector[i]!=(unsigned char)(i^0xa5u)) return 0;
    return 1;
}
/* Freestanding guest: provide the compiler's required memory primitive. */
void *memset(void *destination, int value, size_t count) {
    unsigned char *bytes = (unsigned char *)destination;
    for (size_t i = 0u; i < count; ++i)
        bytes[i] = (unsigned char)value;
    return destination;
}

static void print(const char *text) { (void)ddvm_write(1u,text,length_of(text)); }

/* Stream a regular file through bounded SVC reads; zero bytes marks EOF. */
static int display_file(const char *path) {
    char chunk[8];
    uint32_t offset=0u;
    for (;;) {
        const int32_t count=ddvm_file_read(path,chunk,offset,sizeof(chunk));
        if(count<0 || (uint32_t)count>sizeof(chunk)) return 0;
        if(count==0) return 1;
        if(ddvm_write(1u,chunk,(uint32_t)count)!=count) return 0;
        if(offset>UINT32_MAX-(uint32_t)count) return 0;
        offset+=(uint32_t)count;
    }
}

void _start(void) {
    char command[280], cwd[256]="/";
    print(banner);
    for (;;) {
        uint32_t used=0u; print(prompt);
        while(used+1u<sizeof(command)) {
            char input=0;
            if(ddvm_read(&input,1u)==0) continue;
            if(input=='\r') continue;
            if(input=='\n') { print("\n"); break; }
            if(input=='\b'||input==0x7f) {
                if(used) { --used; print("\b \b"); }
                continue;
            }
            command[used++]=input;
            (void)ddvm_write(1u,&input,1u);
        }
        command[used]='\0';
        char *argument=command;
        while(*argument && *argument!=' ') ++argument;
        if(*argument==' ') { *argument++='\0'; while(*argument==' ') ++argument; }
        else argument=(char *)0;

        if(equal(command,"help")) print(help);
        else if(equal(command,"version")) print(version);
        else if(equal(command,"pwd")) { print(cwd); print("\n"); }
        else if(equal(command,"cd")) {
            char target[256]; uint32_t metadata[5]={0u,0u,0u,0u,0u};
            const char *path=argument?argument:"/";
            if(resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_stat(target,metadata)==20 &&
               (metadata[1]&0170000u)==0040000u &&
               copy_text(cwd,target,sizeof(cwd))) print(cd_pass);
            else print(cd_fail);
        } else if(equal(command,"ls")) {
            char target[256], listing[256]; const char *path=argument?argument:".";
            const int32_t count=resolve_path(cwd,path,target,sizeof(target))?
                ddvm_dir_list(target,listing,sizeof(listing)):-1;
            if(count>=0) (void)ddvm_write(1u,listing,(uint32_t)count);
            else print(list_fail);
        } else if(equal(command,"stat")) {
            char target[256]; uint32_t metadata[5]={0u,0u,0u,0u,0u};
            const char *path=argument?argument:".";
            const int ok=resolve_path(cwd,path,target,sizeof(target)) &&
                ddvm_file_stat(target,metadata)==20 &&
                ((metadata[1]&0170000u)==0100000u ||
                 (metadata[1]&0170000u)==0040000u);
            print(ok?stat_pass:stat_fail);
        } else if(equal(command,"cat")) {
            char target[256];
            if(!argument || !resolve_path(cwd,argument,target,sizeof(target)) ||
               !display_file(target)) print(cat_fail);

        } else if(equal(command,"touch")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor); char target[256];
            if(path && !next_word(&cursor) && resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_create(target)>0) print("Created.\n");
            else print("Create failed.\n");
        } else if(equal(command,"write")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor), *offset_text=next_word(&cursor);
            uint32_t offset=0u; char target[256]; cursor=skip_spaces(cursor);
            const uint32_t count=length_of(cursor);
            if(path && offset_text && count>0u &&
               parse_u32(offset_text,&offset) &&
               resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_write(target,offset,cursor,count)==(int32_t)count)
                print("Written.\n");
            else print("Write failed.\n");
        } else if(equal(command,"mv")) {
            char *cursor=argument?argument:(char *)"";
            char *source=next_word(&cursor), *destination=next_word(&cursor);
            char old_target[256], new_target[256];
            if(source && destination && !next_word(&cursor) &&
               resolve_path(cwd,source,old_target,sizeof(old_target)) &&
               resolve_path(cwd,destination,new_target,sizeof(new_target)) &&
               ddvm_file_rename(old_target,new_target)==0) print("Moved.\n");
            else print("Move failed.\n");
        } else if(equal(command,"rm")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor); char target[256];
            if(path && !next_word(&cursor) && resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_delete(target)==0) print("Removed.\n");
            else print("Remove failed.\n");
        } else if(equal(command,"disk")) {
            unsigned char sector[512]; make_disk_pattern(sector);
            int ok=ddvm_disk_write(1u,sector,1u)==512;
            for(uint32_t i=0u;i<512u;++i) sector[i]=0u;
            ok=ok&&ddvm_disk_read(1u,sector,1u)==512&&disk_pattern_matches(sector);
            ok=ok&&ddvm_disk_read(0xffffffffu,sector,1u)<0;
            ok=ok&&ddvm_disk_read(0u,sector,9u)<0;
            ok=ok&&ddvm_disk_read(0u,(void *)(uintptr_t)0xfffffff0u,1u)<0;
            print(ok?disk_pass:disk_fail);
        } else if(equal(command,"file")) {
            static const char path[]="/docs/hello.txt"; char contents[64];
            const int32_t count=ddvm_file_read(path,contents,0u,sizeof(contents));
            if(count>0) (void)ddvm_write(1u,contents,(uint32_t)count);
            else print(file_fail);
        } else if(equal(command,"verify")) {
            unsigned char sector[512];
            const int ok=ddvm_disk_read(1u,sector,1u)==512&&disk_pattern_matches(sector);
            print(ok?verify_pass:verify_fail);
        } else if(equal(command,"mutate")) {
            static const char path[]="/docs/hello.txt";
            static const char temporary[]="/docs/v3.tmp";
            static const char renamed[]="/docs/v3-renamed.tmp";
            static const char replacement[]="V3!!";
            static const char original[]="DDVM";
            char check[4]; uint32_t metadata[5]={0u,0u,0u,0u,0u};
            int ok=ddvm_file_write(path,0u,(const void *)(uintptr_t)0xfffffff0u,4u)<0;
            ok=ok&&ddvm_file_write(path,0u,replacement,4u)==4;
            ok=ok&&ddvm_file_read(path,check,0u,4u)==4&&check[0]=='V'&&check[1]=='3'&&check[2]=='!'&&check[3]=='!';
            ok=ddvm_file_write(path,0u,original,4u)==4&&ok;
            ok=ok&&ddvm_file_create(temporary)>0;
            ok=ok&&ddvm_file_rename(temporary,renamed)==0;
            ok=ok&&ddvm_file_stat(renamed,metadata)==20&&metadata[2]==0u;
            ok=ok&&ddvm_file_delete(renamed)==0;
            print(ok?mutate_pass:mutate_fail);
        } else if(equal(command,"return")) ddvm_return();
        else if(equal(command,"exit")) ddvm_exit(0u);
        else if(used!=0u) print(unknown);
    }
}
