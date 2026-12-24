/* All input memory, call sites and allocator data are synthetic. */
#define GUARD_TEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef LEX_TEST
#include "../../07_LexRedirect/lex.c"
#define MODULE "Lex"
#else
#include "../../06_PoolFix/pool.c"
#define MODULE "Pool"
#endif

static LONG checks;
#define CHECK(x) do { InterlockedIncrement(&checks); if(!(x)) { \
    printf("%s FAILED line %d: %s (winerr=%lu)\n",MODULE,__LINE__,#x,GetLastError()); \
    fflush(stdout); ExitProcess(3); } } while(0)
static U8 *fixture;
static Region windows[COUNT(regions)];
static Plan lab_plan;
static void init_fixture(void) {
    fixture=VirtualAlloc(NULL,IMAGE_BYTES,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    CHECK(fixture!=NULL);
    lab_plan=plan;
    lab_plan.regions=windows;
    for (U32 i=0;i<plan.count;++i) {
        U32 site=calls[i], rel=plan.target-site-5;
        fixture[site]=0xe8;
        memcpy(fixture+site+1,&rel,4);
    }
    for (U32 i=0;i<plan.region_count;++i) {
        windows[i]=regions[i];
        windows[i].hash=fingerprint(fixture+windows[i].rva,windows[i].len);
    }
}

static int break_at=-1,break_late,seen_passive,foreign_change;
static U32 break_index;
static int fault(int kind,U32 idx) {
    if(kind==VERIFY_FAILED) {
        CHECK(!on());
        ++seen_passive;
        if(foreign_change && idx==lab_plan.count-1) {
            /* Foreign writer after our CAS: rollback must not overwrite it. */
            *(volatile U8*)(image+calls[idx]+1)^=1;
        }
    }
    if(break_late && kind==VERIFY_FAILED && idx==lab_plan.count-1)
        *(U64*)(image+TAG_RVA)=1;
    if(kind==break_at && idx==break_index) {
        if(kind==100) break_at=-1;
        return 1;
    }
    return 0;
}
static void prot(U64 p,SIZE_T n,DWORD protection) {
    DWORD old; CHECK(VirtualProtect((void*)p,n,protection,&old));
}
static void check_rx(U64 addr) {
    MEMORY_BASIC_INFORMATION m;
    CHECK(VirtualQuery((void*)addr,&m,sizeof(m))==sizeof(m) && m.Protect==PAGE_EXECUTE_READ);
}
static void reset_transaction(void) {
    /* Tests are single-threaded here, and no fetched call can still be live. */
    if(status.relay) CHECK(VirtualFree((void*)(status.relay&~0xffffULL),0,MEM_RELEASE));
    memset(&status,0,sizeof(status));
    enabled=0; installing=0; seen_passive=0;
    break_at=-1; break_index=0; break_late=0; foreign_change=0;
    *(U64*)(image+TAG_RVA)=0;
    for(U32 i=0;i<lab_plan.region_count;++i) {
        const Region *r=&lab_plan.regions[i];
        prot(image+r->rva,r->len,PAGE_READWRITE);
        memcpy((void*)(image+r->rva),fixture+r->rva,r->len);
        prot(image+r->rva,r->len,PAGE_EXECUTE_READ);
    }
    CHECK(ready(&lab_plan)); status.failed_rva=0;
}
static void restored(void) {
    CHECK(!on() && ready(&lab_plan));
    for(U32 i=0;i<lab_plan.count;++i) check_rx(image+calls[i]);
}
static void mutate(U32 rva) {
    prot(image+rva,1,PAGE_READWRITE);
    *(U8*)(image+rva)^=1;
    prot(image+rva,1,PAGE_EXECUTE_READ);
}
static DWORD WINAPI reveal(void *arg) {
    Sleep(30);
    mutate(*(const U32*)arg);
    return 0;
}
static void test_transaction(void) {
    CHECK(!known_host((U64)GetModuleHandleW(NULL)));
    CHECK(!copy_at(0,&checks,1) && !copy_at(~0ULL,&checks,1));
    reset_transaction();
    CHECK(wait_sites(&lab_plan,300)==ACTIVE);
    mutate(calls[0]);
    CHECK(wait_sites(&lab_plan,30)==(lab_plan.count==1 ? TIMEOUT : CONFLICT));
    HANDLE th=CreateThread(NULL,0,reveal,(void*)calls,0,NULL);
    CHECK(th && wait_sites(&lab_plan,2000)==ACTIVE);
    CHECK(WaitForSingleObject(th,2000)==WAIT_OBJECT_0); CloseHandle(th);
    for(U32 i=0;i<lab_plan.count;++i) for(U32 j=0;j<5;++j) {
        reset_transaction(); mutate(calls[i]+j);
        CHECK(install_once(&lab_plan)==CONFLICT && !on() && status.changed==0);
        mutate(calls[i]+j); restored();
    }
    for(U32 j=0;j<lab_plan.region_count;++j) {
        reset_transaction(); mutate(lab_plan.regions[j].rva);
        CHECK(install_once(&lab_plan)==BAD_REGION && !on() && status.changed==0);
        mutate(lab_plan.regions[j].rva); restored();
    }
    for(int f=NO_RELAY;f<=RESTORE_FAILED;++f) {
        U32 n=(f==WRITE_FAILED || f==VERIFY_FAILED) ? lab_plan.count :
              (f==PROTECT_FAILED || f==RESTORE_FAILED) ? (lab_plan.count==1 ? 1u:2u) : 1u;
        for(U32 j=0;j<n;++j) {
            reset_transaction(); break_at=f; break_index=j;
            CHECK(install_once(&lab_plan)==f);
            CHECK(install_once(&lab_plan)==f);
            restored();
        }
    }
    reset_transaction(); foreign_change=1;
    CHECK(install_once(&lab_plan)==DIRTY && status.cause==VERIFY_FAILED && !on());
    CHECK(*(U8*)(image+calls[lab_plan.count-1]+1)==(fixture[calls[lab_plan.count-1]+1]^1));
    for(U32 j=0;j<lab_plan.count-1;++j) CHECK(call_matches(calls[j],image+lab_plan.target));
    for(U32 j=0;j<lab_plan.count;++j) check_rx(image+calls[j]);
    reset_transaction(); installing=1;
    CHECK(install_once(&lab_plan)==BUSY); restored();
#ifndef LEX_TEST
    reset_transaction(); *(U64*)(image+TAG_RVA)=1;
    CHECK(install_once(&lab_plan)==LATE); restored();
    reset_transaction(); break_late=1;
    CHECK(install_once(&lab_plan)==LATE && seen_passive==1); restored();
#endif
    reset_transaction(); CHECK(install_once(&lab_plan)==ACTIVE);
    CHECK(install_once(&lab_plan)==DUPLICATE && on() && (U32)seen_passive==lab_plan.count);
    check_rx(status.relay);
    for(U32 i=0;i<lab_plan.count;++i) {
        U32 rva=calls[i];
        CHECK(!memcmp((void*)(image+rva),fixture+rva,4) && *(U8*)(image+rva+4)!=fixture[rva+4]);
        CHECK(call_matches(rva,status.relay)); check_rx(image+rva);
    }
    mutate(calls[0]+1);
    CHECK(install_once(&lab_plan)==CONFLICT && !call_matches(calls[0],status.relay));
    CHECK(!intact(&lab_plan));
    mutate(calls[0]+1);
    CHECK(!intact(&lab_plan));
    site_drift=0; CHECK(intact(&lab_plan));
    printf("%s transaction: %ld checks, %u sites, %u windows\n",MODULE,checks,lab_plan.count,lab_plan.region_count);
}
static void lab_jump(U32 rva,U64 destination) {
    U8 code[14]={0xff,0x25,0,0,0,0};
    memcpy(code+6,&destination,8);
    prot(image+rva,14,PAGE_READWRITE);
    memcpy((void*)(image+rva),code,14);
    prot(image+rva,14,PAGE_EXECUTE_READ);
    CHECK(FlushInstructionCache(GetCurrentProcess(),(void*)(image+rva),14));
}
static void lab_calls(void) {
    /* Retain just the tested call instructions. No original game instruction
       before or after an E8 is executed. All original targets are doubles. */
    const U8 enter[]={0x48,0x83,0xec,0x28}, leave[]={0x48,0x83,0xc4,0x28,0xc3};
    for(U32 i=0;i<lab_plan.count;++i) {
        U8 *code=(U8*)(image+calls[i]-4);
        prot((U64)code,14,PAGE_READWRITE);
        memcpy(code,enter,sizeof(enter)); memcpy(code+9,leave,sizeof(leave));
        prot((U64)code,14,PAGE_EXECUTE_READ);
        CHECK(FlushInstructionCache(GetCurrentProcess(),code,14));
    }
}
#ifdef LEX_TEST
#include "lex_cases.h"
#else
#include "pool_cases.h"
#endif

int wmain(int argc,WCHAR **argv) {
    CHECK(argc==2);
    start_ms=GetTickCount64(); process_start=123456;
    init_fixture();
    image=(U64)VirtualAlloc(NULL,IMAGE_BYTES,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    CHECK(image);
    file=CreateFileW(L"lab.log",FILE_APPEND_DATA,FILE_SHARE_READ,NULL,CREATE_ALWAYS,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE);
    test_transaction(); lab_calls(); cases();
    CHECK(!value(&io_errors)); CloseHandle(file);
    /* Load the actual built ASI in a non-game host and check rejection.
       Test-only code paths are never exported by either production DLL. */
    HMODULE actual=LoadLibraryW(argv[1]); CHECK(actual);
    Sleep(75);
    CHECK(GetFileAttributesW(LOG_NAME)==INVALID_FILE_ATTRIBUTES);
    CHECK(!GetProcAddress(actual,"Lex_PatchForTest"));
    CHECK(VirtualFree(fixture,0,MEM_RELEASE));
    CHECK(VirtualFree((void*)image,0,MEM_RELEASE));
    printf("%s PASS %ld checks\n",MODULE,checks);
    return 0;
}
