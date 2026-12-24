/* Only the ordinary equipment-description path. No retained UI objects. */
#include <windows.h>
#include <stdint.h>
#include "focus.h"
const unsigned char *HintBase;
volatile long HintCount[H_RESULTS];

typedef const unsigned char *Ptr;
#define READ(p,off,T) (*(T const volatile *)((uintptr_t)(p)+(off)))
#define U8(p,off) READ(p,off,uint8_t)
#define U16(p,off) READ(p,off,uint16_t)
#define U32(p,off) READ(p,off,uint32_t)
#define P(p,off) READ(p,off,Ptr)

static int group(Ptr s) {
    /* The group names are copied from UI resources. Only the key name
       itself is interned by the installed Nioh2Menu_v2. */
    if (!s) return -1;
    switch (U8(s,0)) {
    case 'U': return U32(s,1)==0x52455050 && !U8(s,5) ? 0:-1; /* PPER */
    case 'M': return U32(s,1)==0x4c444449 && U16(s,5)==0x45 ? 1:-1; /* IDDLE */
    case 'L': return U32(s,1)==0x5245574f && !U8(s,5) ? 2:-1; /* OWER */
    default: return -1;
    }
}
static unsigned label(Ptr row) {
    static const unsigned tags[8]={0,0x017875F0,0x014938DF,0x01544771,
                                     0x0154D715,0x015558EA,0x015B155E,0};
    unsigned a=U8(row,0x68), b=U8(row,0x69), c=U8(row,0x6a);
    return (a|b|c)>1 ? 0 : tags[a+2*b+4*c];
}
static enum HintResult check_focus(Ptr f,unsigned text,unsigned sid,Ptr row,const void *panel) {
    Ptr base=HintBase;
    if (!base || !f || !row || !panel || !text || !sid || sid>65535) return H_ID;
    uintptr_t caller=(uintptr_t)P(f,0x2118)-(uintptr_t)base;
    Ptr menu=NULL;
    switch(caller) {
    case 0xF18CCB:
        menu=P(f,0x2108);
        if (U16(f,0x2110)!=sid) return H_ID;
        break;
    case 0xF420FA: case 0xF42205: menu=P(f,0x2138);break;
    case 0xF42D31: menu=P(f,0x2110);break;
    default:return H_CALLER;
    }
    if (!menu || U32(f,0x34)!=0 || P(f,0x38)!=row || P(f,0x48)!=panel ||
        U32(f,0x30)!=text || U16(row,0)!=sid || U8(row,0x2d) || U8(row,0x90) ||
        label(row)!=text) return H_ID;
    Ptr ui=P(base,0x1E66400);
    if (!ui || P(ui,0x268)!=panel || P(ui,0x270)!=menu) return H_OWNER;
    unsigned weapon=U32(menu,0x4A60);
    if (weapon>10 || weapon!=U8(row,0x2f)) return H_OWNER;
    Ptr cursor=P(menu,0x4AB8);
    Ptr vt=cursor?P(cursor,0):NULL;
    if (!vt || P(vt,0x50)!=base+0x212C10) return H_SELECTOR;
    unsigned picked=U32(cursor,0x10);
    if (picked>=256) return H_SELECTOR;
    /* EB4740 skips both empty physical slots and rows without a descriptor.
       Stop at the visible index. Never cache a row across calls. */
    unsigned visible=0, i=0;
    Ptr entry=NULL, d=NULL;
    for(;i<256;i++) {
        entry=P(menu,0x4260+8*i);
        if (!entry || !(d=P(entry,8))) continue;
        if (visible++==picked) break;
    }
    if (i==256 || U8(entry,0x30)) return H_ENTRY;
    if (P(d,8)!=base+0x16B88F0) return H_NATIVE;  /* DOWN_TRIANGLE, key 10 */
    if (caller==0xF420FA && (U32(f,0x2108)!=picked || U32(f,0x2100)!=i ||
                              P(f,0x20E8)!=menu+0x4260+8*i)) return H_ENTRY;
    Ptr name=P(d,0);
    int t=group(name);
    if (t<0) return H_STANCE;
    int list=caller==0xF42D31;
    if (list) {
        /* The caller just resolved the highlighted SID and retained its row.
           Requiring it to equal the equipped SID would break previews. */
        Ptr choices=P(f,0x2108);
        if (!choices || P(ui,0x280)!=choices || P(choices,0xC8)!=base+0xEFB4F0 ||
            P(f,0x20F0)!=row || U16(f,0x2100)!=sid) return H_CANDIDATE_MISMATCH;
    } else {
        Ptr slots=P(base,0x1E66418);
        if (!slots || U16(slots,0x1C9868+2*((weapon*3+t)*31+10))!=sid) return H_EQUIP_MISMATCH;
    }
    if (P(base,0x1E66400)!=ui || P(ui,0x268)!=panel || P(ui,0x270)!=menu ||
        P(menu,0x4AB8)!=cursor || P(cursor,0)!=vt || U32(cursor,0x10)!=picked ||
        P(menu,0x4260+8*i)!=entry || P(entry,8)!=d || U8(entry,0x30) ||
        P(d,8)!=base+0x16B88F0 || P(d,0)!=name ||
        U32(menu,0x4A60)!=weapon || U16(row,0)!=sid) return H_UNSTABLE;
    return list?H_LIST:H_EQUIPPED;
}
int ShouldHide(Ptr frame, unsigned hint, unsigned sid, Ptr row, const void *panel) {
    enum HintResult result;
    __try { result=check_focus(frame,hint,sid,row,panel); }
    __except (GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ?
              EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        result=H_FAULT;
    }
    InterlockedIncrement(&HintCount[result]);
    return result==H_EQUIPPED || result==H_LIST;
}
