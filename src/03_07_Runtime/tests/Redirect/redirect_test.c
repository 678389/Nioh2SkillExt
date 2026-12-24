/* =====================================================================
 * E4q-R1 · 路径判定离线单测（纯函数级 + Win32 差分 + 假目录树整合）
 * ---------------------------------------------------------------------
 * 五重证据：
 *   [1] 打靶表：43 条路径用例（含反例）
 *   [2] 打开方式：10 条（CreateFileW 形态）
 *   [2b] CreateFile2 参数形态：17 条（12 条 rd_flags_ok2 + 4 条 rd_cf2_ext_flags
 *        + 1 条「路径是 LPCWSTR，判定链同一条」）
 *   [3] 配置解析：5 条
 *   [3b] 数据闸门 3/3：9 条（0/1/2/3 件四种组合全覆盖）
 *   [4] 差分：把我的 rd_normalize 与 Win32 GetFullPathNameW 对 7 条输入的
 *       归一化结果逐字符比对 —— 证明「自己写的归一化」没有想当然。
 *   [5] 假目录树：在**本目录**下造 _fake\game\{archive,mods\...\archive}，
 *       真的 CreateFileW + ReadFile，证明「命中→目标路径→读到的字节来自我们
 *       的副本」这条链能闭合（全程不出本目录，不碰游戏目录）。
 *
 * 由模块构建脚本的 -Test 选项执行
 * 退出码：0 = 全 PASS；1 = 有 FAIL。
 * ===================================================================== */

#define RD_PURE_ONLY 1
#include "redirect.c"

#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include <direct.h>

static int g_pass = 0;
static int g_fail = 0;
static int g_case = 0;

/* 4 个轮转缓冲，方便一次 printf 里放多个宽字符串 */
static const char* u8(const wchar_t* w, int slot)
{
    static char b[4][2048];
    char* d = b[slot & 3];
    int n;
    d[0] = 0;
    if (!w) { strcpy_s(d, sizeof(b[0]), "(null)"); return d; }
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, d, (int)sizeof(b[0]), NULL, NULL);
    if (n <= 0) strcpy_s(d, sizeof(b[0]), "(?)");
    return d;
}

static void ok(const char* what, const char* detail)
{
    g_case++;
    g_pass++;
    if (detail && detail[0]) printf("  PASS %03d %-46s %s\n", g_case, what, detail);
    else                     printf("  PASS %03d %s\n", g_case, what);
}

static void bad(const char* what, const char* got, const char* want)
{
    g_case++;
    g_fail++;
    printf("  FAIL %03d %-46s got=[%s] want=[%s]\n", g_case, what, got ? got : "", want ? want : "");
}

/* ===================== 固定环境 =====================
 * 包名不在这里写死：一律从 rd_pack.h 的 RD_PACK_NAME 派生（唯一定义处）。 */
#define SELF   L"Q:\\Games\\Nioh2\\mods\\" RD_PACK_NAME_W
#define MODS   SELF L"\\archive"
#define CWD_   L"Q:\\Games\\Nioh2"
#define ROOT   L"Q:\\Games\\Nioh2"

typedef struct {
    const wchar_t* in;
    const wchar_t* cwd;
    const wchar_t* root;
    int hit;              /* 1 = 应命中；0 = 应放行 */
    int idx;              /* 命中时的白名单下标 */
    const char*    note;
} Case;

