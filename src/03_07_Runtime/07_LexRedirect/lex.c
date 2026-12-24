/* NI29 LexRedirect Guard 1. No game object, vtable, manager getter or global
   allocator is replaced. Only the verified 18 getter callers receive these
   temporary views, used immediately for slot 5 or 11 and never retained. */
#include "transaction.h"
#define LOG_NAME L"Nioh2LexRedirect_G1.log"
#define GUARD_ID L"Lex"
#define GETTER 0x1406780u
#define MIN_BLOCK (32ULL*1024*1024)
#define L_TABLE 0x18f88f8u
#define X_TABLE 0x1b2b1e0u
#define T_TABLE 0x1b2ac78u
typedef U64 (*GetFn)(void);
typedef U64 (*MaxFn)(U64);
typedef U64 (*AllocFn)(U64,U64,U64);
typedef void (*FreeFn)(U64,U64);
typedef struct {
    U64 ltable,xtable,ttable,gran,span,header,arena,first,limit,buckets;
    U32 shift,nbuck,cur,pad;
    U64 peak,used,lock;
    U32 flags,id;
} Instance;
typedef char layout_check[sizeof(Instance)==0x80 && offsetof(Instance,used)==0x68 &&
                          offsetof(Instance,id)==0x7c ? 1:-1];
typedef struct { U64 l; Instance desc; } Owner;
typedef struct { U64 spare[5]; AllocFn allocate; U64 gap[5]; FreeFn release; } Slots;
typedef struct { const Slots *table; U32 field; } View;
typedef char slots_check[offsetof(Slots,allocate)==0x28 && offsetof(Slots,release)==0x58 ? 1:-1];
static const U32 calls[]={
    0x859226,0x85925c,0x859296,0x8592d1,0x859309,0x859348,0x859382,0x8593d6,0x859405,
    0x8516c1,0x8516e8,0x85170c,0x85172d,0x85174e,0x85176f,0x851790,0x8517b1,0x8517d2
};
static const U8 pair_index[]={0,1,2,3,4,5,6,7,8,8,7,0,1,2,3,4,5,6};
static const Region regions[]={
    {0x859160,0x2dc,0xef4cf608},{0x851690,0x171,0x09bdd3d8},{GETTER,14,0x870024c3},
    {0x2e9370,0x45,0x90432b68},{0x2e6b20,0x4b,0x7efd17a9},
    {0x13f2d90,0xc,0x75c278c8},{0x13ed250,0xc,0x95c2ab28},{0x13eff60,0xc,0xa5c2c458},
    {0x2e94b0,0x5b,0x5b2dcd7c},{0x2e9740,0x45,0xf2b1206a},
    {0x2e6c00,0x1e4,0x74aa12c9},{0x2e73d0,0x19e,0x373df1fb}
};

/* Values are monotonic per event except live counts. Reads are individual
   atomic snapshots, not a stop-the-world balance sheet. */
static struct {
    Counter gets,alloc[9],freed[9],requested,largest,b8_max,b8_16904;
    Counter routed,returned,native,native_free,retries,nulls,refused,drift;
    Counter live,live_peak,live_bytes,bytes_peak,bad_header,invalid[2],largest_free[2];
} stats;
static Owner original,chosen;
/* 0 pending, 1 one caller is selecting, 2 native, 13/14 fixed destination. */
static volatile LONG route;
static LONG current_route(void) { return InterlockedCompareExchange(&route,0,0); }
static U64 original_get(void) { return ((GetFn)(image+GETTER))(); }
static U64 virtual_slot(U64 object,U32 slot) {
    return ((const U64*)*(const U64*)object)[slot];
}
static int tables_ok(void) {
    const U32 tables[3]={L_TABLE,X_TABLE,T_TABLE};
    const U32 indices[3]={1,5,11};
    const U32 functions[3][3]={
        {0x13f2d90,0x13ed250,0x13eff60},{0x2e9370,0x2e94b0,0x2e9740},
        {0x2e6b20,0x2e6c00,0x2e73d0}
    };
    for(U32 i=0;i<3;++i) for(U32 j=0;j<3;++j) {
        if(ptr_at(image+tables[i]+indices[j]*8)!=image+functions[i][j]) return 0;
    }
    return 1;
}
static int inspect(U64 l0,U32 relative,Owner *out) {
    U64 l=l0+relative*0x80ULL;
    Instance *d=&out->desc;
    out->l=l;
    if(!l0 || l<l0 || !copy_at(l,d,sizeof(*d))) return 0;
    if(d->ltable!=image+L_TABLE || d->xtable!=image+X_TABLE ||
       d->ttable!=image+T_TABLE || d->id!=relative+10 ||
       d->gran!=16 || d->header!=32 || d->shift!=4 || d->nbuck!=16 ||
       !d->lock || !d->arena || d->buckets!=d->arena ||
       d->first<d->arena || d->first-d->arena<128 || d->first-d->arena>143 ||
       d->limit<=d->first || d->limit-d->first!=d->span ||
       d->span<48 || d->used>d->span || d->peak>d->span ||
       (d->first&15) || (d->limit&15)) return 0;
    return 1;
}
static int stable(U64 l0,U32 idx,const Owner *was) {
    Owner now;
    return inspect(l0,idx,&now) && now.l==was->l &&
        now.desc.first==was->desc.first && now.desc.limit==was->desc.limit &&
        now.desc.lock==was->desc.lock;
}
static int contains(const Owner *o,U64 p) {
    return p>=o->desc.first+32 && p<o->desc.limit && !(p&15);
}
static int disjoint(const Owner *a,const Owner *b) {
    return a->desc.limit<=b->desc.arena || b->desc.limit<=a->desc.arena;
}
/* Query the engine's locked largest-free-block method only in the synchronous
   allocation path. Never walk the lists, acquire game locks or call slots from
   the monitor. Waiting callers continue using the native instance. */
