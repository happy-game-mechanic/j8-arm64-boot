#include "runtime.h"
#include <stddef.h>

static const char banner[] = "DroidDiag DDVM console\n";
static const char prompt[] = "dd> ";
static const char help[] = "Commands: help, version, pwd, cd <path>, ls [path], stat [path], file <path>, cat <path>, exec program, bash script, mkdir <path>, touch <path>, write <path> <offset> <text>, mv <source> <dest>, rm <path>, return, exit\n";
static const char version[] = "DroidDiag guest 0.1 (ARM32)\n";
static const char unknown[] = "Unknown command. Type help.\n";
static const char cat_fail[] = "File display: FAIL\n";
static const char list_fail[] = "Directory list: FAIL\n";
static const char stat_pass[] = "File metadata: PASS\n";
static const char stat_fail[] = "File metadata: FAIL\n";
static const char cd_pass[] = "Directory changed.\n";
static const char cd_fail[] = "Directory change: FAIL\n";
static const char readonly_fail[] = "Persistent USB paths are read-only; use /tmp.\n";
#define DDVM_SCRIPT_MAX 4096u
#define DDVM_SCRIPT_LINE_MAX 280u
#define DDVM_SCRIPT_VARIABLES 8u
static char script_text[DDVM_SCRIPT_MAX + 1u];
static uint32_t script_size, script_position;
static int script_active;
typedef struct { char name[32]; char value[96]; } script_variable;