static const Case g_cases[] = {
    /* ---- 应当命中 ---- */
    { L"archive\\archive_00.lnk",                          CWD_, ROOT, 1, 0, "相对路径（工作目录=游戏根）" },
    { L"ARCHIVE\\ARCHIVE_00.LNK",                          CWD_, ROOT, 1, 0, "全大写" },
    { L"archive/archive_00.lnk",                           CWD_, ROOT, 1, 0, "/ 与 \\ 混用" },
    { L"archive//archive_00.lnk",                          CWD_, ROOT, 1, 0, "重复分隔符" },
    { L".\\archive\\archive_00.lnk",                       CWD_, ROOT, 1, 0, "前导 .\\" },
    { L"archive\\.\\archive_00.lnk",                       CWD_, ROOT, 1, 0, "中间 .\\" },
    { L"Q:\\Games\\Nioh2\\archive\\archive_00.lnk",        CWD_, ROOT, 1, 0, "绝对路径" },
    { L"Q:\\Games\\Nioh2\\ARCHIVE\\ARCHIVE_00.LNK",        CWD_, ROOT, 1, 0, "绝对+大写" },
    { L"\\\\?\\Q:\\Games\\Nioh2\\archive\\archive_00.lnk", CWD_, ROOT, 1, 0, "\\\\?\\ 长路径前缀" },
    { L"\\\\?\\Q:\\GAMES\\NIOH2\\ARCHIVE\\LFM_ORDER_00.BIN", CWD_, ROOT, 1, 1, "\\\\?\\ + 大写 + lfm" },
    { L"\\\\.\\Q:\\Games\\Nioh2\\archive\\archive_00.lnk", CWD_, ROOT, 1, 0, "\\\\.\\ 设备前缀" },
    { L"Q:/Games/Nioh2/archive/load_inf_00.bin",           CWD_, ROOT, 1, 2, "全斜杠 + load_inf" },
    { L"archive\\..\\archive\\load_inf_00.bin",            CWD_, ROOT, 1, 2, "段内 .. 折叠" },
    { L"Q:\\Games\\Nioh2\\archive\\..\\archive\\archive_00.lnk", CWD_, ROOT, 1, 0, "绝对路径里的 .." },
    { L"..\\Nioh2\\archive\\archive_00.lnk",               CWD_, ROOT, 1, 0, "前导 ..\\ 再折回" },
    { L"archive\\archive_00.lnk.",                         CWD_, ROOT, 1, 0, "末段尾随点（Win32 语义）" },
    { L"archive\\archive_00.lnk   ",                       CWD_, ROOT, 1, 0, "末段尾随空格" },
    { L"Q:\\Games\\Nioh2\\archive\\archive_00.lnk\\",      CWD_, ROOT, 1, 0, "尾随分隔符" },
    { L"archive\\LFM_ORDER_00.bin",                        CWD_, ROOT, 1, 1, "lfm_order 大小写" },
    { L"ARCHIVE\\load_inf_00.bin",                         CWD_, ROOT, 1, 2, "父目录大写" },

    /* ---- 应当放行（反例） ---- */
    { L"mods\\" RD_PACK_NAME_W L"\\archive\\archive_00.lnk", CWD_, ROOT, 0, 0, "自己的包目录（相对）" },
    { L"Q:\\Games\\Nioh2\\mods\\" RD_PACK_NAME_W L"\\archive\\load_inf_00.bin", CWD_, ROOT, 0, 0, "自己的包目录（绝对）" },
    { L"Q:\\Games\\Nioh2\\mods\\OtherPack\\archive\\archive_00.lnk",      CWD_, ROOT, 0, 0, "别的 mods 包的 lnk" },
    { L"mods\\OtherPack\\archive\\lfm_order_00.bin",       CWD_, ROOT, 0, 0, "别的 mods 包（相对）" },
    { L"Q:\\Other\\archive\\archive_00.lnk",               CWD_, ROOT, 0, 0, "别处的同名 archive 目录" },
    { L"\\\\server\\share\\archive\\archive_00.lnk",       CWD_, ROOT, 0, 0, "UNC 别的机器" },
    { L"\\\\?\\UNC\\server\\share\\archive\\archive_00.lnk", CWD_, ROOT, 0, 0, "\\\\?\\UNC 前缀" },
    { L"archive\\archive_01.lnk",                          CWD_, ROOT, 0, 0, "同目录不同文件" },
    { L"archive\\load_inf_01.bin",                         CWD_, ROOT, 0, 0, "同目录不同文件 2" },
    { L"archive\\archive_00.lnk.exe",                      CWD_, ROOT, 0, 0, "长尾伪装" },
    { L"archive00\\archive_00.lnk",                        CWD_, ROOT, 0, 0, "父目录近似名" },
    { L"xarchive\\archive_00.lnk",                         CWD_, ROOT, 0, 0, "父目录前缀名" },
    { L"archive\\sub\\archive_00.lnk",                     CWD_, ROOT, 0, 0, "父目录是 sub 不是 archive" },
    { L"\\archive\\archive_00.lnk",                        CWD_, ROOT, 0, 0, "盘根相对（Q:\\archive，不是游戏根）" },
    { L"..\\..\\..\\archive\\archive_00.lnk",              CWD_, ROOT, 0, 0, ".. 越过盘根后钳制" },
    { L"archive\\..\\..\\archive\\archive_00.lnk",         CWD_, ROOT, 0, 0, ".. 弹出到上层再进别的 archive" },
    { L"Q:\\Games\\Nioh2\\archive\\archive_00.lnk:zone",   CWD_, ROOT, 0, 0, "NTFS 备用数据流（不做特判）" },
    { L"",                                                  CWD_, ROOT, 0, 0, "空串" },
    { L"archive\\",                                        CWD_, ROOT, 0, 0, "只有目录" },
    { L"Q:\\Games\\Nioh2\\archive",                        CWD_, ROOT, 0, 0, "父目录本身" },

    /* ---- 子目录/长输入仍要命中 ---- */
    { L".\\.\\.\\.\\.\\.\\.\\.\\.\\.\\.\\archive\\archive_00.lnk", CWD_, ROOT, 1, 0, "多次 .\\ 噪声" },
    { L"Q:\\Games\\Nioh2\\archive\\archive_00.lnk ",       CWD_, ROOT, 1, 0, "绝对+尾随空格" },
};

