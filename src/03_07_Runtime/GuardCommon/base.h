/* NI29 Guard 1. Only the Steam x64 1.28.8.0 image is supported. */
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <stddef.h>
typedef unsigned __int64 U64;
typedef unsigned int U32;
typedef unsigned char U8;
typedef volatile LONG64 Counter;
#define COUNT(a) ((U32)(sizeof(a)/sizeof((a)[0])))
#define IMAGE_BYTES 0x034d9000u
#define L1_RVA 0x032d4d20u
#define TAG_RVA 0x033281a0u
#define TAG_TABLE 0x01b14410u
#define MAX_CALLS 18u
#define PAGE_SIZE_X64 4096u

#ifndef GUARD_TEST
#pragma function(memset,memcpy)
#pragma optimize("",off)
void* __cdecl memset(void *d, int v, size_t n) {
    U8 *p = d;
    while (n--) *p++ = (U8)v;
    return d;
}
void* __cdecl memcpy(void *d, const void *s, size_t n) {
    U8 *p = d; const U8 *q = s;
    while (n--) *p++ = *q++;
    return d;
}
#pragma optimize("",on)
#endif

static U64 image;
static U64 start_ms,process_start;
static volatile LONG enabled;
static HANDLE file = INVALID_HANDLE_VALUE;
static Counter io_errors;
static U64 value(Counter *c) { return (U64)InterlockedCompareExchange64(c,0,0); }
static inline void maximum(Counter *c, U64 candidate) {
    LONG64 old;
    do {
        old = (LONG64)value(c);
        if ((U64)old >= candidate) return;
    } while (InterlockedCompareExchange64(c,(LONG64)candidate,old) != old);
}
static int on(void) { return InterlockedCompareExchange(&enabled,0,0) == 1; }

/* Kernel-mediated snapshots also fail safely if a heap mapping disappears.
   Do not inspect live game pointers via a check-then-dereference sequence. */
static int copy_at(U64 address, void *dst, SIZE_T n) {
    SIZE_T got=0;
    if (address < 0x10000 || !n || address > 0x7fffffffffffULL - n) return 0;
    return ReadProcessMemory(GetCurrentProcess(),(void*)address,dst,n,&got) && got==n;
}
static U64 ptr_at(U64 address) {
    U64 p;
    return copy_at(address,&p,sizeof(p)) ? p : 0;
}
static int same_bytes(const U8 *a,const U8 *b,U32 n) {
    for(U32 i=0;i<n;++i) if(a[i]!=b[i]) return 0;
    return 1;
}
static U32 fingerprint(const U8 *s,U32 n) {
    U32 h=2166136261u;
    while(n--) h=(h^*s++)*16777619u;
    return h;
}
static __declspec(noinline) int known_host(U64 base) {
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    WCHAR path[MAX_PATH];
    DWORD n=GetModuleFileNameW(NULL,path,COUNT(path));
    if(!n || n>=COUNT(path)) return 0;
    DWORD i=n;
    while(i && path[i-1]!=L'\\' && path[i-1]!=L'/') --i;
    if(n-i!=9) return 0;
    for(DWORD j=0;j<9;++j) {
        WCHAR x=path[i+j];
        if(x>=L'A' && x<=L'Z') x+=(L'a'-L'A');
        if(x!=L"nioh2.exe"[j]) return 0;
    }
    return copy_at(base,&dos,sizeof(dos)) && dos.e_magic==IMAGE_DOS_SIGNATURE &&
        dos.e_lfanew>0 && dos.e_lfanew<0x1000 &&
        copy_at(base+(U32)dos.e_lfanew,&nt,sizeof(nt)) && nt.Signature==IMAGE_NT_SIGNATURE &&
        nt.FileHeader.Machine==IMAGE_FILE_MACHINE_AMD64 &&
        nt.FileHeader.TimeDateStamp==0x63878b94 &&
        nt.OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt.OptionalHeader.SizeOfImage==IMAGE_BYTES;
}

/* One worker normally owns diagnostics. A rare allocation failure may also
   append one bounded record. No timestamp formatting, heap or synchronous flush. */
typedef struct { char data[1536]; U32 n; } Line;
static void add(Line *l,const char *s) {
    while(*s && l->n<sizeof(l->data)-2) l->data[l->n++]=*s++;
}
static void field(Line *l,const char *name,U64 v) {
    char digits[24]; U32 n=0;
    add(l," "); add(l,name); add(l,"=");
    do { digits[n++]=(char)('0'+v%10); v/=10; } while(v);
    while(n && l->n<sizeof(l->data)-2) l->data[l->n++]=digits[--n];
}
static void begin_line(Line *l,const char *event) {
    l->n=0;
    add(l,"G1 "); add(l,event);
    field(l,"pid",GetCurrentProcessId()); field(l,"run",process_start);
    field(l,"ms",GetTickCount64()-start_ms);
}
static void emit(Line *l) {
    DWORD wrote=0;
    l->data[l->n++]='\r'; l->data[l->n++]='\n';
    if(file==INVALID_HANDLE_VALUE || !WriteFile(file,l->data,l->n,&wrote,NULL) ||
       wrote!=l->n) InterlockedIncrement64(&io_errors);
}
static __declspec(noinline) void open_log(const WCHAR *name) {
    WCHAR path[MAX_PATH];
    DWORD n=GetModuleFileNameW(NULL,path,COUNT(path));
    if(!n || n>=COUNT(path)) return;
    while(n && path[n-1]!=L'\\') --n;
    if(!n) return;
    while(*name && n<COUNT(path)-1) path[n++]=*name++;
    if(*name) return;
    path[n]=0;
    file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,
                     OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
}
