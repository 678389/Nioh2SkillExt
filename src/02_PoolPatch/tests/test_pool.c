/* Isolated unit test. Including the implementation lets this executable seed a
   fake live installation without patching a process or loading a game image.
   The release DLL is linked separately with the ordinary inpatch.obj. */
#include "inpatch.c"
#include <stdint.h>
#include "handler.h"
#include "wl_scope.h"
#include "pool_mode.h"

extern int TestFocus(void);
extern int Nioh2Pool_KernelScoped(const void*,int,unsigned,unsigned);
extern int Nioh2Pool_KernelPlain(const void*,int,unsigned,unsigned);

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; \
} } while (0)

static int test_rejected_retry(void) {
    unsigned char fake[128] = {0};
    InpPoolSlot saved[3];
    Nioh2InpU64 base=(Nioh2InpU64)(uintptr_t)fake;
    g_poolInstalled=3;
    g_poolCave=fake;
    g_poolCaveLen=sizeof fake;
    for (unsigned i=0;i<3;i++) {
        g_poolSlot[i].state=2;
        g_poolSlot[i].site=fake+i;
        g_poolSlot[i].entry=fake+16+i;
        g_poolSlot[i].origLen=g_InpSites[i].coverLen;
        memset(g_poolSlot[i].orig,0xa0+i,sizeof g_poolSlot[i].orig);
    }
    memcpy(saved,g_poolSlot,sizeof saved);
    for (unsigned i=0;i<7;i++) {
        Nioh2InpU64 k[3]={1,2,3};
        if(i<3) k[i]=0;
        int installed=i==6 ? Inp_PoolInstall(base,1) :
            Inp_PoolInstall9(i==3 ? 0 : base,i==4 ? NULL : k);
        CHECK(!installed && *Inp_PoolLastError());
        CHECK(Inp_PoolInstalledCount()==3 && Inp_PoolCavePtr()==fake);
        CHECK(Inp_PoolCaveLen()==sizeof fake && !memcmp(saved,g_poolSlot,sizeof saved));
    }
    /* No hooks or pages were allocated. Do not run the real uninstaller. */
    g_poolCave=NULL;
    g_poolCaveLen=g_poolInstalled=0;
    memset(g_poolSlot,0,sizeof g_poolSlot);
    puts("PASS rejected retries: 7, simulated live slots intact");
    return 0;
}

static int test_site_guards(void) {
    unsigned changes=0;
    for (int i=0;i<3;i++) {
        unsigned char bytes[NIOH2_INP_SIG_LEN];
        unsigned n=g_InpSites[i].coverLen;
        CHECK(n && n<=sizeof bytes);
        memcpy(bytes,g_InpExpect[i],sizeof bytes);
        CHECK(Inp_PoolGateCheck(bytes,n,i,NULL,0));
        CHECK(!Inp_PoolGateCheck(bytes,n-1,i,NULL,0));
        for (unsigned j=0;j<n;j++) {
            bytes[j]^=1;
            CHECK(!Inp_PoolGateCheck(bytes,n,i,NULL,0));
            bytes[j]^=1;
            ++changes;
        }
        bytes[0]=0xe9;
        CHECK(!Inp_PoolGateCheck(bytes,n,i,NULL,0));
    }
    CHECK(changes==23);
    puts("PASS site guards: 23 changes, 3 short ranges, 3 occupied sites");
    return 0;
}

static int test_shared_cave(void) {
    /* Linker symbols independently identify the bytes each stub uses. */
    static const struct {
        const unsigned char *entry, *kernel, *accept, *reject;
    } layout[] = {
        {&PoolStub0, &PoolSlotK0, &PoolSlotA0, &PoolSlotR0},
        {&PoolStub1, &PoolSlotK1, &PoolSlotA1, &PoolSlotR1},
        {&PoolStub2, &PoolSlotK2, &PoolSlotA2, &PoolSlotR2}
    };
    const Nioh2InpU64 kernels[] = {0x180000100ULL, 0x280000200ULL, 0x380000300ULL};
    const Nioh2InpU64 base = 0x140000000ULL;
    const Nioh2InpU64 caveAbs = base + g_InpSites[0].siteRva + 0x1000;
    const uintptr_t blobBase = (uintptr_t)&PoolBlobBase;
    const unsigned blobLen = Inp_PoolBlobLen();
    unsigned char cave[NIOH2_POOL_BLOB_MAX + 1], expected[sizeof cave];
    Nioh2PoolSitePlan plan;
    char why[96];

    CHECK(NIOH2_POOL_SITE_COUNT == sizeof layout / sizeof layout[0]);
    CHECK(NIOH2_POOL_SLOT_COUNT == 3 * NIOH2_POOL_SITE_COUNT);
    CHECK(blobLen == (uintptr_t)&PoolBlobEnd - blobBase);
    CHECK(blobLen >= sizeof kernels[0] && blobLen < sizeof cave);
    memset(cave, 0xa5, sizeof cave);
    memset(expected, 0xa5, sizeof expected);
    CHECK(!Inp_PoolBuildCave9(cave, blobLen - 1, base, kernels));
    CHECK(!memcmp(cave, expected, sizeof cave));
    CHECK(!Inp_PoolBuildCave9(cave, blobLen, base, NULL));
    CHECK(!memcmp(cave, expected, sizeof cave));
    CHECK(!Inp_PoolBuildCave9(NULL, blobLen, base, kernels));
    CHECK(Inp_PoolBuildCave9(cave, blobLen, base, kernels) == blobLen);

    memcpy(expected, &PoolBlobBase, blobLen);
    for (int i = 0; i < NIOH2_POOL_SITE_COUNT; ++i) {
        const Nioh2InpSiteInfo *site = &g_InpSites[i];
        const unsigned char *const slots[] = {layout[i].kernel, layout[i].accept, layout[i].reject};
        const Nioh2InpU64 values[] = {kernels[i], base + site->acceptRva, base + site->rejectRva};
        const uintptr_t entry = (uintptr_t)layout[i].entry - blobBase;
        int32_t relative;

        for (unsigned j = 0; j < sizeof values / sizeof values[0]; ++j) {
            const uintptr_t off = (uintptr_t)slots[j] - blobBase;
            CHECK(off <= blobLen - sizeof values[j]);
            CHECK(!memcmp(cave + off, &values[j], sizeof values[j]));
            memcpy(expected + off, &values[j], sizeof values[j]);
        }

        CHECK(Inp_PoolPlanSite(g_InpExpect[i], sizeof g_InpExpect[i], i,
                               base, caveAbs, &plan, why, sizeof why));
        CHECK(entry < blobLen && plan.entryOff == entry);
        CHECK(plan.site == base + site->siteRva && plan.detour == caveAbs + entry);
        CHECK(plan.e9[0] == NIOH2_POOL_E9_FIRST);
        memcpy(&relative, plan.e9 + 1, sizeof relative);
        CHECK((int64_t)plan.site + (int64_t)sizeof plan.e9 + relative == (int64_t)plan.detour);
    }
    CHECK(!memcmp(cave, expected, sizeof cave));
    CHECK(!Inp_PoolPlanSite(g_InpExpect[0], sizeof g_InpExpect[0], 0,
                           base, caveAbs + (1ULL << 32), &plan, why, sizeof why));
    CHECK(!strcmp(why, "rel32-out-of-range"));
    puts("PASS shared cave: nine slots, three entries, bounds and rel32 guards");
    return 0;
}

