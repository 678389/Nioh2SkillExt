/* Each module rejects duplicate instances with a per-process named marker.
   Each site is E8 rel32. The relay is exactly k*16 MiB from the old target.
   Thus only the last byte changes, including on unaligned/cross-word sites. */
#pragma once
#include "base.h"

typedef struct { U32 rva,len,hash; } Region;
typedef struct {
    const U32 *sites;
    U32 count, target;
    const Region *regions;
    U32 region_count;
    void (*entry)(void);
    int (*early)(void);
} Plan;
enum Outcome {
    ACTIVE, DUPLICATE, CONFLICT, BAD_REGION, LATE, NO_RELAY, PROTECT_FAILED,
    WRITE_FAILED, VERIFY_FAILED, FLUSH_FAILED, RESTORE_FAILED, DIRTY,
    TIMEOUT, BUSY, BAD_HOST
};
static const char *const outcomes[]={
    "active","already_active","conflict","bad_region","late","no_relay",
    "protect_failed","write_failed","verify_failed","flush_failed",
    "restore_failed","rollback_incomplete","timeout","busy","bad_host"
};
typedef struct { U64 address; DWORD original; int open; } CodePage;
typedef struct {
    CodePage page[2];
    U32 pages,changed,failed_rva;
    U64 relay;
    int result,cause;
} Install;
static Install status;
static volatile LONG installing;
static volatile LONG site_drift;
#ifdef GUARD_TEST
static int fault(int kind,U32 index);
#define FAULT(k,n) fault((k),(n))
#else
#define FAULT(k,n) 0
#endif
static int call_matches(U32 rva,U64 target) {
    U8 b[5]; int rel;
    if(!copy_at(image+rva,b,5) || b[0]!=0xe8) return 0;
    memcpy(&rel,b+1,4);
    return (U64)((LONG64)(image+rva+5)+rel)==target;
}
static int all_calls(const Plan *p,U64 target) {
    for(U32 i=0;i<p->count;++i) {
        if(!call_matches(p->sites[i],target)) {
            status.failed_rva=p->sites[i];
            return 0;
        }
    }
    return 1;
}
/* Validate complete instruction windows, not just the E8 operands. Normalize
   only the high bytes written by this installation, after checking the calls. */
