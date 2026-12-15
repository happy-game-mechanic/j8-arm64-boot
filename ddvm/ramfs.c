#include "ramfs.h"
#include <string.h>
bool ddvm_ramfs_path(const char *p) {
    return p && p[0]=='/' && p[1]=='t' && p[2]=='m' && (p[3]=='/' || p[3]=='\\0');
}
static int lookup(ddvm_ramfs *f,const char *p) {
    for(unsigned i=0;i<DDVM_RAMFS_ENTRIES;i++) if(f->entries[i].used && strcmp(f->entries[i].path,p)==0)return (int)i;
    return -1;
}
static bool parent(ddvm_ramfs *f,const char *p) {
    char q[DDVM_RAMFS_PATH]; size_t n=strlen(p),s=n;
    while(s>1 && p[s-1]!='/')--s;
    if(s<=1)strcpy(q,"/tmp"); else {memcpy(q,p,s-1);q[s-1]='\\0';}
    int i=lookup(f,q);return i>=0 && (f->entries[i].mode&0170000u)==0040000u;
}
void ddvm_ramfs_init(ddvm_ramfs *f) {
    if(!f)return;memset(f,0,sizeof(*f));strcpy(f->entries[0].path,"/tmp");
    f->entries[0].mode=0040755u;f->entries[0].links=2;f->entries[0].used=true;f->initialized=true;
}
bool ddvm_ramfs_stat(ddvm_ramfs *f,const char *p,uint32_t v[5]) {
    if(!f||!f->initialized||!ddvm_ramfs_path(p)||!v)return false;
    int i=lookup(f,p);if(i<0)return false;
    v[0]=(uint32_t)i+1;v[1]=f->entries[i].mode;v[2]=f->entries[i].size;
    v[3]=f->entries[i].links;v[4]=(f->entries[i].size+511u)/512u;return true;
}
bool ddvm_ramfs_read(ddvm_ramfs *f,const char *p,uint32_t off,void *out,size_t len,size_t *count) {
    if(count)*count=0;if(!f||!f->initialized||!ddvm_ramfs_path(p)||(!out&&len))return false;
    int i=lookup(f,p);if(i<0||(f->entries[i].mode&0170000u)!=0100000u)return false;
    if(off>=f->entries[i].size)return true;size_t n=f->entries[i].size-off;if(n>len)n=len;
    if(n)memcpy(out,f->entries[i].data+off,n);if(count)*count=n;return true;
}
bool ddvm_ramfs_list(ddvm_ramfs *f,const char *p,char *out,size_t cap,size_t *count) {
    if(count)*count=0;if(!f||!f->initialized||!ddvm_ramfs_path(p)||!out)return false;
    int d=lookup(f,p);if(d<0||(f->entries[d].mode&0170000u)!=0040000u)return false;
    size_t plen=strlen(p),used=0;
    for(unsigned i=0;i<DDVM_RAMFS_ENTRIES;i++)if(f->entries[i].used&&i!=(unsigned)d){
        const char *q=f->entries[i].path;if(strncmp(q,p,plen)||q[plen]!='/')continue;
        const char *name=q+plen+1;if(!*name||strchr(name,'/'))continue;
        size_t n=strlen(name);if(used+n+1>cap)return false;memcpy(out+used,name,n);used+=n;out[used++]='\\n';
    }
    if(count)*count=used;return true;
}
bool ddvm_ramfs_create(ddvm_ramfs *f,const char *p,bool dir,uint32_t *ino) {
    if(!f||!f->initialized||!ddvm_ramfs_path(p)||!strcmp(p,"/tmp")||lookup(f,p)>=0||!parent(f,p))return false;
    int i=-1;for(unsigned j=0;j<DDVM_RAMFS_ENTRIES;j++)if(!f->entries[j].used){i=(int)j;break;}if(i<0)return false;
    ddvm_ramfs_entry *e=&f->entries[i];memset(e,0,sizeof(*e));strcpy(e->path,p);
    e->mode=(uint16_t)((dir?0040000u:0100000u)|(dir?0755u:0644u));e->links=dir?2u:1u;e->used=true;
    if(ino)*ino=(uint32_t)i+1;return true;
}
bool ddvm_ramfs_write(ddvm_ramfs *f,const char *p,uint32_t off,const void *data,size_t len,size_t *count) {
    if(count)*count=0;if(!f||!f->initialized||!ddvm_ramfs_path(p)||(!data&&len))return false;
    int i=lookup(f,p);if(i<0||(f->entries[i].mode&0170000u)!=0100000u||off>DDVM_RAMFS_DATA||len>DDVM_RAMFS_DATA-off)return false;
    if(len)memcpy(f->entries[i].data+off,data,len);if(off+len>f->entries[i].size)f->entries[i].size=(uint32_t)(off+len);
    if(count)*count=len;return true;
}
bool ddvm_ramfs_rename(ddvm_ramfs *f,const char *a,const char *b) {
    if(!f||!ddvm_ramfs_path(a)||!ddvm_ramfs_path(b)||!strcmp(a,"/tmp")||lookup(a?f:NULL,a)<0||lookup(f,b)>=0||!parent(f,b))return false;
    int i=lookup(f,a);if((f->entries[i].mode&0170000u)==0040000u)return false;strcpy(f->entries[i].path,b);return true;
}
bool ddvm_ramfs_delete(ddvm_ramfs *f,const char *p) {
    if(!f||!ddvm_ramfs_path(p)||!strcmp(p,"/tmp"))return false;int i=lookup(f,p);if(i<0)return false;
    if((f->entries[i].mode&0170000u)==0040000u){size_t n=strlen(p);for(unsigned j=0;j<DDVM_RAMFS_ENTRIES;j++)
        if(f->entries[j].used&&strncmp(f->entries[j].path,p,n)==0&&f->entries[j].path[n]=='/')return false;}
    memset(&f->entries[i],0,sizeof(f->entries[i]));return true;
}