typedef struct { unsigned long access, disp, flags; int ok; const char* note; } FlagCase;

static const FlagCase g_flags[] = {
    { 0x80000000u,                        3, 0,          1, "GENERIC_READ + OPEN_EXISTING" },
    { 0x80000000u | 0x00000080u,          3, 0,          1, "读 + READ_ATTRIBUTES" },
    { 0x80000000u | 0x40000000u,          3, 0,          0, "带 GENERIC_WRITE" },
    { 0x10000000u,                        3, 0,          0, "GENERIC_ALL" },
    { 0x80000000u,                        1, 0,          0, "CREATE_NEW" },
    { 0x80000000u,                        4, 0,          0, "OPEN_ALWAYS" },
    { 0x80000000u,                        2, 0,          0, "CREATE_ALWAYS" },
    { 0x80000000u,                        3, 0x04000000u, 0, "FILE_FLAG_DELETE_ON_CLOSE" },
    { 0x00000000u,                        3, 0,          0, "只查属性（无读权限）" },
    { 0x80000000u | 0x00010000u,          3, 0,          0, "带 DELETE" },
};

typedef struct { const char* text; const char* key; int found; const char* val; } CfgCase;

static const CfgCase g_cfg[] = {
    { "redirect=0\n",                          "redirect", 1, "0" },
    { "redirect=1\r\n; comment\r\nmode=both\n", "mode",    1, "both" },
    { "# head\n  redirect =  1  \n",           "redirect", 1, "1" },
    { "pack=" RD_PACK_NAME "\n",                "pack",    1, RD_PACK_NAME },
    { "a=1\nb=2\n",                            "zzz",     0, "" },
};