static LONG select_owner(U64 l0) {
    LONG selected=InterlockedCompareExchange(&route,1,0);
    if(selected) return selected;
    selected=2;
    if(tables_ok() && inspect(l0,0,&original)) {
        for(U32 i=0;i<2;++i) {
            U32 idx=14-i;
            Owner c; U8 lock_probe[0x38]; U64 buckets[16];
            if(!inspect(l0,idx,&c) || c.desc.cur>=16 || !disjoint(&original,&c) ||
               !copy_at(c.desc.lock,lock_probe,sizeof(lock_probe)) ||
               !copy_at(c.desc.buckets,buckets,sizeof(buckets)) ||
               !stable(l0,idx,&c)) {
                InterlockedIncrement64(&stats.invalid[i]); continue;
            }
            U64 biggest=((MaxFn)virtual_slot(c.l,1))(c.l);
            InterlockedExchange64(&stats.largest_free[i],(LONG64)biggest);
            if(biggest<MIN_BLOCK || biggest>c.desc.span-32 ||
               !stable(l0,idx,&c) || !stable(l0,0,&original)) continue;
            chosen=c;
            selected=(LONG)idx;
            break;
        }
    }
    InterlockedExchange(&route,selected);
    return selected;
}
static U64 payload(const Owner *o,U64 p) {
    LONG64 size;
#ifdef GUARD_TEST
    if(FAULT(100,0)) return 0;
#endif
    if(!contains(o,p) || !copy_at(p-24,&size,8) || size>=0 ||
       (U64)size==0x8000000000000000ULL) return 0;
    U64 len=(U64)(-size);
    return (len&15) || len>o->desc.limit-p ? 0 : len;
}
static void alert(const char *event,U32 idx,U64 bytes) {
    if(file==INVALID_HANDLE_VALUE) return;
    Line l; begin_line(&l,event);
    field(&l,"field_index",idx); field(&l,"bytes",bytes); field(&l,"route",(U32)current_route());
    emit(&l);
}
static U64 request(U64 view,U64 n,U64 tag) {
    U32 index=((const View*)view)->field;
    InterlockedIncrement64(&stats.alloc[index]);
    InterlockedAdd64(&stats.requested,(LONG64)n);
    maximum(&stats.largest,n);
    if(index==7) {
        maximum(&stats.b8_max,n);
        if(n==16904) InterlockedIncrement64(&stats.b8_16904);
    }
    U64 l0=original_get();
    LONG dest=InterlockedCompareExchange(&site_drift,0,0) ? 2 : select_owner(l0);
    if(dest>=13 && !InterlockedCompareExchange(&site_drift,0,0)) {
        if(stable(l0,(U32)dest,&chosen)) {
            U64 p=((AllocFn)virtual_slot(chosen.l,5))(chosen.l,n,tag);
            if(p) {
                U64 length=payload(&chosen,p);
                InterlockedIncrement64(&stats.routed);
                maximum(&stats.live_peak,(U64)InterlockedIncrement64(&stats.live));
                if(!length) InterlockedIncrement64(&stats.bad_header);
                else if(!value(&stats.bad_header))
                    maximum(&stats.bytes_peak,(U64)InterlockedAdd64(&stats.live_bytes,(LONG64)length));
                return p;
            }
            if(InterlockedIncrement64(&stats.retries)==1) alert("target_null",index,n);
        } else InterlockedIncrement64(&stats.drift);
    }
    /* No foreign heap. A failed target request gets one try on its original
       engine path. Free dispatch uses the returned block, never a global toggle. */
    InterlockedIncrement64(&stats.native);
    U64 p=((AllocFn)virtual_slot(l0,5))(l0,n,tag);
    if(!p && InterlockedIncrement64(&stats.nulls)==1) alert("allocation_null",index,n);
    return p;
}
static void release(U64 view,U64 p) {
    U32 index=((const View*)view)->field;
    InterlockedIncrement64(&stats.freed[index]);
    if(!p) return;
    U64 l0=original_get(); LONG dest=current_route();
    if(dest>=13) {
        if(contains(&chosen,p) && stable(l0,(U32)dest,&chosen)) {
            U64 length=payload(&chosen,p);
            if(length) {
                if(!value(&stats.bad_header)) InterlockedAdd64(&stats.live_bytes,-(LONG64)length);
                InterlockedDecrement64(&stats.live);
                ((FreeFn)virtual_slot(chosen.l,11))(chosen.l,p);
                InterlockedIncrement64(&stats.returned);
                return;
            }
            InterlockedIncrement64(&stats.bad_header);
        }
        if(!stable(l0,0,&original) || !contains(&original,p) || !payload(&original,p)) {
            /* Unknown owner or stale allocator: never feed the wrong free list.
               Refusal leaks this block; flag it as a failed trial. */
            if(InterlockedIncrement64(&stats.refused)==1) alert("refused_free",index,0);
            return;
        }
    }
    ((FreeFn)virtual_slot(l0,11))(l0,p);
    InterlockedIncrement64(&stats.native_free);
}
static const Slots adapters={{0},request,{0},release};
static const View views[]={
    {&adapters,0},{&adapters,1},{&adapters,2},{&adapters,3},{&adapters,4},
    {&adapters,5},{&adapters,6},{&adapters,7},{&adapters,8}
};
#pragma intrinsic(_ReturnAddress)
static __declspec(noinline) U64 view_getter(void) {
    U64 caller=(U64)_ReturnAddress();
    if(on()) {
        for(U32 i=0;i<COUNT(calls);++i) if(caller==image+calls[i]+5) {
            InterlockedIncrement64(&stats.gets);
            return (U64)&views[pair_index[i]];
        }
    }
    return original_get();
}
static int any_time(void) { return 1; }
static const Plan plan={calls,COUNT(calls),GETTER,regions,COUNT(regions),
                         (void(*)(void))view_getter,any_time};