static __declspec(noinline) int valid_windows(const Plan *p,int patched) {
    U8 bytes[1024];
    for(U32 i=0;i<p->region_count;++i) {
        Region r=p->regions[i];
        if(!r.len || r.len>sizeof(bytes) || !copy_at(image+r.rva,bytes,r.len)) return 0;
        if(patched) for(U32 j=0;j<p->count;++j) {
            U32 s=p->sites[j];
            if(s>=r.rva && s+5<=r.rva+r.len)
                bytes[s+4-r.rva]=(U8)((p->target-s-5)>>24);
        }
        if(fingerprint(bytes,r.len)!=r.hash) {
            status.failed_rva=r.rva; return 0;
        }
    }
    return 1;
}
/* Sticky on live drift. Never repatch over another writer. */
static int intact(const Plan *p) {
    if(InterlockedCompareExchange(&site_drift,0,0)) return 0;
    if(all_calls(p,status.relay) && valid_windows(p,1)) return 1;
    InterlockedExchange(&site_drift,1);
    return 0;
}
static int ready(const Plan *p) {
    return all_calls(p,image+p->target) && valid_windows(p,0);
}
static U64 make_relay(const Plan *p) {
    U64 old=image+p->target,entry=(U64)p->entry;
    U8 code[14]={0xff,0x25,0,0,0,0},check[14];
    memcpy(code+6,&entry,8);
    if(FAULT(NO_RELAY,0)) return 0;
    for(int k=1;k<=120;++k) for(int sign=1;sign>=-1;sign-=2) {
        U64 r=(U64)((LONG64)old+sign*(LONG64)k*0x1000000);
        U64 base=r&~0xffffULL;
        if(r<0x10000 || r>=0x7fffffff0000ULL ||
           (r>=image && r<image+IMAGE_BYTES) || (r&0xffff)>0xfff0) continue;
        int fits=1;
        for(U32 i=0;i<p->count;++i) {
            LONG64 d=(LONG64)r-(LONG64)(image+p->sites[i]+5);
            if(d<(-2147483647LL-1) || d>2147483647LL) fits=0;
        }
        if(!fits) continue;
        void *mem=VirtualAlloc((void*)base,0x10000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        if(!mem) continue;
        DWORD old_page;
        if((U64)mem==base) {
            memcpy((void*)r,code,sizeof(code));
            if(VirtualProtect(mem,0x10000,PAGE_EXECUTE_READ,&old_page) &&
               FlushInstructionCache(GetCurrentProcess(),(void*)r,sizeof(code)) &&
               copy_at(r,check,sizeof(check)) && same_bytes(check,code,sizeof(code))) return r;
        }
        VirtualFree(mem,0,MEM_RELEASE);
        return 0;
    }
    return 0;
}
static int list_pages(const Plan *p) {
    for(U32 i=0;i<p->count;++i) {
        U64 a=image+p->sites[i]+4;
        U64 page=a&~4095ULL;
        U32 j;
        for(j=0;j<status.pages;++j) if(status.page[j].address==page) break;
        if(j==status.pages) {
            if(j>=COUNT(status.page)) return 0;
            status.page[status.pages++].address=page;
        }
    }
    return 1;
}
static int writable(CodePage *c,int retry) {
    DWORD prev;
    if(c->open) return 1;
    if(!VirtualProtect((void*)c->address,PAGE_SIZE_X64,PAGE_EXECUTE_READWRITE,&prev)) return 0;
    c->open=1;
    if(!retry) c->original=prev;
    return 1;
}
static int restore_pages(int undo) {
    (void)undo;
    int good=1;
    for(U32 i=0;i<status.pages;++i) {
        CodePage *c=&status.page[i]; DWORD ignored;
        if(!c->open) continue;
        if((!undo && FAULT(RESTORE_FAILED,i)) ||
            !VirtualProtect((void*)c->address,PAGE_SIZE_X64,c->original,&ignored)) good=0;
        else c->open=0;
    }
    return good;
}
static int flush_pages(void) {
    int good=1;
    for(U32 i=0;i<status.pages;++i)
        if(!FlushInstructionCache(GetCurrentProcess(),(void*)status.page[i].address,PAGE_SIZE_X64)) good=0;
    return good;
}
static int change_call(U32 site,U64 from,U64 to) {
    U64 next=image+site+5;
    U8 old=(U8)((U32)(from-next)>>24), now=(U8)((U32)(to-next)>>24);
    if(((from^to)&0xffffff) || !call_matches(site,from)) return 0;
    return (U8)_InterlockedCompareExchange8((volatile char*)(next-1),(char)now,(char)old)==old;
}
static int undo_plan(const Plan *p,int cause) {
    int good=1;
    status.cause=cause;
    /* No target allocations were possible. Published relays stay callable for
       stale instruction fetches, including after a verified rollback. */
    if(status.changed) {
        for(U32 j=0;j<status.pages;++j) if(!writable(&status.page[j],1)) good=0;
        for(U32 i=status.changed;i>0;--i) {
            U32 site=p->sites[i-1];
            for(U32 j=0;j<status.pages;++j) {
                CodePage *c=&status.page[j];
                if(c->address==((image+site+4)&~4095ULL) && c->open &&
                   !change_call(site,status.relay,image+p->target)) good=0;
            }
        }
        if(!flush_pages() || !all_calls(p,image+p->target) || !valid_windows(p,0)) good=0;
    } else if(status.relay) {
        VirtualFree((void*)(status.relay&~0xffffULL),0,MEM_RELEASE);
        status.relay=0;
    }
    if(!restore_pages(1)) good=0;
    return good ? cause : DIRTY;
}
static __declspec(noinline) int apply_plan(const Plan *p) {
    if(!p->count || p->count>MAX_CALLS || !all_calls(p,image+p->target)) return CONFLICT;
    if(!valid_windows(p,0)) return BAD_REGION;
    if(!p->early()) return LATE;
    if(!list_pages(p)) return PROTECT_FAILED;
    status.relay=make_relay(p);
    if(!status.relay) return NO_RELAY;
    for(U32 i=0;i<status.pages;++i) {
        if(FAULT(PROTECT_FAILED,i) || !writable(&status.page[i],0))
            return undo_plan(p,PROTECT_FAILED);
    }
    if(!ready(p)) return undo_plan(p,CONFLICT);
    if(!p->early()) return undo_plan(p,LATE);
    for(U32 i=0;i<p->count;++i) {
        U32 s=p->sites[i];
        if(FAULT(WRITE_FAILED,i) || !change_call(s,image+p->target,status.relay)) {
            status.failed_rva=s; return undo_plan(p,WRITE_FAILED);
        }
        ++status.changed;
        if(FAULT(VERIFY_FAILED,i) || !call_matches(s,status.relay)) {
            status.failed_rva=s; return undo_plan(p,VERIFY_FAILED);
        }
    }
    if(FAULT(FLUSH_FAILED,0) || !flush_pages()) return undo_plan(p,FLUSH_FAILED);
    if(!restore_pages(0)) return undo_plan(p,RESTORE_FAILED);
    if(!all_calls(p,status.relay) || !valid_windows(p,1)) return undo_plan(p,VERIFY_FAILED);
    if(!p->early()) return undo_plan(p,LATE);
    InterlockedExchange(&enabled,1);
    return ACTIVE;
}
/* A failed transaction is terminal for this loaded module. */
static int install_once(const Plan *p) {
    LONG seen=InterlockedCompareExchange(&installing,1,0);
    if(seen==1) return BUSY;
    if(seen==2) {
        if(!on()) return status.result;
        return all_calls(p,status.relay) && valid_windows(p,1) ? DUPLICATE : CONFLICT;
    }
    status.result=apply_plan(p);
    InterlockedExchange(&installing,2);
    return status.result;
}