/* ===================== [1] 打靶 ===================== */
static void run_cases(void)
{
    size_t i;
    wchar_t* scratch = (wchar_t*)malloc(sizeof(wchar_t) * RD_MAX_PATH);
    wchar_t  tgt[RD_MAX_PATH];
    printf("\n[1] 路径判定打靶（%d 条）\n", (int)(sizeof(g_cases) / sizeof(g_cases[0])));
    for (i = 0; i < sizeof(g_cases) / sizeof(g_cases[0]); i++) {
        const Case* c = &g_cases[i];
        int idx = -1;
        int r = rd_decide(c->in, c->cwd, c->root, SELF, MODS,
                          tgt, RD_MAX_PATH, scratch, RD_MAX_PATH, &idx, NULL, 0);
        char what[256];
        sprintf_s(what, sizeof(what), "%s", c->note);
        if (c->hit) {
            if (r == RD_HIT && idx == c->idx) {
                ok(what, u8(tgt, 0));
            } else {
                char got[128], want[128];
                sprintf_s(got, sizeof(got), "r=%d idx=%d", r, idx);
                sprintf_s(want, sizeof(want), "r=1 idx=%d", c->idx);
                bad(what, got, want);
            }
        } else {
            if (r == RD_MISS) ok(what, "放行");
            else {
                char got[128];
                sprintf_s(got, sizeof(got), "r=%d idx=%d in=%s", r, idx, u8(c->in, 1));
                bad(what, got, "r=0 放行");
            }
        }
    }
    free(scratch);
}

static void run_flags(void)
{
    size_t i;
    printf("\n[2] 打开方式判定（%d 条）\n", (int)(sizeof(g_flags) / sizeof(g_flags[0])));
    for (i = 0; i < sizeof(g_flags) / sizeof(g_flags[0]); i++) {
        const FlagCase* f = &g_flags[i];
        int r = rd_flags_ok(f->access, f->disp, f->flags);
        char what[256];
        sprintf_s(what, sizeof(what), "%s", f->note);
        if (r == f->ok) ok(what, f->ok ? "参与重定向" : "放行");
        else bad(what, r ? "1" : "0", f->ok ? "1" : "0");
    }
}

static void run_cfg(void)
{
    size_t i;
    printf("\n[3] 配置解析（%d 条）\n", (int)(sizeof(g_cfg) / sizeof(g_cfg[0])));
    for (i = 0; i < sizeof(g_cfg) / sizeof(g_cfg[0]); i++) {
        const CfgCase* c = &g_cfg[i];
        char v[256] = { 0 };
        int got = rd_cfg_get(c->text, c->key, v, sizeof(v));
        char what[256];
        sprintf_s(what, sizeof(what), "%s ← %s", c->key, c->text);
        {
            size_t k;
            for (k = 0; what[k]; k++) if (what[k] == '\r' || what[k] == '\n') what[k] = ' ';
        }
        if (c->found) {
            if (got && strcmp(v, c->val) == 0) ok(what, v);
            else bad(what, got ? v : "(未命中)", c->val);
        } else {
            if (!got) ok(what, "未命中（正确）");
            else bad(what, v, "(未命中)");
        }
    }
}

/* ===================== [2b] CreateFile2 参数形态 =====================
 * 与 W 的差异只在这几处：路径仍是 LPCWSTR；处置值在第 4 参；FILE_FLAG_* 在
 * pCreateExParams->dwFileFlags（可为 NULL）；CREATE_ALWAYS/OPEN_ALWAYS 会建文件。
 * 判定本体共用 rd_flags_ok（本段就是在证明「没有第二份实现」）。 */
typedef struct { unsigned long access, disp, ext, ok; const char* note; } Flag2Case;

