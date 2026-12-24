/* Local predicate copies only. Action ownership, K2 routing, TLS and K3 stay
 * in the v1.0.2 code. NI2 also adapts one native stance predicate in K2. */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <windows.h>
#include "k23_glue.h"
#define hook1_decide ni_baseline_decide
#include "hook1.c"
#undef hook1_decide

enum { NI_HOLD, NI_UP };
typedef struct {
    uint16_t skill, start, slot;
    uint8_t group, kind, signature[55];
} NiRule;
#include "rules.inc"
#define NR (sizeof(rules)/sizeof(*rules))
#define NI_LOCAL 0x1E661D0u
#define NI_PAD   0x1560030u
#define NI_CIRCLE 3
#define NI_GUARD  5
#ifdef NI2
#define NI_TAG "NI27"
#else
#define NI_TAG "NI1"
#endif

static uint16_t read16(const void *p, size_t offset) {
    uint16_t v; memcpy(&v, (const uint8_t*)p+offset, sizeof v); return v;
}
static uint32_t read32(const void *p, size_t offset) {
    uint32_t v; memcpy(&v, (const uint8_t*)p+offset, sizeof v); return v;
}
static const uint8_t *ptr_at(const void *p, size_t offset) {
    const uint8_t *v; memcpy(&v, (const uint8_t*)p+offset, sizeof v); return v;
}
static int from_extra(const uint8_t *entry) {
    if (!entry || (entry[10]!=0 && entry[10]!=2) || read32(entry,11)!=0x01030005u) return 0;
    for (unsigned i=0;i<5;i++) if (read16(entry,i*2)==HOOK2_MARKER_LB_B) return 1;
    return 0;
}

/* A high-frequency predicate can be checked repeatedly. Report only new
 * combinations of rule, observed pad state and actual K1 result. */
static volatile LONG seen[NR], rejected[NR];
static void note(int k, int status, unsigned held, unsigned continuous, unsigned passed) {
    unsigned bit = status ? status : ((held&8u)>>3) | ((held&32u)>>4) |
                    ((continuous&8u)>>1) | ((continuous&32u)>>2) | (passed<<4);
    volatile LONG *word = status ? rejected+k : seen+k;
    unsigned mask = 1u<<bit;
    if (((unsigned)*word & mask) || ((unsigned)InterlockedOr(word,(LONG)mask) & mask)) return;
    char msg[192];
    const NiRule *r=rules+k;
    if (status)
        snprintf(msg,sizeof msg,NI_TAG " passthrough sid=%04X edge=%u check=%d",
                 r->skill,r->slot,status);
    else
        snprintf(msg,sizeof msg,NI_TAG " K1 sid=%04X src=%04X dst=%04X edge=%u held=%02X continuous=%02X input_ok=%u",
                 r->skill,r->start,read16(r->signature,20),r->slot,held&40u,continuous&40u,passed);
    if (g_env1.log) g_env1.log(msg);
}

/* +58 is the committed action object; +A0 is its transition record.
 * Never infer source from equipped skill, raw controller state or a K2 pass. */
static int attempt(uintptr_t base, const uint8_t *self, const uint8_t *rec, uint8_t *dst, int k) {
    const NiRule *rule=rules+k;
    const uint8_t *entry=ptr_at(self,0xA0);
    if (!from_extra(entry)) return 1;
    if (read32(entry,44)!=rule->skill || read16(entry,20)!=rule->start) return 2;
    const uint8_t *act=ptr_at(self,0x58);
    if (!act || read32(act,0)!=rule->start) return 3;
    const uint8_t *node=ptr_at(act,0x20);
    if (!node || read32(node,0xA0)!=rule->skill) return 4;
    const uint8_t *owner=ptr_at((const void*)base,NI_LOCAL);
    if (!owner || owner!=ptr_at(self,0x50)) return 5;
    const uint8_t *chain=ptr_at(owner,0x260);
    if (!chain || ptr_at(chain,0)!=owner || ptr_at(chain,8)!=self) return 6;
    const uint8_t *pad=ptr_at(self,0x10);
    if (!pad || ptr_at(chain,0x18)!=pad || (uintptr_t)ptr_at(pad,0)!=base+NI_PAD ||
        ptr_at(pad,0x18)!=owner || read32(pad,0x180)>=4) return 7;
    const uint32_t held=read32(pad,0x58), continuous=read32(pad,0x70);
    /* The 55-byte fingerprint includes the source group, Q, conditions,
     * timing windows, combo flags and priority. +55..63 are K1-private. */
    if (memcmp(rec,rule->signature,55)!=0) return 8;
    memcpy(dst,rec,55);
    const unsigned off=11u+2u*rule->group;
    if (rule->kind==NI_UP) {
        /* Native trigger 03 means "not held". Evaluate guard when circle
         * is down, otherwise circle; this gives !circle || !guard. */
        dst[off]=(held & (1u<<NI_CIRCLE)) ? NI_GUARD : NI_CIRCLE;
    } else {
        dst[off]=NI_CIRCLE;
#ifdef NI2
        /* The stock 31EB chord includes stick direction. On L1+O, group 1
         * instead checks uninterrupted guard. Group 0 still owns native Q. */
        if (rule->slot==5555 && rule->skill==0x31EB && read16(rec,13)==0x041F) {
            dst[13]=NI_GUARD; dst[14]=6;
        } else
#endif
        /* Preserve an existing guard snapshot. For single-button holds,
         * add the original guard-continuity check in an unused group. */
        if (read16(rec,11)!=0x0605 && read16(rec,13)!=0x0605) {
            unsigned free_group=(rec[13]>63) ? 13 : 50;
            dst[free_group]=NI_GUARD;
            dst[free_group+1]=6;
            if (free_group==50) dst[52]=dst[53]=0;
            else dst[18]=dst[19]=0;
        }
    }
    dst[55]=(uint8_t)k; dst[56]=(uint8_t)held; dst[57]=(uint8_t)continuous;
    memset(dst+58,0,6);
    return 0;
}

