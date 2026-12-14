#include "mmu.h"
#include <string.h>
static void fault_set(ddvm_mmu_fault *f,ddvm_mmu_fault_kind k,ddvm_mmu_access a,uint32_t va,uint32_t fsr) {
 if(f){f->kind=k;f->access=a;f->virtual_address=va;f->fsr=fsr;}
}
static bool permission_ok(unsigned ap,ddvm_mmu_access a,bool priv) {
 bool rd=false,wr=false;
 switch(ap) {
 case 1:rd=priv;wr=priv;break;
 case 2:rd=true;wr=priv;break;
 case 3:rd=true;wr=true;break;
 case 5:rd=priv;break;
 case 6:case 7:rd=true;break;
 default:break;
 }
 return a==DDVM_MMU_WRITE?wr:rd;
}
bool ddvm_mmu_translate(const ddvm_mmu *m,ddvm_memory_bus *b,uint32_t va,ddvm_mmu_access a,bool priv,uint32_t *pa,ddvm_mmu_fault *f) {
 if(f)memset(f,0,sizeof(*f));
 if(!m||!b||!pa||a>DDVM_MMU_WRITE)return false;
 if(!m->enabled){*pa=va;return true;}
 const unsigned n=m->ttbcr&7u;
 /* Short-descriptor only: reject EAE, PD0/PD1, and reserved fields. */
 if((m->ttbcr&~UINT32_C(0x7))!=0u){fault_set(f,DDVM_MMU_FAULT_CONFIGURATION,a,va,0x5u);return false;}
 const bool use_ttbr1=n!=0u && (va>>(32u-n))!=0u;
 const uint32_t table_base=use_ttbr1
     ? (m->ttbr1&UINT32_C(0xffffc000))
     : (m->ttbr0 & (UINT32_MAX << (14u-n)));
 const uint32_t l1_index=use_ttbr1 ? ((va>>20)&0xfffu)
                                      : ((va>>20)&(0xfffu>>n));
 uint32_t l1a=table_base|(l1_index*4u),l1=0;
 if(!ddvm_bus_read(b,l1a,4u,DDVM_ACCESS_READ,&l1)){fault_set(f,DDVM_MMU_FAULT_EXTERNAL,a,va,0xcu);return false;}
 unsigned type=l1&3u,domain=(l1>>5)&15u,dm=(m->dacr>>(domain*2u))&3u;
 uint32_t desc=0,physical=0,translation_fsr=0,domain_fsr=0,permission_fsr=0;
 bool xn=false;unsigned ap=0;
 if(type==2u) {
  if(l1&(1u<<18)){fault_set(f,DDVM_MMU_FAULT_TRANSLATION,a,va,0x5u);return false;}
  desc=l1;xn=(desc&(1u<<4))!=0;
  ap=((desc>>10)&3u)|((desc>>13)&4u);
  physical=(desc&UINT32_C(0xfff00000))|(va&0xfffffu);
  translation_fsr=0x5u;domain_fsr=0x9u;permission_fsr=0xdu;
 } else if(type==1u) {
  uint32_t l2a=(l1&UINT32_C(0xfffffc00))|(((va>>12)&0xffu)*4u),l2=0;
  if(!ddvm_bus_read(b,l2a,4u,DDVM_ACCESS_READ,&l2)){fault_set(f,DDVM_MMU_FAULT_EXTERNAL,a,va,0xeu);return false;}
  unsigned l2type=l2&3u;
  if(l2type!=2u&&l2type!=3u){fault_set(f,DDVM_MMU_FAULT_TRANSLATION,a,va,0x7u);return false;}
  desc=l2;xn=l2type==3u;
  ap=((desc>>4)&3u)|((desc>>7)&4u);
  physical=(desc&UINT32_C(0xfffff000))|(va&0xfffu);
  translation_fsr=0x7u;domain_fsr=0xbu;permission_fsr=0xfu;
 } else {
  fault_set(f,DDVM_MMU_FAULT_TRANSLATION,a,va,0x5u);return false;
 }
 if(dm==0u||dm==2u){fault_set(f,DDVM_MMU_FAULT_DOMAIN,a,va,domain_fsr);return false;}
 if(a==DDVM_MMU_FETCH&&xn){fault_set(f,DDVM_MMU_FAULT_PERMISSION,a,va,permission_fsr);return false;}
 if(dm==1u&&!permission_ok(ap,a,priv)){fault_set(f,DDVM_MMU_FAULT_PERMISSION,a,va,permission_fsr);return false;}
 *pa=physical;
 (void)translation_fsr;
 return true;
}
bool ddvm_mmu_access_cpu(ddvm_arm32 *cpu,ddvm_mmu *m,ddvm_memory_bus *b,uint32_t va,ddvm_mmu_access a,bool priv,uint32_t insn,uint32_t *pa) {
 if(!cpu||!m||!b||!pa)return false;
 ddvm_mmu_fault f;
 if(ddvm_mmu_translate(m,b,va,a,priv,pa,&f))return true;
 cpu->mmu_fault.kind=(uint32_t)f.kind;cpu->mmu_fault.access=(uint32_t)f.access;
 cpu->mmu_fault.virtual_address=f.virtual_address;cpu->mmu_fault.fsr=f.fsr;
 if(a==DDVM_MMU_FETCH) {
  cpu->mmu_ifsr=f.fsr;cpu->mmu_ifar=va;
  (void)ddvm_arm32_raise_prefetch_abort(cpu,va);
 } else {
  cpu->mmu_dfsr=f.fsr|(a==DDVM_MMU_WRITE?(1u<<11):0u);
  cpu->mmu_dfar=va;
  (void)ddvm_arm32_raise_data_abort(cpu,insn);
 }
 return false;
}