static __declspec(noinline) void report(int due) {
    static U64 last_gets,last_fail;
    static LONG last_route;
    U64 gets=value(&stats.gets),fail=value(&stats.nulls)+value(&stats.refused)+value(&stats.retries);
    LONG dest=current_route();
    if(!due && !(gets && !last_gets) && fail==last_fail && dest==last_route) return;
    last_gets=gets; last_fail=fail; last_route=dest;
    Line l; begin_line(&l,"lex");
    field(&l,"route",(U32)dest); field(&l,"getter_calls",gets);
    field(&l,"max_block14",value(&stats.largest_free[0])); field(&l,"max_block13",value(&stats.largest_free[1]));
    field(&l,"invalid14",value(&stats.invalid[0])); field(&l,"invalid13",value(&stats.invalid[1]));
#define METRIC(name) field(&l,#name,value(&stats.name))
    METRIC(requested); METRIC(largest); METRIC(b8_max); METRIC(b8_16904);
    METRIC(routed); METRIC(returned); METRIC(native); METRIC(native_free);
    METRIC(retries); METRIC(nulls); METRIC(refused); METRIC(drift); METRIC(bad_header);
    METRIC(live); METRIC(live_peak);
    U64 bytes=value(&stats.live_bytes),peak=value(&stats.bytes_peak);
    if(!value(&stats.bad_header)) {
        field(&l,"live_bytes",bytes); field(&l,"bytes_peak",peak);
    } else field(&l,"bytes_invalid",1);
#undef METRIC
    field(&l,"io_errors",value(&io_errors));
    for(U32 i=0;i<9;++i) {
        char key[]="a0"; key[1]=(char)('0'+i);
        field(&l,key,value(&stats.alloc[i])); key[0]='f'; field(&l,key,value(&stats.freed[i]));
    }
    U64 g=ptr_at(image+L1_RVA);
    for(U32 i=0;i<3;++i) {
        Owner o; U32 id=i ? 12+i : 0;
        add(&l,i==0 ? " i0" : i==1 ? " i13" : " i14");
        if(g && g<0x7ffffffff000ULL && inspect(g+0x550,id,&o)) {
            field(&l,"span",o.desc.span); field(&l,"used",o.desc.used); field(&l,"peak",o.desc.peak);
        } else add(&l," unavailable");
    }
    emit(&l);
}
#include "worker.h"
