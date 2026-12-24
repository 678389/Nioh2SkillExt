/* NI27. Provenance lives in a committed transition, never in a remembered
 * keypress or a global "currently performing a skill" flag. */
#include "ni2_base.inc"
enum { M_CONT,M_UP,M_PRESS,M_AUTO,M_UP0,M_CIRCLE_UP,M_Q,M_HELD,M_RETURN,M_REPEAT,M_HELD_SINGLE,M_HOLD2,M_UP2,M_SNAP,M_EDGE };
typedef struct {
    uint16_t skill,entry,src,dst,slot;
    uint8_t mode,forked,original[55],fork[55];
} Next;
#include "next.inc"
#define COUNT3 (sizeof nexts/sizeof *nexts)
#define TAG3 0x6b00
#define TRACE3 0xe3
typedef char trace_index_fits[(COUNT3<=65536-TAG3)?1:-1];
static volatile LONG events3[COUNT3];

static const uint8_t *local_pad(const uint8_t *self) {
    uintptr_t base=g_env1.game_base;
    if (!base || !g_env1.actor_vtbl || g_env1.act_read ||
        (uintptr_t)ptr_at(self,0)!=g_env1.actor_vtbl) return NULL;
    const uint8_t *p=ptr_at((const void*)base,NI_LOCAL);
    if (!p || p!=ptr_at(self,0x50)) return NULL;
    const uint8_t *chain=ptr_at(p,0x260), *pad=ptr_at(self,0x10);
    if (!chain || !pad || ptr_at(chain,0)!=p || ptr_at(chain,8)!=self ||
        ptr_at(chain,0x18)!=pad || ptr_at(pad,0x18)!=p || read32(pad,0x180)>=4 ||
        (uintptr_t)ptr_at(pad,0)!=base+NI_PAD) return NULL;
    return pad;
}

static int came_from(const uint8_t *in,unsigned skill,unsigned start,unsigned now) {
    if (!in || read16(in,20)!=now) return 0;
    if (now==start) {
        if (from_extra(in) && read32(in,44)==skill) return 1;
        /* The tonfa charge can return to its own entry three times.  Accept
         * only a committed private copy, never a matching native self-loop. */
        if (skill==0x69d2 && start==0xd97) {
            unsigned idx=read16(in,8)-TAG3;
            if (idx>=COUNT3) return 0;
            const Next *n=nexts+idx;
            return n->skill==skill && n->entry==start && n->src==start && n->dst==start &&
                   n->mode==M_AUTO && n->forked && n->slot>=5059 && n->slot<=5061 &&
                   !memcmp(in,n->fork,55);
        }
        /* Only tagged repeats can carry provenance back to the starter.
         * Native entries with identical destinations must remain native. */
        if (!((skill==0xb162 && start==0xd8f) ||
              (skill==0xc788 && start==0xdd5))) return 0;
    }
    unsigned j=read16(in,8)-TAG3;
    /* A base throw can enter the Yin action through its native learned
     * branch. Only the two exact committed transitions transfer ownership. */
    if (j<COUNT3 && nexts[j].skill!=skill) {
        const Next *n=nexts+j;
        if (!((skill==0x44c3 && start==0xc7f && now==0xc83 && n->slot==834 && n->skill==0x5a7f && n->src==0xc81) ||
              (skill==0x55b9 && start==0xccb && now==0xcd0 && n->slot==2003 && n->skill==0xc609 && n->src==0xccd))) return 0;
        return n->forked && n->mode==M_HELD_SINGLE && n->dst==now &&
               read32(n->original,44)==skill && !memcmp(in,n->fork,55);
    }
    return j<COUNT3 && (now!=start || nexts[j].mode==M_REPEAT || (nexts[j].mode==M_SNAP && nexts[j].slot==5714)) && nexts[j].forked && nexts[j].dst==now && nexts[j].skill==skill &&
           !memcmp(in,nexts[j].fork,55);
}
static int reject_original(uint8_t *copy,const uint8_t *rec) {
    memcpy(copy,rec,55);
    /* Original keys cannot advance the same active extra chain. Both
     * predicates are evaluated against the same pad; their AND is false. */
    copy[11]=5;copy[12]=0;copy[13]=5;copy[14]=3;
    memset(copy+16,0,4);memset(copy+55,0,9);copy[55]=255;
    return 1;
}
/* These 73 early branches choose ordinary strong attacks. The caller has
 * verified the local actor, committed extra starter, skill, action and full
 * record signature. Let the first native skill window read either button up.
 * Do not alter any timing or store a latch across re-presses. */
