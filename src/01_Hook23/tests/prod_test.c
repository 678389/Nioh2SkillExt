/* Exception propagation through the real production C call path, synthetic original. */
#include "test_k23_joint.c"
#include "hook1.h"
#include <stdlib.h>
#define MUST(x) do { if (!(x)) {printf("FAIL production probe line=%d\n",__LINE__);exit(1);} } while(0)
extern void configure_probe(const Hook2Env*,uint64_t (*)(void*,void*));
extern uint64_t probe_detour(void*,void*);
extern uint64_t ni_k2_orig(void*,void*,uint64_t (*)(void*,void*));
static const DWORD fault=0xE0212011;
static unsigned level,depth,caught,filters,normal,continued;
static uintptr_t inner;
static int check_filter(PEXCEPTION_POINTERS ex){
    if (ex->ExceptionRecord->ExceptionCode!=fault) return EXCEPTION_CONTINUE_SEARCH;
    MUST(ex->ExceptionRecord->NumberParameters==1 && ex->ExceptionRecord->ExceptionInformation[0]==depth);
    /* Filters run before stack unwinding, while the inner frame is alive. */
    MUST((uintptr_t)dsh_tls_get_pair()==inner);
    filters++;
    return EXCEPTION_EXECUTE_HANDLER;
}
static uint64_t synthetic_orig(void *a, void *r){
    DshTlsPair *active=dsh_tls_get_pair();
    MUST(active && active!=&j_outer && active->col==10 && active->id==0x40D6);
    MUST(a==j_actor && r==j_rec && DshDetour3(j_t2,3,1,0x40D6));
    if (level==depth){
        ULONG_PTR arg=depth;
        inner=(uintptr_t)active;
        RaiseException(fault,EXCEPTION_NONCONTINUABLE,1,&arg);
        MUST(0);
    }
    if(level<8 && depth!=0){
        ++level;
        MUST(probe_detour(a,r)==0);
        --level;
        MUST(dsh_tls_get_pair()==active);
    }
    normal++;
    return 0xCCCCDDDD00000000ULL;
}
static DWORD WINAPI run_probes(LPVOID ignored){
    (void)ignored;
    MUST(!dsh_tls_get_pair());
    for(int prior=0;prior<2;prior++){
        DshTlsPair *expected=prior?&j_outer:NULL;
        for(unsigned d=1;d<=8;d++){
            level=1;depth=d;
            dsh_tls_set_pair(expected);
            __try {
                probe_detour(j_actor,j_rec);MUST(0);
            } __except(check_filter(GetExceptionInformation())){
                MUST(dsh_tls_get_pair()==expected);
                ++caught;
            }
            MUST(!DshDetour3(j_t2,3,1,0x40D6)); /* Ordinary slot scan skips column 10. */
            depth=0;level=1;
            MUST(!probe_detour(j_actor,j_rec) && dsh_tls_get_pair()==expected);
            continued++;
        }
        depth=9;level=1;
        MUST(!probe_detour(j_actor,j_rec) && dsh_tls_get_pair()==expected);
    }
    dsh_tls_set_pair(NULL);
    return 0;
}
static int has_unwind(void *p){
    DWORD64 base=0;
    return RtlLookupFunctionEntry((DWORD64)(uintptr_t)p,&base,NULL)!=NULL;
}
int main(void){
    MUST(dsh_tls_init());
    joint_world_reset();joint_env_build();
    j_set_cell(3,1,10,0x40D6);j_mk_rec(HOOK2_MARKER_LB_B,0x40D6,0x123);
    configure_probe(&g_env,synthetic_orig);
    int a=has_unwind(hook2_core),b=has_unwind(ni_k2_orig);
    printf("Test EXE Win64 unwind entries hook2_core=%d ni_k2_orig=%d Hook1Detour=%d hook2_read_rbx=%d\n",
            a,b,has_unwind(Hook1Detour),has_unwind(hook2_read_rbx));
    MUST(a && b);
    run_probes(NULL);
    dsh_tls_set_pair(&j_outer);
    HANDLE worker=CreateThread(NULL,0,run_probes,NULL,0,NULL);
    MUST(worker && WaitForSingleObject(worker,10000)==WAIT_OBJECT_0);
    MUST(CloseHandle(worker) && dsh_tls_get_pair()==&j_outer);
    MUST(caught==32 && filters==32 && continued==32 && normal==64);
    printf("PASS production C path: 2 sequential threads x 2 outer states x 8 depths, filters=%u caught=%u stale=0 resumed=%u successful normal returns=%u\n",
            filters,caught,continued,normal);
    dsh_tls_set_pair(NULL);
    dsh_tls_exit();
    return 0;
}
