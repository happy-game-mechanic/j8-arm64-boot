#include "mmu.h"
#include <string.h>
static void fault_set(ddvm_mmu_fault *f,ddvm_mmu_fault_kind k,ddvm_mmu_access a,uint32_t va,uint32_t fsr) {
 if(f){f->kind=k;f->access=a;f->virtual_address=va;f->fsr=fsr;}
}
bool ddvm_mmu_translate(const ddvm_mmu *m,ddvm_memory_bus *b,uint32_t va,ddvm_mmu_access a,bool priv,uint32_t *pa,ddvm_mmu_fault *f) {
 if(f)memset(f,0,sizeof(*f));
 if(!m||!b||!pa||a>DDVM_MMU_WRITE)return false;
 if(!m->enabled){*pa=va;return true;}
 if((m->ttbcr&7u)!=0u){fault_set(f,DDVM_MMU_FAULT_CONFIGURATION,a,va,0x5u);return false;}
 uint32_t da=(m->ttbr0&UINT32_C(0xffffc000))|(((va>>20)&0xfffu)*4u),d=0;
 if(!ddvm_bus_read(b,da,4u,DDVM_ACCESS_READ,&d)){fault_set(f,DDVM_MMU_FAULT_EXTERNAL,a,va,0xcu);return false;}
 if((d&3u)!=2u||(d&(1u<<18))){fault_set(f,DDVM_MMU_FAULT_TRANSLATION,a,va,0x5u);return false;}
 unsigned domain=(d>>5)&15u,dm=(m->dacr>>(domain*2u))&3u;
 if(dm==0u||dm==2u){fault_set(f,DDVM_MMU_FAULT_DOMAIN,a,va,0x9u);return false;}
 if(a==DDVM_MMU_FETCH&&(d&(1u<<4))){fault_set(f,DDVM_MMU_FAULT_PERMISSION,a,va,0xdu);return false;}
 if(dm==1u) {
  unsigned ap=((d>>10)&3u)|((d>>13)&4u);bool rd=false,wr=false;
  switch(ap) {
  case 1:rd=priv;wr=priv;break;
  case 2:rd=true;wr=priv;break;
  case 3:rd=true;wr=true;break;
  case 5:rd=priv;break;
  case 6:case 7:rd=true;break;
  default:break;
  }
  if(a==DDVM_MMU_WRITE?!wr:!rd){fault_set(f,DDVM_MMU_FAULT_PERMISSION,a,va,0xdu);return false;}
 }
 *pa=(d&UINT32_C(0xfff00000))|(va&0xfffffu);
 return true;
}
bool ddvm_mmu_access_cpu(ddvm_arm32 *cpu,ddvm_mmu *m,ddvm_memory_bus *b,uint32_t va,ddvm_mmu_access a,bool priv,uint32_t insn,uint32_t *pa) {
 if(!cpu||!m||!b||!pa)return false;
 ddvm_mmu_fault f;
 if(ddvm_mmu_translate(m,b,va,a,priv,pa,&f))return true;
 cpu->mmu_fault.kind=(uint32_t)f.kind;
 cpu->mmu_fault.access=(uint32_t)f.access;
 cpu->mmu_fault.virtual_address=f.virtual_address;
 cpu->mmu_fault.fsr=f.fsr;
 if(a==DDVM_MMU_FETCH)(void)ddvm_arm32_raise_prefetch_abort(cpu,va);
 else (void)ddvm_arm32_raise_data_abort(cpu,insn);
 return false;
}