static int early_heavy(const Next *n) {
    if (n->src!=n->entry || n->forked) return 0;
    unsigned slot=n->slot;
    switch(n->skill) {
        case 0x8289:return slot>=5367 && slot<=5375;
        case 0xd459:return slot>=5533 && slot<=5541;
        case 0x718d:return slot>=5265 && slot<=5273;
        case 0x65c9:return slot>=5332 && slot<=5334;
        case 0x39ef:return slot>=5112 && slot<=5117;
        case 0xd15f:return slot>=5658 && slot<=5663;
        case 0x147b:return slot>=5417 && slot<=5425;
        case 0x5cc1:return slot>=5611 && slot<=5616;
        case 0x69d2:return slot>=5062 && slot<=5067;
        case 0x1eef:return slot>=5113 && slot<=5114;
        case 0xacda:return slot==5478 || slot==5479;
        case 0x5a7f:return slot==823;
        case 0x44c3:return slot==827;
        case 0x610b:return slot==831;
        case 0xc609:return slot==1992;
        case 0x55b9:return slot==1996;
        case 0x3cf6:return slot==2000;
        default:return 0;
    }
}
#include "quake.inc"
static int quake_start(const uint8_t *in) {
    for (unsigned i=0;i<sizeof quake_starts/sizeof *quake_starts;i++)
        if (!memcmp(in,quake_starts[i],55)) return 1;
    return 0;
}
static int route3(const uint8_t *self,const uint8_t *rec,uint8_t *copy) {
    unsigned target=read16(rec,20);
    if (!ni3_target(target)) return 0;
    const uint8_t *in=ptr_at(self,0xa0);
    if (!in) return 0;
    unsigned prior=read16(in,8)-TAG3;
    if (prior>=COUNT3 && !from_extra(in)) return 0;
    const uint8_t *act=ptr_at(self,0x58);
    if (!act) return 0;
    unsigned src=read32(act,0);
    const uint8_t *node=ptr_at(act,0x20);
    if (!node) return 0;
    unsigned skill=read32(node,0xa0);
    /* The 0DAE selector has no animation. The incoming transition is
     * already available while the actor still exposes its previous action.
     * Recognize only a full private axe starter and the two selection routes.
     * In particular the fist action numbered 0DAE must stay independent. */
    int virtual_quake=0;
    unsigned previous_src=src;
    if (read16(in,20)==0xdae && read32(in,44)==0x24f0) {
        if ((target!=0xd80 && target!=0xd7d) || (src==0xdae && skill!=0x24f0) ||
            !quake_start(in)) return 0;
        virtual_quake=1;
        src=0xdae;skill=0x24f0;
    } else if (skill==0x4ebc && read16(in,20)==0x1c) {
        /* Virtual guard-hit node. The real action has not changed yet.
         * Validate its exact tagged edge before entering the shared row. */
        if (prior>=COUNT3 || nexts[prior].src!=src ||
            !came_from(in,skill,0xfd9,0x1c)) return 0;
        src=0x1c;
    } else if (read16(in,20)!=src) return 0;
    const uint8_t *pad=local_pad(self);
    if (!pad) return 0;
    /* On Snow Moon Flower the normal private starter is earlier in the list
     * than the two native follow-ups. Avoid restarting stage one on a press. */
    if (target==0xfb8 && skill==0x3887 &&
        (src==0xfbb || src==0xfbc || src==0xfbe || src==0xfbf || src==0xfc1) &&
        from_extra(rec) && read32(rec,44)==skill && came_from(in,skill,0xfb8,src))
        return reject_original(copy,rec);
    for (unsigned k=0;k<COUNT3;k++) {
        const Next *n=nexts+k;
        if (target!=n->dst || src!=n->src || skill!=n->skill ||
            !came_from(in,skill,n->entry,src)) continue;
        if (virtual_quake && (n->mode!=M_AUTO || !n->forked ||
            (n->slot!=4774 && n->slot!=4775))) continue;
        int orig=!memcmp(rec,n->original,55);
        if (n->forked && orig) return reject_original(copy,rec);
        if (n->forked ? memcmp(rec,n->fork,55)!=0 : !orig) continue;
        if (virtual_quake && g_env1.log) {
            static volatile LONG seen_selector;
            LONG bit=1L<<(n->slot-4774);
            if (!(seen_selector&bit) && !(InterlockedOr(&seen_selector,bit)&bit)) {
                char msg[120];
                snprintf(msg,sizeof msg,"NI27 selector edge=%u previous=%04X incoming=0DAE same_history=%u",
                    n->slot,previous_src,(unsigned)(ptr_at(self,0xa8)==in));
                g_env1.log(msg);
            }
        }
        unsigned held=read32(pad,0x58),snap=read32(pad,0x70);
        memcpy(copy,n->original,55);
        /* Carry the stance of the private record into the scratch predicate.
         * Only these two tagged chains omit 0050. Keep 0046, learned upgrade
         * IDs, and the original light-attack follow-up button intact. */
        if (n->forked && (n->skill==0xf6e8 || n->skill==0xeb0d) &&
            read16(n->original,0)==0x50 && read16(n->fork,0)==0xffff)
            copy[0]=copy[1]=255;
        switch(n->mode) {
          case M_EDGE:
            /* Native 14/02 needs this frame's release edge, not the
             * level after release. Keep the original action window. */
            copy[11]=(read32(pad,0x68)&8)?3:5;break;
          case M_SNAP:
            /* 14/06 consumes continuous input from the last snapshot. */
            copy[11]=3;copy[13]=5;copy[14]=6;break;
          case M_CONT: copy[11]=3;copy[13]=5;copy[14]=6;break;
          case M_PRESS: copy[11]=3;copy[13]=5;copy[14]=0;break;
          case M_UP: case M_UP0:
            if (n->mode==M_UP && early_heavy(n)) reject_original(copy,rec);
            else copy[11]=(held&8)?5:3;
            break;
          case M_CIRCLE_UP: copy[11]=3;break; /* Guard has a distinct exit. */
          case M_Q: copy[13]=3;break; /* Keep both native thresholds. */
          case M_HOLD2:
            /* Keep group 1 intact, including 20/05 and 23/05. Q2 belongs
             * to the initiating attack button, not the guard. */
            copy[13]=3;
            if (copy[11]!=5) { copy[50]=5;copy[51]=0; }
            break;
          case M_UP2:
            /* Release either button, retaining the first direction test. */
            copy[13]=(held&8)?5:3;break;
          case M_HELD_SINGLE:
            /* The hatchet thresholds belong to the throw button. Keep the
             * original first Q with Circle and give L1 the unused zero Q. */
            if (n->original[16] || n->original[17]) {
                copy[11]=3;copy[13]=5;copy[14]=0;break;
            }
            /* A single native button becomes two current held groups.
             * Do not inherit a press edge or require an old guard snapshot. */
            copy[11]=5;copy[12]=0;
            if (n->skill==0xacda && (n->slot==5480 || n->slot==5482)) {
                /* Keep the native 21/04 direction in group two. These
                 * signatures have an unused third group, both Qs zero. */
                copy[50]=3;copy[51]=0;
            } else {
                copy[13]=3;copy[14]=0;
            }
            break;
          case M_HELD: copy[13]=3;break; /* Guard, Circle and optional direction. */
          case M_RETURN:
            /* The upper/mid form return precedes all held branches. Wait
             * for either button up. Native form and stance conditions stay. */
            copy[11]=(held&8)?5:3;copy[12]=3;break;
          case M_REPEAT: /* Keep native guard-continuous + attack press, Q and timing. */
          case M_AUTO: break;
          default: return 0;
        }
        memset(copy+55,0,9);copy[55]=255;copy[56]=TRACE3;copy[57]=(uint8_t)k;copy[60]=(uint8_t)(k>>8);
        copy[58]=(uint8_t)(held&40);copy[59]=(uint8_t)(snap&40);
        return 1;
    }
    return 0;
}

