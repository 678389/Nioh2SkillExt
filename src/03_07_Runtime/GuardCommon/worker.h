/* Include after defining plan, LOG_NAME, GUARD_ID and report(). */
#pragma once
static int wait_sites(const Plan *p,U32 timeout) {
    U64 then=GetTickCount64(); U32 hits=0;
    for(;;) {
        if(ready(p)) {
            if(++hits==3) { status.failed_rva=0; return ACTIVE; }
        } else hits=0;
        U64 elapsed=GetTickCount64()-then;
        if(elapsed>=timeout) {
            if(all_calls(p,image+p->target) && !valid_windows(p,0)) return BAD_REGION;
            for(U32 i=0;i<p->count;++i)
                if(call_matches(p->sites[i],image+p->target)) return CONFLICT;
            return TIMEOUT;
        }
        Sleep(elapsed<3000 ? 0 : elapsed<10000 ? 1 : 5);
    }
}
#ifndef GUARD_TEST
static DWORD WINAPI start_guard(LPVOID unused) {
    HMODULE self;
    Line log;
    (void)unused;
    start_ms=GetTickCount64();
    FILETIME created,exit_time,kernel,user;
    if(GetProcessTimes(GetCurrentProcess(),&created,&exit_time,&kernel,&user))
        process_start=((U64)created.dwHighDateTime<<32)|created.dwLowDateTime;
    image=(U64)GetModuleHandleW(NULL);
    if(!known_host(image)) return BAD_HOST;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                          (LPCWSTR)(ULONG_PTR)&start_guard,&self)) return BAD_HOST;
    /* Reject a second copy loaded from a different path, before any code write. */
    WCHAR unique[96]=L"Local\\NI29-Guard1-" GUARD_ID L"-";
    U32 pos=0,pid=GetCurrentProcessId();
    while(unique[pos]) ++pos;
    do { unique[pos++]=(WCHAR)(L'0'+pid%10); pid/=10; } while(pid);
    unique[pos]=0;
    HANDLE guard=CreateMutexW(NULL,FALSE,unique);
    if(!guard) return BUSY;
    if(GetLastError()==ERROR_ALREADY_EXISTS) { CloseHandle(guard); return BUSY; }
    /* Retain marker and module for process lifetime. No work in PROCESS_DETACH. */
    open_log(LOG_NAME);
    begin_line(&log,"start");
    field(&log,"sites",plan.count);
    emit(&log);
    int rc=wait_sites(&plan,60000);
    if(rc==ACTIVE) rc=install_once(&plan);
    begin_line(&log,"install");
    add(&log," status="); add(&log,outcomes[rc]);
    field(&log,"expected",plan.count); field(&log,"written",status.changed);
    field(&log,"enabled",on()); field(&log,"failed_rva",status.failed_rva);
    if(rc==DIRTY) { add(&log," cause="); add(&log,outcomes[status.cause]); }
    emit(&log);
    if(rc!=ACTIVE) {
        if(rc==LATE) report(1);
        return (DWORD)rc;
    }
    U64 last=0;
    for(;;) {
        U64 now=GetTickCount64();
        int due=(!last || now-last>=5000);
        if(due) {
            if(!intact(&plan)) {
                begin_line(&log,"site_drift"); field(&log,"failed_rva",status.failed_rva); emit(&log);
                /* Never hot-restore in the presence of live objects. */
            }
            last=now;
        }
        report(due);
        Sleep(now-start_ms<90000 ? 100 : 250);
    }
}
BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,LPVOID reserved) {
    (void)reserved;
    if(reason==DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        HANDLE th=CreateThread(NULL,0,start_guard,NULL,0,NULL);
        if(!th) return FALSE;
        CloseHandle(th);
    }
    return TRUE;
}
#endif
