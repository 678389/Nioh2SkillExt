/* Nioh2PoolFix Guard 1. Keep NI29 sizes. Intercept only the construction
   call, not three scattered immediates. Supply one complete private config. */
#include "transaction.h"
#define LOG_NAME L"Nioh2PoolFix_G1.log"
#define GUARD_ID L"Pool"
#define CREATE_RVA 0x55860u
#define ROOT_RVA 0x3328160u
typedef struct { U64 size,cap; U32 power,reserved; } Spec;
typedef struct {
    U8 prefix[0x48];
    Spec rows[32];
    U32 count;
    U8 flags[4];
} Config;
typedef struct { U64 backing,size,cap,alignment,head,used; } Descriptor;
typedef struct { U64 table,flags,lower; U32 count,pad; U64 array; } Tag;
typedef char check_config[sizeof(Config)==0x350 && offsetof(Config,count)==0x348 ? 1:-1];
typedef char check_desc[sizeof(Descriptor)==0x30 && offsetof(Tag,array)==0x20 ? 1:-1];
typedef U8 (*Constructor)(U64,Config*);
static const Spec vanilla[8]={
    {8,18000,2,0},{24,5000,2,0},{32,40000,2,0},{40,30000,4,0},
    {56,56000,4,0},{72,4000,4,0},{104,1000,4,0},{136,1000,4,0}
};
static Counter constructions,overrides,bad_inputs,ctor_fail;
static U64 samples,invalid_samples,high[8],empty[8],last_state;
static int before_init(void) {
    U64 table;
    return copy_at(image+TAG_RVA,&table,8) && !table;
}
static int original_config(const Config *c) {
    if(c->count!=8) return 0;
    for(U32 i=0;i<8;++i) {
        const Spec *r=&c->rows[i];
        if(r->size!=vanilla[i].size || r->cap!=vanilla[i].cap ||
           r->power!=vanilla[i].power) return 0;
    }
    return 1;
}
static U8 build_pools(U64 root,Config *source) {
    Constructor build=(Constructor)(image+CREATE_RVA);
    if(!on() || InterlockedCompareExchange(&site_drift,0,0)) return build(root,source);
    InterlockedIncrement64(&constructions);
    Config local;
    Config *input=source;
    if(root==image+ROOT_RVA && source && original_config(source)) {
        memcpy(&local,source,sizeof(local));
        local.rows[6].cap=8000;
        local.rows[7].cap=8000;
        local.rows[7].size=0x1e8;
        input=&local;
        InterlockedIncrement64(&overrides);
    } else InterlockedIncrement64(&bad_inputs);
    U8 rc=build(root,input);
    if(!rc) InterlockedIncrement64(&ctor_fail);
    return rc;
}
static const U32 calls[]={0x6902c4u};
static const Region regions[]={
    {0x690140,0x18e,0x417b6bc2},{CREATE_RVA,0x200,0x5e6b6ba4}
};
static const Plan plan={calls,COUNT(calls),CREATE_RVA,regions,COUNT(regions),
                         (void(*)(void))build_pools,before_init};

/* The tag object is inline. A vtable or a count alone does not prove success.
   Never walk a live free list. Read each descriptor twice if inconsistent. */
static int snapshot(Descriptor out[8]) {
    Tag t; U64 pointers[8];
    if(!copy_at(image+TAG_RVA,&t,sizeof(t)) || t.table!=image+TAG_TABLE ||
       t.count!=8 || !copy_at(t.array,pointers,sizeof(pointers))) return 0;
    int match=1;
    for(U32 i=0;i<8;++i) {
        Descriptor *d=out+i;
        for(U32 retry=0;retry<3;++retry) {
            if(!copy_at(pointers[i],d,sizeof(*d)) || !d->backing || !d->cap ||
               !d->size || d->alignment!=(1ULL<<vanilla[i].power)) return 0;
            if(d->used<=d->cap && (!!d->head)==(d->used<d->cap)) break;
            if(retry==2) return 0;
        }
        if(d->cap!=(i>=6 ? 8000 : vanilla[i].cap) ||
           d->size!=(i==7 ? 488 : vanilla[i].size)) match=0;
    }
    if(ptr_at(image+TAG_RVA+0x20)!=t.array) return 0;
    return match ? 2 : 1;
}
static __declspec(noinline) void report(int due) {
    Line l; Descriptor d[8];
    U64 state=snapshot(d);
    int change=state!=last_state;
    if(state) {
        ++samples;
        for(U32 i=0;i<8;++i) {
            if(d[i].used>high[i]) high[i]=d[i].used;
            if(!d[i].head && ++empty[i]==1) change=1;
        }
    } else ++invalid_samples;
    last_state=state;
    if(!due && !change) return;
    begin_line(&l,"pool");
    field(&l,"calls",value(&constructions)); field(&l,"adjusted",value(&overrides));
    field(&l,"bad_input",value(&bad_inputs)); field(&l,"ctor_fail",value(&ctor_fail));
    field(&l,"observed",state); field(&l,"samples",samples); field(&l,"unreadable_or_not_ready",invalid_samples);
    field(&l,"io_errors",value(&io_errors));
    for(U32 i=0;i<8;++i) {
        char label[]="p0"; label[1]=(char)('0'+i);
        add(&l," "); add(&l,label);
        if(state) {
            field(&l,"size",d[i].size); field(&l,"cap",d[i].cap);
            field(&l,"used",d[i].used); field(&l,"has_free",!!d[i].head);
        }
        field(&l,"sampled_max",high[i]); field(&l,"full_samples",empty[i]);
    }
    emit(&l);
}
#include "worker.h"