static const Flag2Case g_flags2[] = {
    { 0x80000000u,               3,                  0,          1, "GR + OPEN_EXISTING + ext=NULL" },
    { 0x80000000u,               3,                  0x02000000u,1, "ext.dwFileFlags=BACKUP_SEMANTICS" },
    { 0x80000000u,               3,                  0x20000000u,1, "ext.dwFileFlags=NO_BUFFERING" },
    { 0x80000000u,               3 | 0x20000000u,    0,          1, "标志误塞进处置参数（低4位=3）" },
    { 0x80000000u,               3,                  0x04000000u,0, "ext 里带 DELETE_ON_CLOSE" },
    { 0x80000000u,               3 | 0x04000000u,    0,          0, "处置参数里带 DELETE_ON_CLOSE" },
    { 0x80000000u,               4,                  0,          0, "OPEN_ALWAYS（会建文件）" },
    { 0x80000000u,               2,                  0,          0, "CREATE_ALWAYS（会建文件）" },
    { 0x80000000u,               5,                  0,          0, "TRUNCATE_EXISTING" },
    { 0x80000000u,               1,                  0,          0, "CREATE_NEW" },
    { 0x80000000u | 0x40000000u, 3,                  0,          0, "带 GENERIC_WRITE" },
    { 0x00000000u,               3,                  0,          0, "只查属性（access=0）" },
};

static void run_cf2(void)
{
    size_t i;
    wchar_t* scratch = (wchar_t*)malloc(sizeof(wchar_t) * RD_MAX_PATH);
    wchar_t  tgt[RD_MAX_PATH];
    int idx = -1, r;

    printf("\n[2b] CreateFile2 参数形态（%d 条）\n",
           (int)(sizeof(g_flags2) / sizeof(g_flags2[0])) + 5);

    for (i = 0; i < sizeof(g_flags2) / sizeof(g_flags2[0]); i++) {
        const Flag2Case* f = &g_flags2[i];
        int got = rd_flags_ok2(f->access, f->disp, f->ext);
        char what[256];
        sprintf_s(what, sizeof(what), "CF2 %s", f->note);
        if (got == f->ok) ok(what, f->ok ? "参与重定向" : "放行");
        else bad(what, got ? "1" : "0", f->ok ? "1" : "0");
    }

    /* rd_cf2_ext_flags：属性字段不是标志、dwSize 不足不读、NULL 当没有 */
    {
        RdCf2Params p;
        unsigned long v;
        memset(&p, 0, sizeof(p));
        v = rd_cf2_ext_flags(NULL);
        if (v == 0) ok("CF2 ext=NULL → 无标志", "0"); else bad("CF2 ext=NULL → 无标志", "非0", "0");

        p.dwSize = 12; p.dwFileAttributes = 0x80; p.dwFileFlags = 0;
        v = rd_cf2_ext_flags(&p);
        if (v == 0) ok("CF2 dwFileAttributes=0x80 不算 FILE_FLAG_*", "0");
        else bad("CF2 dwFileAttributes 不算标志", "非0", "0");

        p.dwFileAttributes = 0; p.dwFileFlags = 0x04000000u;
        v = rd_cf2_ext_flags(&p);
        if (v == 0x04000000u) ok("CF2 dwFileFlags=DELETE_ON_CLOSE 取出", "0x04000000");
        else bad("CF2 dwFileFlags=DELETE_ON_CLOSE 取出", "取错", "0x04000000");

        p.dwSize = 8;                      /* 调用方只给了到 dwFileAttributes 的大小 */
        v = rd_cf2_ext_flags(&p);
        if (v == 0) ok("CF2 dwSize=8 → 不读未提供的 dwFileFlags", "0");
        else bad("CF2 dwSize=8 → 不读", "非0", "0");
    }

    /* 路径参数是 LPCWSTR ⇒ 与 W 走同一条 rd_decide（不是第二套匹配逻辑） */
    r = rd_decide(L"archive\\archive_00.lnk", CWD_, ROOT, SELF, MODS,
                  tgt, RD_MAX_PATH, scratch, RD_MAX_PATH, &idx, NULL, 0);
    if (r == RD_HIT && idx == 0) ok("CF2 路径=LPCWSTR → 同一条判定链", u8(tgt, 0));
    else bad("CF2 路径=LPCWSTR → 同一条判定链", "未命中", "命中 idx=0");

    free(scratch);
}

