/* =====================================================================
 * E4q-R1 · 宿主自检（把编译出来的 Nioh2Redirect.asi 真加载进一个假游戏进程）
 * ---------------------------------------------------------------------
 * 目的：证明**编译产物**（不是源码里的想法）做到这些事：
 *   1) DllMain 期把宿主 EXE 的 CreateFileW/A/**2** 导入槽接管（并按配置关掉 2）；
 *   2) `archive\x`(相对) / `archive/x`(斜杠) / ANSI / CreateFile2 四条写法都能
 *      改道到 mods\<包>\archive\ 的副本，读回的字节确实是副本的；
 *   3) 只读打开才改道；写类打开 / 别处同名目录 / 自己的包目录 一律放行；
 *   4) 数据闸门：0/1/2/3 件的四种组合里 **只有 3/3 才装**；N<3 时
 *      **一个 IAT 槽都没写**（直接读自己的导入表比对，不看行为猜）；
 *   5) 运行期目标缺失 → REDIRECT MISS + 回落原版（不崩）；
 *   6) 卸载（FreeLibrary）时把槽写回；
 *   7) 日志里 `[W]` / `[A]` / `[2]` 三种来源可区分。
 *
 * 全程只在本目录（_host）内造文件，不碰游戏目录、不启停游戏、不写别的进程。
 * 用法：asi_host.exe <asi 路径> <full|miss|nodata|partial1|partial2|off|no2>
 * ===================================================================== */
#define _WIN32_WINNT 0x0603
#define WINVER       0x0603
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <direct.h>
#include "rd_pack.h"      /* 包名唯一定义处 */

static int g_pass = 0, g_fail = 0;
static wchar_t g_dir[MAX_PATH];
static wchar_t g_asi[MAX_PATH];

static void mk(const wchar_t* p) { _wmkdir(p); }

static int write_text(const wchar_t* path, const char* s)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD wr = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    WriteFile(h, s, (DWORD)strlen(s), &wr, NULL);
    CloseHandle(h);
    return wr == (DWORD)strlen(s);
}

static int read_text(const wchar_t* path, char* out, int cap)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD rd = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(h, out, (DWORD)cap - 1, &rd, NULL)) { CloseHandle(h); return 0; }
    CloseHandle(h);
    out[rd] = 0;
    return 1;
}

static void pw(const wchar_t* w)
{
    char b[2048];
    int n;
    if (!w) { printf("(null)"); return; }
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof(b), NULL, NULL);
    if (n <= 0) { printf("(?)"); return; }
    printf("%s", b);
}

static void check(const char* what, const char* got, const char* want)
{
    if (got && want && strcmp(got, want) == 0) {
        g_pass++;
        printf("  PASS %-48s %s\n", what, got);
    } else {
        g_fail++;
        printf("  FAIL %-48s got=[%s] want=[%s]\n", what, got ? got : "(null)", want ? want : "");
    }
}

/* ============ IAT 槽巡检：字节级证据，不看行为猜 ============
 * 直接扫本进程 EXE 的导入表，取某个导入名对应的槽值。 */
static void* iat_slot(const char* fnName)
{
    BYTE* base = (BYTE*)GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS64* nt;
    IMAGE_DATA_DIRECTORY dir;
    IMAGE_IMPORT_DESCRIPTOR* imp;
    DWORD i, k;

    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    nt = (IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return NULL;
    imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);

    for (i = 0; imp[i].Name; i++) {
        IMAGE_THUNK_DATA64* oft;
        IMAGE_THUNK_DATA64* ft;
        if (!(imp[i].OriginalFirstThunk && imp[i].FirstThunk)) continue;
        oft = (IMAGE_THUNK_DATA64*)(base + imp[i].OriginalFirstThunk);
        ft  = (IMAGE_THUNK_DATA64*)(base + imp[i].FirstThunk);
        for (k = 0; oft[k].u1.AddressOfData; k++) {
            const char* fn;
            if (IMAGE_SNAP_BY_ORDINAL64(oft[k].u1.Ordinal)) continue;
            fn = (const char*)((IMAGE_IMPORT_BY_NAME*)(base + (size_t)oft[k].u1.AddressOfData))->Name;
            if (_stricmp(fn, fnName) == 0) return (void*)ft[k].u1.Function;
        }
    }
    return NULL;
}

