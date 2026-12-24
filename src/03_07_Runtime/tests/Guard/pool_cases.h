static Config received;
static U64 seen_root,seen_config;
static U8 answer=1;
static U8 fake_build(U64 root,Config *cfg) {
    seen_root=root; seen_config=(U64)cfg;
    memcpy(&received,cfg,sizeof(received));
    return answer;
}
static void cases(void) {
    lab_jump(CREATE_RVA,(U64)fake_build);
    Constructor invoke=(Constructor)(image+calls[0]-4);
    U64 root=image+ROOT_RVA;
    Config c,save,want;
    memset(&c,0x52,sizeof(c)); memcpy(c.rows,vanilla,sizeof(vanilla)); c.count=8;
    save=c; want=c; want.rows[6].cap=want.rows[7].cap=8000; want.rows[7].size=488;
    enabled=0; CHECK(invoke(root,&c)==1 && seen_config==(U64)&c && !value(&constructions));
    enabled=1; CHECK(invoke(root,&c)==1 && seen_root==root && seen_config!=(U64)&c);
    CHECK(!memcmp(&c,&save,sizeof(c)) && !memcmp(&received,&want,sizeof(want)));
    CHECK(value(&overrides)==1);
    CHECK(invoke(root+1,&c)==1 && seen_config==(U64)&c);
    for(U32 i=0;i<8;++i) for(U32 j=0;j<3;++j) {
        c=save;
        ((U8*)&c.rows[i])[j*8]^=1;
        CHECK(invoke(root,&c)==1 && seen_config==(U64)&c && !memcmp(&received,&c,sizeof(c)));
    }
    c=save; c.count=7;
    CHECK(invoke(root,&c)==1 && seen_config==(U64)&c && value(&bad_inputs)==26);
    c=save; answer=0;
    CHECK(invoke(root,&c)==0 && value(&ctor_fail)==1 && value(&overrides)==2);
    Descriptor desc[8],out[8]; U64 pointers[8];
    Tag *t=(Tag*)(image+TAG_RVA);
    CHECK(snapshot(out)==0);
    t->table=image+TAG_TABLE; t->count=8; t->array=1;
    CHECK(snapshot(out)==0);
    t->array=(U64)pointers;
    for(U32 i=0;i<8;++i) {
        const Spec *s=&want.rows[i]; Descriptor *d=desc+i;
        pointers[i]=(U64)d; d->backing=(U64)d; d->head=d->backing;
        d->size=s->size; d->cap=s->cap; d->alignment=1ULL<<s->power; d->used=0;
    }
    CHECK(snapshot(out)==2);
    desc[6].cap=1000; CHECK(snapshot(out)==1); desc[6].cap=8000;
    desc[7].size=136; CHECK(snapshot(out)==1); desc[7].size=488;
    desc[7].used=8001; CHECK(snapshot(out)==0);
    desc[7].used=8000; CHECK(snapshot(out)==0);
    desc[7].head=0; CHECK(snapshot(out)==2);
    desc[7].used=7999; CHECK(snapshot(out)==0);
    desc[7].head=1; desc[6].used=8000; desc[6].head=0;
    report(1); CHECK(high[6]==8000 && high[7]==7999 && empty[6]==1 && !empty[7]);
    desc[6].head=1; desc[6].used=3; report(1); CHECK(high[6]==8000 && samples==2);
    for(U32 i=0;i<8;++i) {
        U64 keep=pointers[i]; pointers[i]=~0ULL; CHECK(!snapshot(out)); pointers[i]=keep;
    }
    t->array=0; report(1); CHECK(invalid_samples==1);
}