static int equal_n(const char *left, const char *right, uint32_t count) {
    for (uint32_t i=0u;i<count;++i) if (left[i]!=right[i]) return 0;
    return 1;
}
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
        restore_spaces(joined);
    } else {
        uint32_t c=length_of(cwd), p=length_of(path);
        if(c+p+2u>sizeof(joined)) return 0;
        for(uint32_t i=0u;i<c;++i) joined[n++]=cwd[i];
        if(n>1u) joined[n++]='/';
        else if(n==0u) joined[n++]='/';
        for(uint32_t i=0u;i<p;++i) joined[n++]=(path[i]==0x1f?' ':path[i]);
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

static void restore_spaces(char *text) {
    while (*text) { if (*text == 0x1f) *text = ' '; ++text; }
}
static char *next_word(char **cursor) {
    char *p=*cursor;
    while(*p==' ') ++p;
    if(!*p) { *cursor=p; return (char *)0; }
    char *word=p;
    while(*p && *p!=' ') ++p;
    if(*p) *p++='\0';
    restore_spaces(word);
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

static int build_exec_path(const char *name, char *out, uint32_t capacity) {
    static const char prefix[] = "/debug/";
    static const char suffix[] = ".elf";
    uint32_t length = length_of(name);
    if (length == 0u || length + sizeof(prefix) + sizeof(suffix) > capacity)
        return 0;
    for (uint32_t i = 0u; i < length; ++i) {
        const char ch = name[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '-'))
            return 0;
    }
    uint32_t used = 0u;
    for (uint32_t i = 0u; i < sizeof(prefix) - 1u; ++i) out[used++] = prefix[i];
    for (uint32_t i = 0u; i < length; ++i) out[used++] = name[i];
    for (uint32_t i = 0u; i < sizeof(suffix); ++i) out[used++] = suffix[i];
    return 1;
}


static int script_name_valid(const char *name) {
    if (!name || !*name) return 0;
    for (; *name; ++name) {
        const char c = *name;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}
static int script_load(const char *name) {
    char path[256];
    uint32_t metadata[5] = {0u,0u,0u,0u,0u};
    static const char prefix[] = "/script/";
    static const char suffix[] = ".sh";
    uint32_t used = 0u;
    if (script_active || !script_name_valid(name) ||
        length_of(name) + sizeof(prefix) + sizeof(suffix) > sizeof(path)) return 0;
    for (uint32_t i=0u;i<sizeof(prefix)-1u;++i) path[used++]=prefix[i];
    for (uint32_t i=0u;name[i];++i) path[used++]=name[i];
    for (uint32_t i=0u;i<sizeof(suffix);++i) path[used++]=suffix[i];
    if (ddvm_file_stat(path,metadata)!=20 ||
        (metadata[1]&0170000u)!=0100000u || (metadata[1]&0111u)==0u ||
        metadata[2]>DDVM_SCRIPT_MAX) return 0;
    script_size=metadata[2]; script_position=0u;
    if (script_size && ddvm_file_read(path,script_text,0u,script_size)!=(int32_t)script_size)
        return 0;
    script_text[script_size]='\0';
    for (uint32_t i=0u;i<DDVM_SCRIPT_VARIABLES;++i) {
        script_vars[i].name[0]='\0'; script_vars[i].value[0]='\0';
    }
    script_active=1;
    return 1;
}
static int script_next_line(char *line, uint32_t capacity) {
    uint32_t used=0u;
    if (!script_active || script_position>=script_size) return 0;
    while (script_position<script_size) {
        const char c=script_text[script_position++];
        if (c=='\n') break;
        if (c=='\r') continue;
        if (used+1u>=capacity) { script_active=0; return -1; }
        line[used++]=c;
    }
    line[used]='\0';
    return 1;
}
static const char *script_variable_value(const char *name, uint32_t length) {
    for (uint32_t i=0u;i<DDVM_SCRIPT_VARIABLES;++i) {
        uint32_t j=0u;
        while (j<length && script_vars[i].name[j] && script_vars[i].name[j]==name[j]) ++j;
        if (j==length && script_vars[i].name[j]=='\0') return script_vars[i].value;
    }
    return "";
}
/* Remove quote delimiters, preserve quoted spaces, expand $NAME except in single quotes. */
static int script_prepare_line(const char *input, char *output, uint32_t capacity) {
    char quote=0; uint32_t used=0u;
    for (uint32_t i=0u; input[i]; ++i) {
        char c=input[i];
        if (quote && c==quote) { quote=0; continue; }
        if (!quote && (c=='\'' || c=='"')) { quote=c; continue; }
        if (c=='#' && !quote) break;
        if (c=='
void *memset(void *destination, int value, size_t count) {
    unsigned char *bytes = (unsigned char *)destination;
    for (size_t i = 0u; i < count; ++i)
        bytes[i] = (unsigned char)value;
    return destination;
}

static void print(const char *text) { (void)ddvm_write(1u,text,length_of(text)); }

static void print_u32(uint32_t value) {
    char digits[10];uint32_t used=0u;
    do { digits[used++]=(char)('0'+value%10u);value/=10u; } while(value&&used<sizeof(digits));
    while(used) { char ch=digits[--used];(void)ddvm_write(1u,&ch,1u); }
}
static void print_permissions(uint32_t mode) {
    char text[4];text[0]=(char)('0'+((mode>>6u)&7u));
    text[1]=(char)('0'+((mode>>3u)&7u));text[2]=(char)('0'+(mode&7u));
    text[3]='\0';print(text);
}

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
        uint32_t used=0u;
        if (!script_active) print(prompt);
        if (script_active) {
            const int line_status=script_next_line(command,sizeof(command));
            if (line_status==0) { script_active=0; continue; }
            if (line_status<0) { print("Script line too long.\n"); script_active=0; continue; }
            char prepared[DDVM_SCRIPT_LINE_MAX];
            const int prepared_status=script_prepare_line(command,prepared,sizeof(prepared));
            if (prepared_status<0) { print("Script syntax error.\n"); script_active=0; continue; }
            if (prepared_status==0) continue;
            const int assigned=script_assign(prepared);
            if (assigned>0) continue;
            if (assigned<0) { print("Script variable limit or syntax error.\n"); script_active=0; continue; }
            if (!copy_text(command,prepared,sizeof(command))) { print("Script line too long.\n"); script_active=0; continue; }
            used=length_of(command);
        } else {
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
        }
        char *argument=command;
        while(*argument && *argument!=' ') ++argument;
        if(*argument==' ') { *argument++='\0'; while(*argument==' ') ++argument; }
        else argument=(char *)0;

        if(equal(command,"help")) print(help);
        else if(equal(command,"bash")) {
            char *cursor=argument?argument:(char *)"";
            char *name=next_word(&cursor);
            if (!name || next_word(&cursor)) print("Usage: bash script\n");
            else if (script_load(name)) print("Script started.\n");
            else print("Script load failed: use /script/name.sh (maximum 4096 bytes).\n");
        }
        else if(equal(command,"echo")) {
            if(argument) { restore_spaces(argument); print(argument); }
            print("\n");
        }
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

        } else if(equal(command,"exec")) {
            char target[256];
            char *cursor = argument ? argument : (char *)"";
            char *name = next_word(&cursor);
            if (!name || next_word(&cursor)) {
                print("Usage: exec program\n");
            } else if (!build_exec_path(name, target, sizeof(target))) {
                print("Invalid program name. Use: exec program\n");
            } else if (ddvm_exec_path(target) == 0) {
                print("Program returned.\n");
            } else {
                print("Execution failed: program not found or invalid.\n");
            }
        } else if(equal(command,"file")) {
            char target[256];uint32_t metadata[5]={0u,0u,0u,0u,0u};
            if(argument&&resolve_path(cwd,argument,target,sizeof(target))&&
               ddvm_file_stat(target,metadata)==20) {
                const uint32_t kind=metadata[1]&0170000u;
                print("Type: ");
                if(kind==0100000u)print("regular file\n");
                else if(kind==0040000u)print("directory\n");
                else print("other\n");
                print("Inode: ");print_u32(metadata[0]);print("\nPermissions: ");
                print_permissions(metadata[1]&0777u);
                print("\nSize: ");print_u32(metadata[2]);print(" bytes\nLinks: ");
                print_u32(metadata[3]);print("\nAllocated blocks: ");
                print_u32(metadata[4]);print(" (512-byte sectors)\n");
            } else print("File inspection: FAIL\n");
        } else if(equal(command,"mkdir")) {
            char target[256];
            if(argument&&resolve_path(cwd,argument,target,sizeof(target))&&
               ddvm_dir_create(target)>0) print("Directory created.\n");
            else { print("Directory creation: FAIL\n"); print(readonly_fail); }
        } else if(equal(command,"touch")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor); char target[256];
            if(path && !next_word(&cursor) && resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_create(target)>0) print("Created.\n");
            else { print("Create failed.\n"); print(readonly_fail); }
        } else if(equal(command,"write")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor), *offset_text=next_word(&cursor);
            uint32_t offset=0u; char target[256]; cursor=skip_spaces(cursor);
            restore_spaces(cursor);
            const uint32_t count=length_of(cursor);
            if(path && offset_text && count>0u &&
               parse_u32(offset_text,&offset) &&
               resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_write(target,offset,cursor,count)==(int32_t)count)
                print("Written.\n");
            else { print("Write failed.\n"); print(readonly_fail); }
        } else if(equal(command,"mv")) {
            char *cursor=argument?argument:(char *)"";
            char *source=next_word(&cursor), *destination=next_word(&cursor);
            char old_target[256], new_target[256];
            if(source && destination && !next_word(&cursor) &&
               resolve_path(cwd,source,old_target,sizeof(old_target)) &&
               resolve_path(cwd,destination,new_target,sizeof(new_target)) &&
               ddvm_file_rename(old_target,new_target)==0) print("Moved.\n");
            else { print("Move failed.\n"); print(readonly_fail); }
        } else if(equal(command,"rm")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor); char target[256];
            if(path && !next_word(&cursor) && resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_delete(target)==0) print("Removed.\n");
            else { print("Remove failed.\n"); print(readonly_fail); }
        } else if(equal(command,"return")) { if(script_active) { script_active=0; print("Script returned.\n"); } else ddvm_return(); }
        else if(equal(command,"exit")) ddvm_exit(0u);
        else if(used!=0u) print(unknown);
    }
}
 && quote!='\'') {
            uint32_t start, end; const char *value;
            if (input[i+1u]=='{') {
                start=i+2u; end=start;
                while(input[end] && input[end]!='}') ++end;
                if (!input[end]) return -1;
                value=script_variable_value(input+start,end-start); i=end;
            } else {
                start=i+1u; end=start;
                while((input[end]>='A'&&input[end]<='Z') ||
                      (input[end]>='a'&&input[end]<='z') ||
                      (input[end]>='0'&&input[end]<='9') || input[end]=='_') ++end;
                if(end==start) { if(used+1u>=capacity)return -1; output[used++]=c; continue; }
                value=script_variable_value(input+start,end-start); i=end-1u;
            }
            for(uint32_t j=0u;value[j];++j) {
                if(used+1u>=capacity)return -1;
                output[used++]=(value[j]==' '?0x1f:value[j]);
            }
            continue;
        }
        if (c==' ' && quote) c=0x1f;
        if (used+1u>=capacity)return -1;
        output[used++]=c;
    }
    if (quote) return -1;
    output[used]='\0';
    return used?1:0;
}
static int script_assign(char *line) {
    uint32_t name_length=0u;
    while ((line[name_length]>='A'&&line[name_length]<='Z') ||
           (line[name_length]>='a'&&line[name_length]<='z') ||
           (name_length>0u && ((line[name_length]>='0'&&line[name_length]<='9') ||
                              line[name_length]=='_'))) ++name_length;
    if (!name_length || line[name_length]!='=') return 0;
    if (name_length>=sizeof(script_vars[0].name)) return -1;
    char *value=line+name_length+1u; restore_spaces(value);
    uint32_t slot=DDVM_SCRIPT_VARIABLES;
    for(uint32_t i=0u;i<DDVM_SCRIPT_VARIABLES;++i) {
        if ((!script_vars[i].name[0]) ||
            (length_of(script_vars[i].name)==name_length &&
             equal_n(script_vars[i].name,line,name_length))) { slot=i; break; }
    }
    if(slot==DDVM_SCRIPT_VARIABLES || length_of(value)>=sizeof(script_vars[slot].value)) return -1;
    for(uint32_t i=0u;i<name_length;++i)script_vars[slot].name[i]=line[i];
    script_vars[slot].name[name_length]='\0';
    return copy_text(script_vars[slot].value,value,sizeof(script_vars[slot].value))?1:-1;
}