void* __fastcall hook1_decide(void *self,void *rec,uint8_t *copy) {
    if (self && rec && copy && g_env1.game_base) {
        __try { if (route3(self,rec,copy)) return copy; }
        __except(EXCEPTION_EXECUTE_HANDLER) { /* Fall through with original input. */ }
    }
    return ni2_decide(self,rec,copy);
}
uint64_t __fastcall ni_after(const uint8_t *copy,uint64_t raw) {
    if (copy[55]!=255) return ni2_after(copy,raw);
    unsigned k=copy[57] | ((unsigned)copy[60]<<8);
    if (copy[56]!=TRACE3 || k>=COUNT3 || !g_env1.log) return raw;
    unsigned ok=(raw&255u)!=0,held=copy[58],snap=copy[59];
    unsigned bit=((held&8)>>3)|((held&32)>>4)|((snap&8)>>1)|((snap&32)>>2)|(ok<<4);
    LONG mask=(LONG)(1u<<bit);
    if (!(events3[k]&mask) && !(InterlockedOr(&events3[k],mask)&mask)) {
        const Next *r=nexts+k;
        char msg[160];
        snprintf(msg,sizeof msg,"NI27 K1 sid=%04X src=%04X dst=%04X edge=%u held=%02X continuous=%02X input_ok=%u",
            r->skill,r->src,r->dst,r->slot,held,snap,ok);
        g_env1.log(msg);
    }
    return raw;
}