/* ===================== [3b] 数据闸门 3/3（初始化期） =====================
 * 位图喂进去，四种「件数」组合全覆盖：0/3、1/3（三种排法）、2/3（三种排法）、3/3。
 * 契约：返回不是 RD_GATE_OK 时，调用方**一个槽都不许写**（rd_init 里就是直接 return）。 */
typedef struct { int mask; int rc; int have; int missMask; const char* note; } GateCase;

static const GateCase g_gate[] = {
    { 0,   RD_GATE_NONE,    0, 7, "0/3 一件都没拷" },
    { 1,   RD_GATE_PARTIAL, 1, 6, "1/3 只拷了 archive_00.lnk" },
    { 2,   RD_GATE_PARTIAL, 1, 5, "1/3 只拷了 lfm_order_00.bin" },
    { 4,   RD_GATE_PARTIAL, 1, 3, "1/3 只拷了 load_inf_00.bin" },
    { 3,   RD_GATE_PARTIAL, 2, 4, "2/3 缺 load_inf_00.bin" },
    { 5,   RD_GATE_PARTIAL, 2, 2, "2/3 缺 lfm_order_00.bin" },
    { 6,   RD_GATE_PARTIAL, 2, 1, "2/3 缺 archive_00.lnk" },
    { 7,   RD_GATE_OK,      3, 0, "3/3 齐" },
    { 0xFF,RD_GATE_OK,      3, 0, "高位噪声不影响（只看 3 个白名单位）" },
};

static void run_gate(void)
{
    size_t i;
    printf("\n[3b] 数据闸门 3/3（%d 条）\n", (int)(sizeof(g_gate) / sizeof(g_gate[0])));
    if (RD_GATE_ALL_MASK == 7) ok("RD_GATE_ALL_MASK == 0x7（三件）", "7");
    else bad("RD_GATE_ALL_MASK", "≠7", "7");

    for (i = 0; i < sizeof(g_gate) / sizeof(g_gate[0]); i++) {
        const GateCase* c = &g_gate[i];
        int have = -1, miss = -1;
        int rc = rd_gate(c->mask, &have, &miss);
        char what[256];
        sprintf_s(what, sizeof(what), "闸门 %s", c->note);
        if (rc == c->rc && have == c->have && miss == c->missMask) {
            char d[96];
            sprintf_s(d, sizeof(d), "rc=%d 件=%d 缺掩码=0x%X", rc, have, miss);
            ok(what, d);
        } else {
            char got[128], want[128];
            sprintf_s(got, sizeof(got), "rc=%d 件=%d 缺=0x%X", rc, have, miss);
            sprintf_s(want, sizeof(want), "rc=%d 件=%d 缺=0x%X", c->rc, c->have, c->missMask);
            bad(what, got, want);
        }
    }
}


/* ===================== [4] 与 GetFullPathNameW 差分 ===================== */
static void run_diff(void)
{
    static const wchar_t* inputs[] = {
        L"archive\\archive_00.lnk",
        L"a\\\\b\\c",
        L"a/b/c",
        L".\\x\\y",
        L"a\\..\\b",
        L"..\\..\\z",
        L"Q:\\Games\\Nioh2\\archive\\archive_00.lnk",
    };
    wchar_t cwd[RD_MAX_PATH];
    wchar_t win[RD_MAX_PATH];
    wchar_t mine[RD_MAX_PATH];
    wchar_t* scratch = (wchar_t*)malloc(sizeof(wchar_t) * RD_MAX_PATH);
    size_t i;
    int n = (int)(sizeof(inputs) / sizeof(inputs[0]));

    printf("\n[4] 归一化差分：rd_normalize vs Win32 GetFullPathNameW（%d 条）\n", n);
    if (!GetCurrentDirectoryW(RD_MAX_PATH, cwd)) { bad("取 CWD", "失败", "成功"); free(scratch); return; }

    for (i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
        DWORD wl = GetFullPathNameW(inputs[i], RD_MAX_PATH, win, NULL);
        int   r  = rd_normalize(inputs[i], cwd, mine, RD_MAX_PATH, scratch, RD_MAX_PATH);
        char what[512];
        sprintf_s(what, sizeof(what), "%s", u8(inputs[i], 0));
        if (wl == 0 || wl >= RD_MAX_PATH) { bad(what, "GetFullPathNameW 失败", "成功"); continue; }
        if (r != RD_HIT) { bad(what, "rd_normalize 失败", "成功"); continue; }
        if (_wcsicmp(win, mine) == 0) {
            ok(what, u8(mine, 1));
        } else {
            char got[2048], want[2048];
            sprintf_s(got, sizeof(got), "%s", u8(mine, 1));
            sprintf_s(want, sizeof(want), "%s", u8(win, 2));
            bad(what, got, want);
        }
    }
    free(scratch);
}

