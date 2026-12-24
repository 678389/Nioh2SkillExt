/* Offline only. Load before or after 04, read three fixture files both
   in normal operation and from our own process-termination callback. */
#define _WIN32_WINNT 0x0603
#include <windows.h>
static HANDLE report=INVALID_HANDLE_VALUE;
static char source(HANDLE h) {
    if(h==INVALID_HANDLE_VALUE) return '?';
    char bytes[7]; DWORD n=0;
    int ok=ReadFile(h,bytes,sizeof(bytes),&n,NULL) && n==sizeof(bytes);
    CloseHandle(h);
    return ok ? bytes[0] : '!';
}
__declspec(dllexport) int witness(void) {
    char row[5]; DWORD n=0;
    row[0]=source(CreateFileW(L"archive\\archive_00.lnk",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL));
    row[1]=source(CreateFileA("archive\\lfm_order_00.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL));
    row[2]=source(CreateFile2(L"archive\\load_inf_00.bin",GENERIC_READ,FILE_SHARE_READ,OPEN_EXISTING,NULL));
    row[3]='\r'; row[4]='\n';
    return WriteFile(report,row,sizeof(row),&n,NULL) && n==sizeof(row);
}
BOOL WINAPI DllMain(HMODULE mod,DWORD reason,LPVOID reserved) {
    (void)mod;
    if(reason==DLL_PROCESS_ATTACH){
        report=CreateFileW(L"witness.txt",GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_ALWAYS,0,NULL);
        return report!=INVALID_HANDLE_VALUE;
    }
    if(reason==DLL_PROCESS_DETACH && reserved!=NULL) {
        witness();
        CloseHandle(report);
    }
    return TRUE;
}