/* The NI3 Mercy exception is unchanged. Column eligibility lives in ni27_wl.inc. */
static int mercy(void *self,const uint8_t *rec,uint8_t *copy) {
    if (!self || !rec || !g_env1.game_base || g_env1.act_read) return 0;
    __try {
        if (read16(rec,0)!=0x50 || read16(rec,20)!=0xcb0 || !local_pad(self)) return 0;
        unsigned stance=read32(self,0x340);
        if (stance!=1 && stance!=2) return 0;
        uint8_t scratch[64];
        for (int k=0;k<(int)NR;k++) {
            if (rules[k].skill!=0x7854 || (rules[k].slot!=5144 && rules[k].slot!=5145)) continue;
            if (attempt(g_env1.game_base,self,rec,scratch,k)!=0) continue;
            memcpy(copy,rec,64);copy[0]=copy[1]=255;
            return (int)stance;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return 0;
}
uint64_t ni_k2_orig(void *self,void *rec,NiOrig orig) {
    uint8_t copy[64]; int st=mercy(self,rec,copy);
    if (!st) return ni2_k2_orig(self,rec,orig);
    uint64_t v=orig(self,copy);
    static volatile LONG seenMercy;
    LONG bit=1L<<(st*2+((v&255)!=0));
    if (!(seenMercy&bit) && !(InterlockedOr(&seenMercy,bit)&bit) && g_env1.log){
        char msg[100];snprintf(msg,sizeof msg,"NI27 K2 sid=7854 stance=%d condition_ok=%d",st,(v&255)!=0);
        g_env1.log(msg);
    }
    return v;
}
