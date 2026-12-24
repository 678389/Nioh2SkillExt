/* Exercise the actual ASI on normal process exit. Never unload manually. */
#define main legacy_asi_host
#include "asi_host.c"
#undef main
#define REQUIRE(x) do { if (!(x)) {printf("failed: %s @%d\n",#x,__LINE__);return 1;} } while(0)
int main(int argc,char **argv) {
    char buf[128];
    REQUIRE(argc==2);
    int locked=!strcmp(argv[1],"locked");
    REQUIRE(GetCurrentDirectoryW(MAX_PATH,g_dir)>0);
    prepare_vanilla();
    prepare_mod(3);
    if (!strcmp(argv[1],"before") || !strcmp(argv[1],"after")) {
        int before=!strcmp(argv[1],"before");
        HMODULE w=NULL;
        if(before) w=LoadLibraryW(L".\\witness.dll");
        REQUIRE(LoadLibraryW(L".\\Nioh2Redirect.asi"));
        if(!before) w=LoadLibraryW(L".\\witness.dll");
        REQUIRE(w!=NULL);
        int (*probe)(void)=(int(*)(void))(void*)GetProcAddress(w,"witness");
        REQUIRE(probe && probe());
        return 0;
    }
    HANDLE owner=INVALID_HANDLE_VALUE;
    if (locked) {
        owner=CreateFileW(L"mods\\" RD_PACK_NAME_W L"\\archive\\archive_00.lnk",
            GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
        REQUIRE(owner!=INVALID_HANDLE_VALUE);
    }
    REQUIRE(LoadLibraryW(L".\\Nioh2Redirect.asi"));
    HANDLE h=CreateFileW(L"archive\\archive_00.lnk",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    DWORD err=GetLastError();
    if (locked) {
        REQUIRE(h==INVALID_HANDLE_VALUE && err==ERROR_SHARING_VIOLATION);
        REQUIRE(CloseHandle(owner));
        printf("Expected counterexample: W failed with %lu, diagnostic counts as a hit.\n",err);
    } else {
        DWORD n=0;
        REQUIRE(h!=INVALID_HANDLE_VALUE && ReadFile(h,buf,7,&n,NULL) && n==7 && !memcmp(buf,"MODPACK",7));
        REQUIRE(CloseHandle(h));
    }
    REQUIRE(!strcmp(open_read_a("archive\\lfm_order_00.bin",buf,sizeof(buf)),"MODPACK"));
    REQUIRE(!strcmp(open_read_cf2(L"archive\\load_inf_00.bin",1,buf,sizeof(buf)),"MODPACK"));
    printf("PASS exit=%s; normal return, no FreeLibrary\n",argv[1]);
    return 0;
}
