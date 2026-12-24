#define MB (1ULL<<20)
#define TAG_VALUE 0x12345abcULL
static Instance arena[15];
static U64 spaces[15],largest[15],fake_buckets[15][16];
static Counter cursor[15],gave[15],took[15],probes[15];
static U32 force_failure;
static U64 l0;
static int id_of(U64 l) {
    CHECK(l==l0 || l==l0+13*128 || l==l0+14*128);
    return (int)((l-l0)/128);
}
static U64 fake_getter(void) { return l0; }
static U64 fake_max(U64 l) {
    int i=id_of(l); InterlockedIncrement64(probes+i); return largest[i];
}
static U64 fake_alloc(U64 l,U64 n,U64 tag) {
    int i=id_of(l);
    CHECK(tag==TAG_VALUE);
    if(force_failure&(1u<<i)) return 0;
    U64 aligned=n ? (n+15)&~15ULL : 16;
    U64 offset=(U64)InterlockedAdd64(cursor+i,(LONG64)(aligned+32))-aligned-32;
    U64 p=arena[i].first+offset+32;
    CHECK(p+aligned<=spaces[i]+4*MB);
    *(LONG64*)(p-24)=-(LONG64)aligned;
    *(U64*)(p-16)=l;
    InterlockedIncrement64(gave+i);
    return p;
}
static void fake_free(U64 l,U64 p) {
    int i=id_of(l);
    CHECK(p>=arena[i].first+32 && p<arena[i].limit);
    CHECK(*(U64*)(p-16)==l && *(LONG64*)(p-24)<0);
    *(LONG64*)(p-24)=-*(LONG64*)(p-24);
    InterlockedIncrement64(took+i);
}
static U64 via(U32 site) { return ((GetFn)(image+calls[site]-4))(); }
static U64 ask(U32 site,U64 n) {
    U64 v=via(site);
    return ((AllocFn)virtual_slot(v,5))(v,n,TAG_VALUE);
}
static void give(U32 site,U64 p) {
    U64 v=via(9+site);
    ((FreeFn)virtual_slot(v,11))(v,p);
}
static void fresh(void) {
    memset(&stats,0,sizeof(stats)); route=0; site_drift=0;
    memset(&chosen,0,sizeof(chosen)); memset(&original,0,sizeof(original));
    force_failure=0;
    for(U32 j=0;j<3;++j) {
        U32 i=j ? j+12 : 0;
        Instance *a=arena+i;
        cursor[i]=gave[i]=took[i]=probes[i]=0;
        largest[i]=36*MB;
        a->ltable=image+L_TABLE; a->xtable=image+X_TABLE; a->ttable=image+T_TABLE;
        a->gran=16; a->span=40*MB-128; a->header=32;
        a->arena=a->buckets=spaces[i]; a->first=a->arena+128;
        a->limit=a->first+a->span; a->shift=4; a->nbuck=16;
        a->cur=15; a->peak=0; a->used=0; a->lock=(U64)fake_buckets[i]; a->id=i+10;
    }
}
static DWORD WINAPI concurrent(LPVOID arg) {
    U32 j=(U32)(U64)arg;
    static const U32 frees[9]={2,3,4,5,6,7,8,1,0};
    for(U32 k=0;k<2000;++k) {
        U32 i=(k+j)%9;
        U64 p=ask(i,(k%12)*8);
        CHECK(p);
        give(frees[i],p);
    }
    return 0;
}
static void cases(void) {
    l0=(U64)arena;
    *(U64*)(image+L1_RVA)=l0-0x550;
    for(U32 j=0;j<3;++j) {
        U32 i=j ? j+12 : 0;
        spaces[i]=(U64)VirtualAlloc(NULL,40*MB,MEM_RESERVE,PAGE_READWRITE);
        CHECK(spaces[i] && VirtualAlloc((void*)spaces[i],4*MB,MEM_COMMIT,PAGE_READWRITE));
    }
    U32 table[3]={L_TABLE,X_TABLE,T_TABLE};
    U32 slots[3]={1,5,11};
    const U32 functions[3][3]={
        {0x13f2d90,0x13ed250,0x13eff60},{0x2e9370,0x2e94b0,0x2e9740},
        {0x2e6b20,0x2e6c00,0x2e73d0}
    };
    for(U32 i=0;i<3;++i) for(U32 j=0;j<3;++j)
        *(U64*)(image+table[i]+8*slots[j])=image+functions[i][j];
    lab_jump(GETTER,(U64)fake_getter);
    lab_jump(functions[0][0],(U64)fake_max);
    lab_jump(functions[0][1],(U64)fake_alloc);
    lab_jump(functions[0][2],(U64)fake_free);
    fresh(); CHECK(tables_ok());
    enabled=0;
    for(U32 k=0;k<18;++k) CHECK(via(k)==l0);
    U64 old=ask(0,48); CHECK(old && !stats.gets && gave[0]==1);
    enabled=1;
    CHECK(view_getter()==l0);
    static const U32 order[9]={8,7,0,1,2,3,4,5,6};
    static const U32 sizes[9]={176,128,64,32,160,0,96,16904,8};
    U64 blocks[9],total=0;
    for(U32 i=0;i<9;++i) {
        blocks[i]=ask(i,sizes[i]); total+=sizes[i];
        CHECK(blocks[i] && stats.alloc[i]==1 && contains(&chosen,blocks[i]));
    }
    CHECK(stats.gets==9 && route==14 && stats.routed==9 && stats.live_peak==9 &&
          stats.largest==16904 && stats.b8_max==16904 && stats.b8_16904==1 &&
          value(&stats.requested)==total && value(&stats.bytes_peak)>total);
    give(2,old); CHECK(took[0]==1 && stats.native_free==1);
    for(U32 i=0;i<9;++i) {
        give(i,blocks[order[i]]);
        CHECK(stats.freed[order[i]]==(order[i]==0 ? 2:1));
    }
    CHECK(stats.gets==19 && stats.returned==9 && probes[14]==1 && !probes[13] &&
          !stats.live && !stats.live_bytes && !stats.refused);
    report(1);
    fresh(); largest[14]=MIN_BLOCK; U64 p=ask(0,16); CHECK(route==14); give(2,p);
    fresh(); largest[14]=MIN_BLOCK-1; largest[13]=MIN_BLOCK;
    p=ask(0,16); CHECK(route==13 && probes[14]==1 && probes[13]==1); give(2,p);
    largest[14]=38*MB; largest[13]=0;
    p=ask(1,128); CHECK(route==13 && gave[13]==2 && probes[13]==1); give(3,p);
    fresh(); largest[14]=MIN_BLOCK-1; largest[13]=MIN_BLOCK-1;
    p=ask(0,48); CHECK(route==2 && gave[0]==1); give(2,p); CHECK(took[0]==1);
    fresh(); arena[14].limit--; p=ask(1,80); CHECK(route==13 && !probes[14]); give(3,p);
    fresh(); arena[14].id=10; arena[13].lock=0;
    p=ask(3,1); CHECK(route==2 && !probes[14] && !probes[13]); give(5,p);
    fresh(); arena[14]=arena[0]; arena[14].id=24;
    p=ask(0,8); CHECK(route==13 && !probes[14]); give(2,p);
    fresh(); arena[14].buckets=1; arena[13].cur=16;
    p=ask(0,8); CHECK(route==2); give(2,p);
    fresh(); arena[0].header=0; p=ask(4,56); CHECK(route==2); give(6,p);
    fresh(); force_failure=1u<<14;
    p=ask(0,56); CHECK(p && route==14 && stats.retries==1 && stats.native==1);
    give(2,p); CHECK(stats.native_free==1 && took[0]==1 && !took[14]);
    force_failure|=1; CHECK(!ask(0,24) && stats.retries==2 && stats.nulls==1);
    fresh(); p=ask(6,44); site_drift=1;
    U64 after=ask(6,24); CHECK(gave[0]==1 && gave[14]==1); give(8,p); give(8,after);
    CHECK(took[0]==1 && took[14]==1 && !stats.refused);
    fresh(); p=ask(2,16); give(4,p+1); give(4,~0ULL);
    CHECK(stats.refused==2 && !took[14]); give(4,p); give(4,p);
    CHECK(took[14]==1 && stats.refused==3 && stats.bad_header==1);
    fresh(); p=ask(2,16); arena[14].id=0;
    give(4,p); CHECK(stats.refused==1 && !took[0] && !took[14]);
    fresh(); break_at=100; break_index=0; p=ask(2,56); give(4,p);
    CHECK(stats.bad_header==1 && !stats.live && !stats.live_bytes && took[14]==1);
    report(1);
    fresh(); route=1;
    p=ask(3,16); CHECK(gave[0]==1);
    route=0; after=ask(3,16); CHECK(route==14);
    give(5,p); give(5,after); CHECK(took[0]==1 && took[14]==1);
    /* Deterministic synthetic size classes, mixed ownership and failed retry. */
    fresh();
    largest[14]=MIN_BLOCK-1;
    p=ask(0,24); CHECK(p && route==13);
    force_failure=1u<<13;
    after=ask(1,96); CHECK(after && stats.native==1 && stats.retries==1);
    site_drift=1;
    U64 third=ask(2,8); CHECK(third && stats.native==2);
    give(3,after); give(2,p); give(4,third);
    CHECK(took[13]==1 && took[0]==2 && !took[14] && !stats.live && !stats.refused);
    fresh();
    U64 requested=0;
    for(U32 k=0;k<512;++k) {
        for(U32 j=0;j<9;++j) {
            U32 bytes=(k*137+j*31)%65000;
            requested+=bytes;
            blocks[j]=ask(j,bytes);
            CHECK(blocks[j]);
        }
        for(U32 j=0;j<9;++j) give(j,blocks[order[j]]);
        CHECK(!stats.live && !stats.live_bytes && !stats.refused && !stats.bad_header);
        cursor[14]=0;
    }
    CHECK(value(&stats.requested)==requested && stats.routed==4608 && stats.returned==4608);
    puts("Synthetic Lex: 512 batches, 4608 pairs");
    fresh();
    HANDLE threads[8];
    for(U32 j=0;j<8;++j) {
        threads[j]=CreateThread(NULL,0,concurrent,(void*)(U64)j,0,NULL);
        CHECK(threads[j]);
    }
    CHECK(WaitForMultipleObjects(8,threads,TRUE,30000)==WAIT_OBJECT_0);
    for(U32 j=0;j<8;++j) CloseHandle(threads[j]);
    CHECK(route==14 && probes[14]==1 && !stats.live && !stats.live_bytes &&
          stats.gets==32000 && gave[14]+gave[0]==16000 &&
          took[14]==gave[14] && took[0]==gave[0] && !stats.refused && !stats.bad_header);
    for(U32 j=0;j<9;++j) CHECK(stats.alloc[j]==stats.freed[j] && stats.alloc[j]>0);
    report(1);
    for(U32 j=0;j<15;++j) if(spaces[j]) CHECK(VirtualFree((void*)spaces[j],0,MEM_RELEASE));
}