static void* kernel_proc(const char* fn)
{
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return NULL;
    return (void*)GetProcAddress(k32, fn);
}

/* 期望：槽已被改道（≠ 真身） */
static void check_slot_patched(const char* what, const char* fn)
{
    void* slot = iat_slot(fn);
    void* real = kernel_proc(fn);
    if (!real) { g_fail++; printf("  FAIL %-48s kernel32 无 %s\n", what, fn); return; }
    if (!slot) { g_fail++; printf("  FAIL %-48s 本 EXE 没有 %s 导入槽\n", what, fn); return; }
    if (slot != real) {
        g_pass++;
        printf("  PASS %-48s 槽=%p ≠ 真身=%p（已改道）\n", what, slot, real);
    } else {
        g_fail++;
        printf("  FAIL %-48s 槽仍指向真身 %p（没改道）\n", what, slot);
    }
}

/* 期望：槽一个字节都没动（= 仍是 kernel32 真身） */
static void check_slot_untouched(const char* what, const char* fn)
{
    void* slot = iat_slot(fn);
    void* real = kernel_proc(fn);
    if (!real) { g_fail++; printf("  FAIL %-48s kernel32 无 %s\n", what, fn); return; }
    if (slot == real) {
        g_pass++;
        printf("  PASS %-48s 槽=%p 未动（= 真身）\n", what, slot);
    } else {
        g_fail++;
        printf("  FAIL %-48s 槽=%p ≠ 真身=%p（被写了）\n", what, slot, real);
    }
}

/* ============ 三种入口的「只读打开 + 读内容」 ============ */
static const char* open_read_w(const wchar_t* rel, char* buf, int cap)
{
    wchar_t full[MAX_PATH];
    HANDLE h;
    DWORD rd = 0;
    _snwprintf_s(full, MAX_PATH, _TRUNCATE, L"%ls\\%ls", g_dir, rel);
    h = CreateFileW(full, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { strcpy_s(buf, cap, "(open failed)"); return buf; }
    ReadFile(h, buf, (DWORD)cap - 1, &rd, NULL);
    CloseHandle(h);
    buf[rd] = 0;
    return buf;
}

static const char* open_read_a(const char* rel, char* buf, int cap)
{
    HANDLE h;
    DWORD rd = 0;
    h = CreateFileA(rel, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { strcpy_s(buf, cap, "(open failed)"); return buf; }
    ReadFile(h, buf, (DWORD)cap - 1, &rd, NULL);
    CloseHandle(h);
    buf[rd] = 0;
    return buf;
}

/* CreateFile2 三态：ext=NULL / ext 结构体 / ext 带无关标志。
 * 路径是 LPCWSTR（与 W 同），但没有 dwFlagsAndAttributes —— 这是两个 API 的区别。 */
static const char* open_read_cf2(const wchar_t* rel, int useExt, char* buf, int cap)
{
    wchar_t full[MAX_PATH];
    CREATEFILE2_EXTENDED_PARAMETERS ep;
    HANDLE h;
    DWORD rd = 0;
    _snwprintf_s(full, MAX_PATH, _TRUNCATE, L"%ls\\%ls", g_dir, rel);
    ZeroMemory(&ep, sizeof(ep));
    ep.dwSize = sizeof(ep);
    ep.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
    ep.dwFileFlags = 0;
    h = CreateFile2(full, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING,
                    useExt ? &ep : NULL);
    if (h == INVALID_HANDLE_VALUE) { strcpy_s(buf, cap, "(open failed)"); return buf; }
    ReadFile(h, buf, (DWORD)cap - 1, &rd, NULL);
    CloseHandle(h);
    buf[rd] = 0;
    return buf;
}

/* ============ 假树 ============ */
static void prepare_vanilla(void)
{
    wchar_t p[MAX_PATH];
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\archive", g_dir);              mk(p);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\archive2", g_dir);             mk(p);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\archive\\archive_00.lnk", g_dir);     write_text(p, "VANILLA");
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\archive\\lfm_order_00.bin", g_dir);   write_text(p, "VANILLA");
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\archive\\load_inf_00.bin", g_dir);    write_text(p, "VANILLA");
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\archive2\\archive_00.lnk", g_dir);    write_text(p, "OTHER");
}

/* dataN = 我们的包里有几件（0..3）—— 直接对应闸门的四种组合。
 * 没写的那些会被显式删除，保证手工连续跑两次也不会被上一次的残留骗到。 */
static void prepare_mod(int dataN)
{
    static const wchar_t* names[3] = { L"archive_00.lnk", L"lfm_order_00.bin", L"load_inf_00.bin" };
    wchar_t p[MAX_PATH];
    int i;
    if (dataN > 0) {
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\mods", g_dir);                          mk(p);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\mods\\" RD_PACK_NAME_W, g_dir);         mk(p);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\mods\\" RD_PACK_NAME_W L"\\archive", g_dir); mk(p);
    }
    for (i = 0; i < 3; i++) {
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\mods\\" RD_PACK_NAME_W L"\\archive\\%ls",
                     g_dir, names[i]);
        if (i < dataN) write_text(p, "MODPACK");
        else           DeleteFileW(p);
    }
}

