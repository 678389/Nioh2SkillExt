/* In-process branch tests. Call the same source with local fake slots only.
   A separate asi_host process tests the real ASI via LoadLibrary / exit. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int protect_calls, fail_protect;
static BOOL WINAPI test_protect(void *p,SIZE_T n,DWORD prot,DWORD *old) {
    ++protect_calls;
    return fail_protect ? FALSE : VirtualProtect(p,n,prot,old);
}
#define VirtualProtect test_protect
#include "redirect.c"
#undef VirtualProtect
#define CHECK(x) do { if (!(x)) {printf("FAILED line %d: %s\n",__LINE__, #x); exit(1);} } while(0)
static HANDLE held, done;
static DWORD WINAPI holder(void *unused) {
    (void)unused;
    EnterCriticalSection(&g_logLock);
    CHECK(SetEvent(held));
    DWORD rc = WaitForSingleObject(done,500);
    LeaveCriticalSection(&g_logLock);
    return rc;
}
int main(int argc, char **argv) {
    CHECK(argc==2);
    int busy=!strcmp(argv[1],"busy"), unload=!strcmp(argv[1],"explicit");
    int failed=!strcmp(argv[1],"protect-fail"), silent=!strcmp(argv[1],"no-log");
    int unmapped=!strcmp(argv[1],"unmapped");
    if(!strcmp(argv[1],"paths")) {
        wchar_t norm[RD_MAX_PATH],scratch[RD_MAX_PATH];
        const wchar_t *root=L"Q:\\Games\\Nioh2";
        CHECK(rd_normalize(L"\\\\Games\\Nioh2\\archive\\archive_00.lnk",root,norm,RD_MAX_PATH,scratch,RD_MAX_PATH)==RD_HIT);
        CHECK(rd_match(norm,root,NULL)==1);
        CHECK(rd_normalize(L"Q:archive\\archive_00.lnk",root,norm,RD_MAX_PATH,scratch,RD_MAX_PATH)==RD_HIT);
        CHECK(!rd_match(norm,root,NULL));
        CHECK(rd_flags_ok(GENERIC_READ|WRITE_DAC,OPEN_EXISTING,0));
        puts("Expected edge cases: UNC alias to local path, drive-relative miss, READ|WRITE_DAC accepted.");
        return 0;
    }
    int ours=0, original=1, later=2;
    void **slot=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    CHECK(slot);
    *slot=&original;
    CHECK(rd_record_slot(slot));
    *slot=(unload || failed) ? &ours : &later;
    InitializeCriticalSection(&g_logLock);
    g_locksReady=g_enabled=1;
    if (!silent) {
        g_hLog=CreateFileW(L"branch.txt",GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_ALWAYS,0,NULL);
        CHECK(g_hLog!=INVALID_HANDLE_VALUE);
    }
    HANDLE th=NULL;
    if (busy) {
        held=CreateEventW(NULL,TRUE,FALSE,NULL); done=CreateEventW(NULL,TRUE,FALSE,NULL);
        CHECK(held && done);
        th=CreateThread(NULL,0,holder,NULL,0,NULL);
        CHECK(th && WaitForSingleObject(held,5000)==WAIT_OBJECT_0);
    }
    fail_protect=failed;
    if (unmapped) CHECK(VirtualFree(slot,0,MEM_DECOMMIT));
    int explicit_path=unload||failed;
    CHECK(DllMain(NULL,DLL_PROCESS_DETACH,explicit_path ? NULL : &ours));
    DWORD holder_rc=0;
    if (busy) {
        CHECK(SetEvent(done));
        CHECK(WaitForSingleObject(th,5000)==WAIT_OBJECT_0 && GetExitCodeThread(th,&holder_rc));
        CloseHandle(th); CloseHandle(held); CloseHandle(done);
    }
    CHECK(!g_enabled);
    int skipped=RD_FIXED_TEST && !explicit_path;
    CHECK(protect_calls==(skipped ? 0 : (failed || unmapped) ? 1 : 2));
    if(!unmapped) CHECK(*slot==(skipped ? &later : failed ? &ours : &original));
    CHECK(holder_rc==(busy && !skipped ? WAIT_TIMEOUT : 0));
    CHECK(g_slotN==(skipped ? 1 : 0));
    if (g_hLog!=INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
    DeleteCriticalSection(&g_logLock);
    CHECK(VirtualFree(slot,0,MEM_RELEASE));
    printf("PASS branch=%s protect=%d holder_timeout=%d slot=%s retained_records=%d\n",
        argv[1],protect_calls,holder_rc==WAIT_TIMEOUT,unmapped ? "decommitted" : skipped ? "later" : failed ? "ours" : "original",g_slotN);
    return 0;
}