static int test_scope(void) {
    static const struct { const char *name; int mode, kernels; } modes[]={
        {"off",POOL_MODE_OFF,0}, {"list",POOL_MODE_LIST,0},
        {"Scope12",POOL_MODE_SCOPE12,110}, {"SCOPE",POOL_MODE_SCOPE,111}
    };
    uint32_t row[56]={0};
    CHECK(WL_INIT_COUNT==270 && WL_SCOPE_COUNT==270 && WL_ALL_COUNT==229);
    for (unsigned m=0;m<4;m++) {
        int mode=PoolModeParse(modes[m].name), map[3];
        CHECK(mode==modes[m].mode);
        PoolModeKernelMap(mode,map);
        CHECK(map[0]*100+map[1]*10+map[2]==modes[m].kernels);
        int strict=PoolModeUsesStrictTable(mode);
        CHECK(Wl_InitTable(strict?WL_ALL:WL_INIT,strict?WL_ALL_COUNT:WL_INIT_COUNT)==(m?229:270));
        Nioh2Inp_SetScopeMode(PoolModeUsesScope(mode));
    }
    CHECK(Nioh2Inp_GetScopeMode());
    Nioh2Inp_PoolSetWhitelistReady(1);
    for (unsigned native=0;native<=30;native++) {
        row[NIOH2_INP_OFF_KEY_COLUMN/4]=native;
        for (int k=0;k<=30;k++) if (k!=10 && k!=11) {
            CHECK(Nioh2Pool_KernelPlain(row,k,0,2)==(native==(unsigned)k));
            CHECK(Nioh2Pool_KernelScoped(row,k,0,2)==(native==(unsigned)k));
        }
    }
    /* Regression fingerprint of the verified release decisions. For every SID,
       hash the 33-bit masks for keys 10 and 11, each as eight little-endian bytes. */
    uint64_t hash=0xcbf29ce484222325ULL;
    unsigned hits[2]={0,0};
    for (unsigned id=0;id<=65535;id++) {
        row[0]=id;
        for (unsigned col=0;col<2;col++) {
            uint64_t mask=0;
            for (unsigned pos=0;pos<33;pos++) {
                int got=Nioh2Pool_KernelScoped(row,10+col,pos/3,2+pos%3);
                CHECK(got==0 || got==1);
                mask|=(uint64_t)got<<pos;
                hits[col]+=got;
            }
            for (unsigned byte=0;byte<8;byte++) {
                hash=(hash^(mask&0xff))*1099511628211ULL;
                mask>>=8;
            }
            int plain=Nioh2Pool_KernelPlain(row,10+col,0,2);
            CHECK(Nioh2Pool_KernelScoped(row,10+col,11,2)==plain);
            CHECK(Nioh2Pool_KernelScoped(row,10+col,0,0)==plain);
        }
    }
    CHECK(hits[0]==676 && hits[1]==352 && hash==0xfdec252351adca3bULL);
    row[0]=0x10000;
    CHECK(!Nioh2Pool_KernelScoped(row,10,0,2));
    Nioh2Inp_PoolSetWhitelistReady(0);
    row[NIOH2_INP_OFF_KEY_COLUMN/4]=11;
    CHECK(!Nioh2Pool_KernelScoped(row,10,0,2) && Nioh2Pool_KernelScoped(row,11,0,2));
    puts("PASS scope: 4325376 decisions, key10=676 key11=352, 262144 invalid contexts");
    return 0;
}

int main(void) {
    CHECK(test_site_guards()==0);
    CHECK(test_rejected_retry()==0);
    CHECK(test_shared_cave()==0);
    CHECK(test_scope()==0);
    CHECK(TestFocus()==0);
    return 0;
}