static void write_ini(const char* text)
{
    wchar_t p[MAX_PATH];
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\" RD_PACK_NAME_W L".ini", g_dir);
    write_text(p, text);
}

static void remove_ini(void)
{
    wchar_t p[MAX_PATH];
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\" RD_PACK_NAME_W L".ini", g_dir);
    DeleteFileW(p);
}

/* ============ 模块自己写的日志 ============ */
static char g_log[65536];

static int load_log(void)
{
    wchar_t p[MAX_PATH];
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\" RD_PACK_NAME_W L".log", g_dir);
    return read_text(p, g_log, sizeof(g_log));
}

static void dump_log(void)
{
    wchar_t p[MAX_PATH];
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\" RD_PACK_NAME_W L".log", g_dir);
    printf("\n---- "); pw(p); printf(" ----\n%s\n----------------\n", g_log);
}

static void check_has(const char* what, const char* needle)
{
    if (strstr(g_log, needle)) {
        g_pass++;
        printf("  PASS %-48s 日志含「%s」\n", what, needle);
    } else {
        g_fail++;
        printf("  FAIL %-48s 日志缺「%s」\n", what, needle);
    }
}

static void check_lacks(const char* what, const char* needle)
{
    if (!strstr(g_log, needle)) {
        g_pass++;
        printf("  PASS %-48s 日志无「%s」\n", what, needle);
    } else {
        g_fail++;
        printf("  FAIL %-48s 日志竟含「%s」\n", what, needle);
    }
}