#ifdef NI2
/* Native K2 is invoked with the original record, independently of K1. Only
 * this held continuation is tied to stance 0 despite a three-stance entry.
 * Verify the actor and the original signature again. Never carry K1 state. */
static int copy_stance_predicate(const uint8_t *self,const uint8_t *rec,
                                 uint8_t copy[64],unsigned *stance) {
    if (!self || !rec || !g_env1.game_base || g_env1.act_read) return 0;
    __try {
        if (read16(rec,0)!=0x50 || read16(rec,20)!=0x0DC0 ||
            read32(rec,44)!=0xffffffffu || (uintptr_t)ptr_at(self,0)!=g_env1.actor_vtbl) return 0;
        int k=first_rule(0x0DC0);
        if (k<0 || rules[k].skill!=0x8A99 || rules[k].slot!=5417) return 0;
        unsigned current=read32(self,0x340);
        if (current!=1 && current!=2) return 0; /* upper and invalid states pass through */
        uint8_t scratch[64];
        if (attempt(g_env1.game_base,self,rec,scratch,k)!=0) return 0;
        memcpy(copy,rec,64);
        copy[0]=copy[1]=0xff;
        *stance=current;
        return 1;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

typedef uint64_t (__fastcall *NiOrig)(void*,void*);
static uint64_t ni2_k2_orig(void *self,void *rec,NiOrig orig) {
    unsigned stance=0;
    uint8_t copy[64];
    if (!copy_stance_predicate(self,rec,copy,&stance)) return orig(self,rec);
    uint64_t raw=orig(self,copy);
    unsigned ok=(raw&255u)!=0;
    static volatile LONG logged;
    LONG bit=1L<<(stance*2+ok);
    if (!(logged&bit) && !(InterlockedOr(&logged,bit)&bit) && g_env1.log) {
        char msg[128];
        snprintf(msg,sizeof msg,"NI9 K2 sid=8A99 edge=5417 stance=%u condition_ok=%u",stance,ok);
        g_env1.log(msg);
    }
    return raw;
}
#endif

static void* __fastcall ni2_decide(void* self, void* record, uint8_t* copy64) {
    void *base_result=ni_baseline_decide(self,record,copy64);
    if (base_result!=record || !record || !self || !copy64 || !g_env1.game_base ||
        g_env1.act_read || *(uintptr_t*)self!=g_env1.actor_vtbl) return base_result;
    unsigned target=read16(record,20);
    int first=first_rule(target);
    if (first<0 || read32(record,44)!=0xffffffffu) return base_result;
    for (int k=first;k<(int)NR && read16(rules[k].signature,20)==target;k++) {
        if (read16(record,32)!=read16(rules[k].signature,32) ||
            ((uint8_t*)record)[10]!=rules[k].signature[10]) continue;
        int reason;
        __try { reason=attempt(g_env1.game_base,self,record,copy64,k); }
        __except(EXCEPTION_EXECUTE_HANDLER) { reason=9; }
        if (!reason) return copy64;
        if (reason!=2) note(k,reason,0,0,0);
    }
    return base_result;
}

/* Called by the K1 shell only for a copied predicate, after game evaluation.
 * Return the complete original RAX; no forced success or state changes. */
static uint64_t __fastcall ni2_after(const uint8_t *copy, uint64_t raw) {
    unsigned k=copy[55];
    if (k<NR && read16(copy,20)==read16(rules[k].signature,20) &&
        read32(copy,44)==0xffffffffu)
        note((int)k,0,copy[56],copy[57],(raw&255u)!=0);
    return raw;
}