/* ===================== [5] 假目录树整合（全程在本目录内） ===================== */
static const wchar_t* kFakeRoot  = L"_fake\\game";
static const wchar_t* kFakeVan   = L"_fake\\game\\archive";
static const wchar_t* kFakeSelf  = L"_fake\\game\\mods\\" RD_PACK_NAME_W;
static const wchar_t* kFakeMod   = L"_fake\\game\\mods\\" RD_PACK_NAME_W L"\\archive";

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
    int n;
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(h, out, (DWORD)cap - 1, &rd, NULL)) { CloseHandle(h); return 0; }
    CloseHandle(h);
    n = (int)rd;
    out[n] = 0;
    return 1;
}

static void ensure_dir(const wchar_t* rel)
{
    wchar_t full[RD_MAX_PATH];
    wchar_t cwd[RD_MAX_PATH];
    if (!GetCurrentDirectoryW(RD_MAX_PATH, cwd)) return;
    _snwprintf_s(full, RD_MAX_PATH, _TRUNCATE, L"%s\\%s", cwd, rel);
    _wmkdir(full);
}

static void run_fs(void)
{
    wchar_t cwd[RD_MAX_PATH], root[RD_MAX_PATH], selfroot[RD_MAX_PATH], mods[RD_MAX_PATH];
    wchar_t tgt[RD_MAX_PATH];
    wchar_t* scratch = (wchar_t*)malloc(sizeof(wchar_t) * RD_MAX_PATH);
    char buf[256];
    int idx = -1, r, i;

    printf("\n[5] 假目录树整合（全在 .\\_fake 内，不碰游戏）\n");
    if (!GetCurrentDirectoryW(RD_MAX_PATH, cwd)) { bad("取 CWD", "失败", "成功"); free(scratch); return; }

    ensure_dir(L"_fake");
    ensure_dir(L"_fake\\game");
    ensure_dir(kFakeVan);
    ensure_dir(L"_fake\\game\\mods");
    ensure_dir(kFakeSelf);
    ensure_dir(kFakeMod);

    _snwprintf_s(root,     RD_MAX_PATH, _TRUNCATE, L"%s\\%s", cwd, kFakeRoot);
    _snwprintf_s(selfroot, RD_MAX_PATH, _TRUNCATE, L"%s\\%s", cwd, kFakeSelf);
    _snwprintf_s(mods,     RD_MAX_PATH, _TRUNCATE, L"%s\\%s", cwd, kFakeMod);

    /* 原版侧 = "VANILLA"，我们的副本 = "MODPACK"：读到的字节能直接指认来源 */
    for (i = 0; i < RD_TARGET_COUNT; i++) {
        wchar_t p[RD_MAX_PATH];
        rd_target_path(mods, i, p, RD_MAX_PATH);            /* 借用拼路径，先拼到 mods */
        write_text(p, "MODPACK");
    }
    /* 原版侧单独拼（上面的 rd_target_path 只拼 mods 目录） */
    {
        static const wchar_t* names[3] = { L"archive_00.lnk", L"lfm_order_00.bin", L"load_inf_00.bin" };
        for (i = 0; i < 3; i++) {
            wchar_t p[RD_MAX_PATH];
            _snwprintf_s(p, RD_MAX_PATH, _TRUNCATE, L"%s\\%s\\%s", cwd, kFakeVan, names[i]);
            write_text(p, "VANILLA");
        }
    }

    /* 1) 相对路径判定 → 目标路径 → 真读文件 → 内容必须来自副本 */
    SetCurrentDirectoryW(root);
    for (i = 0; i < RD_TARGET_COUNT; i++) {
        wchar_t rel[RD_MAX_PATH];
        wchar_t cur[RD_MAX_PATH];
        _snwprintf_s(rel, RD_MAX_PATH, _TRUNCATE, L"archive\\%s", RD_NAMES[i]);
        GetCurrentDirectoryW(RD_MAX_PATH, cur);
        r = rd_decide(rel, cur, root, selfroot, mods, tgt, RD_MAX_PATH, scratch, RD_MAX_PATH, &idx, NULL, 0);
        {
            char what[256];
            sprintf_s(what, sizeof(what), "相对打开 archive\\%s", u8(RD_NAMES[i], 0));
            if (r == RD_HIT && idx == i) ok(what, u8(tgt, 1));
            else { bad(what, "未命中", "命中"); continue; }
        }
        if (read_text(tgt, buf, sizeof(buf)) && strcmp(buf, "MODPACK") == 0) {
            char what[256];
            sprintf_s(what, sizeof(what), "读回内容来自副本 %s", u8(RD_NAMES[i], 0));
            ok(what, buf);
        } else {
            char what[256];
            sprintf_s(what, sizeof(what), "读回内容来自副本 %s", u8(RD_NAMES[i], 0));
            bad(what, buf, "MODPACK");
        }
    }

    /* 2) 目标文件不存在 → 判定仍命中，但存在性检查（=hook 里的 MISS 分支）为假 */
    {
        wchar_t p[RD_MAX_PATH];
        wchar_t cur[RD_MAX_PATH];
        DWORD attr;
        rd_target_path(mods, 1, p, RD_MAX_PATH);
        DeleteFileW(p);
        GetCurrentDirectoryW(RD_MAX_PATH, cur);
        r = rd_decide(L"archive\\lfm_order_00.bin", cur, root, selfroot, mods,
                      tgt, RD_MAX_PATH, scratch, RD_MAX_PATH, &idx, NULL, 0);
        attr = GetFileAttributesW(tgt);
        if (r == RD_HIT && attr == INVALID_FILE_ATTRIBUTES) ok("目标缺失 → hook 走 REDIRECT MISS 回落", u8(tgt, 3));
        else bad("目标缺失 → 应回落", "命中且存在", "命中但不存在");
    }

    /* 3) 原版侧必须一个字节没被我们改过（= 我们的副本策略不碰原版） */
    {
        wchar_t p[RD_MAX_PATH];
        _snwprintf_s(p, RD_MAX_PATH, _TRUNCATE, L"%s\\%s\\archive_00.lnk", cwd, kFakeVan);
        if (read_text(p, buf, sizeof(buf)) && strcmp(buf, "VANILLA") == 0) ok("原版侧未被改写", buf);
        else bad("原版侧未被改写", buf, "VANILLA");
    }

    SetCurrentDirectoryW(cwd);
    free(scratch);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    printf("==== E4q-R1 重定向层离线自检 ====\n");
    printf("纯函数级打靶 + Win32 差分 + 假目录树整合；不接触游戏进程/游戏目录。\n");

    run_cases();
    run_flags();
    run_cf2();
    run_cfg();
    run_gate();
    run_diff();
    run_fs();

    printf("\n==== 合计：PASS %d / FAIL %d（用例 %d 条）====\n", g_pass, g_fail, g_case);
    printf("%s\n", g_fail == 0 ? "ALL PASS" : "HAS FAILURE");
    return g_fail == 0 ? 0 : 1;
}