int main(int argc, char** argv)
{
    char mode[32] = "full";
    wchar_t self[MAX_PATH];
    HMODULE h;
    char buf[256];
    int dataN = 3;
    int off = 0, no2 = 0, miss = 0, zero = 0;
    int installed;

    setvbuf(stdout, NULL, _IONBF, 0);
    SetConsoleOutputCP(CP_UTF8);

    if (argc >= 3) {
        int i;
        for (i = 0; i < 31 && argv[2][i]; i++) mode[i] = argv[2][i];
        mode[i] = 0;
    }
    /* 目录 = 本 exe 所在目录 */
    GetModuleFileNameW(NULL, self, MAX_PATH);
    {
        wchar_t* s = wcsrchr(self, L'\\');
        if (s) *s = 0;
    }
    _snwprintf_s(g_dir, MAX_PATH, _TRUNCATE, L"%s", self);
    if (argc >= 2 && strchr(argv[1], '\\') != NULL)
        _snwprintf_s(g_asi, MAX_PATH, _TRUNCATE, L"%hs", argv[1]);
    else if (argc >= 2)
        _snwprintf_s(g_asi, MAX_PATH, _TRUNCATE, L"%ls\\%hs", self, argv[1]);
    else
        _snwprintf_s(g_asi, MAX_PATH, _TRUNCATE, L"%ls\\Nioh2Redirect.asi", self);

    SetCurrentDirectoryW(g_dir);
    printf("==== asi_host: mode=%s cwd=", mode); pw(g_dir); printf(" ====\n");
    printf("asi = "); pw(g_asi); printf("\n\n");

    miss = (strcmp(mode, "miss") == 0);
    off  = (strcmp(mode, "off") == 0);
    no2  = (strcmp(mode, "no2") == 0);
    zero = (strcmp(mode, "zero") == 0);   /* 装好了但一次归档都没打开 = 模拟「装晚了」 */
    if (strcmp(mode, "nodata") == 0)        dataN = 0;
    else if (strcmp(mode, "partial1") == 0) dataN = 1;
    else if (strcmp(mode, "partial2") == 0) dataN = 2;
    installed = (dataN == 3) && !off;     /* 闸门 + 总开关都过了才该装 */

    prepare_vanilla();
    prepare_mod(dataN);
    if (off) write_ini("redirect=0\r\n");
    if (no2) write_ini("redirect=1\r\ncf2=0\r\n");

    h = LoadLibraryW(g_asi);
    if (!h) { printf("  FAIL LoadLibrary failed err=%lu\n", GetLastError()); return 1; }

    /* miss 场景：装好之后再把副本删掉 —— 走的是运行期 REDIRECT MISS 分支，
     * 不是初始化期的「数据缺失」闸门（那是 nodata/partial1/partial2） */
    if (miss) {
        wchar_t p[MAX_PATH];
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\mods\\" RD_PACK_NAME_W L"\\archive\\lfm_order_00.bin", g_dir);
        DeleteFileW(p);
    }

    printf("[1] IAT 槽（字节级：直接读本 EXE 导入表）\n");
    if (installed) {
        check_slot_patched("CreateFileW 槽已改道", "CreateFileW");
        check_slot_patched("CreateFileA 槽已改道", "CreateFileA");
        if (no2) check_slot_untouched("cf2=0 → CreateFile2 槽未动", "CreateFile2");
        else     check_slot_patched("CreateFile2 槽已改道", "CreateFile2");
    } else {
        /* ★ 硬验收：N<3（或 redirect=0）时一个槽都没写 */
        check_slot_untouched("未装 → CreateFileW 槽未动（一个槽都没写）", "CreateFileW");
        check_slot_untouched("未装 → CreateFileA 槽未动（一个槽都没写）", "CreateFileA");
        check_slot_untouched("未装 → CreateFile2 槽未动（一个槽都没写）", "CreateFile2");
    }

    printf("\n[2] 三个入口的改道与放行\n");
    if (zero) {
        printf("  （zero 场景故意不打开三件：模拟「已装但三件一个都没改道」= 装晚了的日志长相）\n");
    } else {
        check("W  archive\\archive_00.lnk（相对）",
              open_read_w(L"archive\\archive_00.lnk", buf, sizeof(buf)),
              installed ? "MODPACK" : "VANILLA");
        check("W  archive/load_inf_00.bin（斜杠）",
              open_read_w(L"archive/load_inf_00.bin", buf, sizeof(buf)),
              installed ? "MODPACK" : "VANILLA");
        check("2  archive\\archive_00.lnk（ext=NULL）",
              open_read_cf2(L"archive\\archive_00.lnk", 0, buf, sizeof(buf)),
              (installed && !no2) ? "MODPACK" : "VANILLA");
        check("2  archive\\load_inf_00.bin（ext 结构体）",
              open_read_cf2(L"archive\\load_inf_00.bin", 1, buf, sizeof(buf)),
              (installed && !no2) ? "MODPACK" : "VANILLA");
        check("A  archive\\lfm_order_00.bin（ANSI）",
              open_read_a("archive\\lfm_order_00.bin", buf, sizeof(buf)),
              (installed && !miss) ? "MODPACK" : "VANILLA");
    }

    printf("\n[3] 不该改道的（放行）\n");
    check("archive2\\archive_00.lnk（别处同名）",
          open_read_w(L"archive2\\archive_00.lnk", buf, sizeof(buf)), "OTHER");
    if (dataN > 0) {
        check("mods\\" RD_PACK_NAME "\\archive\\archive_00.lnk（自己的包）",
              open_read_w(L"mods\\" RD_PACK_NAME_W L"\\archive\\archive_00.lnk", buf, sizeof(buf)),
              "MODPACK");
    }
    {
        wchar_t full[MAX_PATH];
        HANDLE hh;
        DWORD rd = 0;
        _snwprintf_s(full, MAX_PATH, _TRUNCATE, L"%s\\archive\\archive_00.lnk", g_dir);
        hh = CreateFileW(full, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (hh == INVALID_HANDLE_VALUE) { check("ReadWrite 打开", "(open failed)", "VANILLA"); }
        else {
            ReadFile(hh, buf, sizeof(buf) - 1, &rd, NULL);
            buf[rd] = 0;
            CloseHandle(hh);
            check("ReadWrite 打开（不许改道）", buf, "VANILLA");
        }
    }

    FreeLibrary(h);

    printf("\n[4] 卸载后槽必须写回\n");
    check_slot_untouched("卸载后 CreateFileW 槽已写回", "CreateFileW");
    check_slot_untouched("卸载后 CreateFileA 槽已写回", "CreateFileA");
    check_slot_untouched("卸载后 CreateFile2 槽已写回", "CreateFile2");

    if (off) remove_ini();
    if (no2) remove_ini();

    printf("\n[5] 模块日志断言\n");
    if (!load_log()) check("读到模块日志", "(no log)", "日志存在");
    else {
        if (installed) {
            check_has("已装", "REDIRECT 已装 槽=");
            if (!zero) {
                if (no2) {
                    check_has("cf2=0 已记录", "CreateFile2 兜底=off");
                    check_has("W 命中行带 [W]", "REDIRECT [W] archive_00.lnk");
                    check_lacks("没有 [2] 命中行", "REDIRECT [2]");
                } else {
                    check_has("CreateFile2 兜底=on", "CreateFile2 兜底=on");
                    check_has("W 命中行带 [W]", "REDIRECT [W] archive_00.lnk");
                    check_has("2 命中行带 [2]", "REDIRECT [2] archive_00.lnk");
                }
            }
            if (miss) check_has("MISS 带来源标记", "REDIRECT MISS [A] lfm_order_00.bin");
            if (zero) {
                check_lacks("零命中：没有命中行", "REDIRECT [W] ");
                check_has("零命中 → 自检 失败", "REDIRECT 自检 失败");
                check_has("零命中 → 打出转代理判据", "REDIRECT 判据：");
                check_has("判据内容指向 dinput8 代理", "只有这时才转 dinput8 代理");
            }
        } else {
            check_has("未装行", "REDIRECT 未装 reason=");
            check_lacks("没有任何命中行", "REDIRECT [W] ");
            check_lacks("没有任何 [2] 行", "REDIRECT [2] ");
            if (off)  check_has("原因=配置", "reason=config redirect=0");
            if (dataN == 0) check_has("原因=数据缺失 0/3", "reason=数据缺失 0/3");
            if (dataN == 1) check_has("原因=数据缺失 1/3", "reason=数据缺失 1/3");
            if (dataN == 2) check_has("原因=数据缺失 2/3", "reason=数据缺失 2/3");
        }
    }
    dump_log();

    printf("\n==== asi_host: mode=%s PASS %d / FAIL %d ====\n", mode, g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