/* Freestanding guest: provide the compiler's required memory primitive. */
void *memset(void *destination, int value, size_t count) {
    unsigned char *bytes = (unsigned char *)destination;
    for (size_t i = 0u; i < count; ++i)
        bytes[i] = (unsigned char)value;
    return destination;
}

static void print(const char *text) { (void)ddvm_write(1u,text,length_of(text)); }

static void print_u32(uint32_t value) {
    char digits[10];uint32_t used=0u;
    do { digits[used++]=(char)('0'+value%10u);value/=10u; } while(value&&used<sizeof(digits));
    while(used) { char ch=digits[--used];(void)ddvm_write(1u,&ch,1u); }
}
static void print_permissions(uint32_t mode) {
    char text[4];text[0]=(char)('0'+((mode>>6u)&7u));
    text[1]=(char)('0'+((mode>>3u)&7u));text[2]=(char)('0'+(mode&7u));
    text[3]='\0';print(text);
}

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

        } else if(equal(command,"exec")) {
            char target[256];
            char *cursor = argument ? argument : (char *)"";
            char *name = next_word(&cursor);
            if (!name || next_word(&cursor)) {
                print("Usage: exec program\n");
            } else if (!build_exec_path(name, target, sizeof(target))) {
                print("Invalid program name. Use: exec program\n");
            } else if (ddvm_exec_path(target) == 0) {
                print("Program returned.\n");
            } else {
                print("Execution failed: program not found or invalid.\n");
            }
        } else if(equal(command,"file")) {
            char target[256];uint32_t metadata[5]={0u,0u,0u,0u,0u};
            if(argument&&resolve_path(cwd,argument,target,sizeof(target))&&
               ddvm_file_stat(target,metadata)==20) {
                const uint32_t kind=metadata[1]&0170000u;
                print("Type: ");
                if(kind==0100000u)print("regular file\n");
                else if(kind==0040000u)print("directory\n");
                else print("other\n");
                print("Inode: ");print_u32(metadata[0]);print("\nPermissions: ");
                print_permissions(metadata[1]&0777u);
                print("\nSize: ");print_u32(metadata[2]);print(" bytes\nLinks: ");
                print_u32(metadata[3]);print("\nAllocated blocks: ");
                print_u32(metadata[4]);print(" (512-byte sectors)\n");
            } else print("File inspection: FAIL\n");
        } else if(equal(command,"mkdir")) {
            char target[256];
            if(argument&&resolve_path(cwd,argument,target,sizeof(target))&&
               ddvm_dir_create(target)>0) print("Directory created.\n");
            else { print("Directory creation: FAIL\n"); print(readonly_fail); }
        } else if(equal(command,"touch")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor); char target[256];
            if(path && !next_word(&cursor) && resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_create(target)>0) print("Created.\n");
            else { print("Create failed.\n"); print(readonly_fail); }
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
            else { print("Write failed.\n"); print(readonly_fail); }
        } else if(equal(command,"mv")) {
            char *cursor=argument?argument:(char *)"";
            char *source=next_word(&cursor), *destination=next_word(&cursor);
            char old_target[256], new_target[256];
            if(source && destination && !next_word(&cursor) &&
               resolve_path(cwd,source,old_target,sizeof(old_target)) &&
               resolve_path(cwd,destination,new_target,sizeof(new_target)) &&
               ddvm_file_rename(old_target,new_target)==0) print("Moved.\n");
            else { print("Move failed.\n"); print(readonly_fail); }
        } else if(equal(command,"rm")) {
            char *cursor=argument?argument:(char *)"";
            char *path=next_word(&cursor); char target[256];
            if(path && !next_word(&cursor) && resolve_path(cwd,path,target,sizeof(target)) &&
               ddvm_file_delete(target)==0) print("Removed.\n");
            else { print("Remove failed.\n"); print(readonly_fail); }
        } else if(equal(command,"return")) ddvm_return();
        else if(equal(command,"exit")) ddvm_exit(0u);
        else if(used!=0u) print(unknown);
    }
}
