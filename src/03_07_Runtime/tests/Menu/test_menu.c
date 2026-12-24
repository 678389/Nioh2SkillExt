// ============================================================================
//  test_menu.c  --  Nioh2Menu.asi 的离线单元测试（不需要游戏）
//
//  用合成的假菜单对象复刻 archive_07 里一个武器条目的真实形状：
//    5 个组 COMMON(3 行) / SECRET(0 行) / UPPER(5 行) / MIDDLE(8 行) / LOWER(9 行)
//    总行数 25，行 0x10 B {context 串指针, key 串指针}
//
//  验证的是「A 块」最容易炸的几个点：
//    1 克隆出来的新菜单：总行数 +3N、三个架势组各 +N、COMMON/SECRET 不动
//    2 原菜单对象 0x470 字节与原材料**一个字节都没变**（快照对比）
//    3 老行按组原样搬到新位置（浅拷贝，指针值不变）
//    4 新行的 context 指向原生组名串、key 指向我们给的键名串
//    5 第二次调用命中缓存（返回同一个指针，不再分配）
//    6 幂等闸：行里已有 DOWN_TRIANGLE -> 拒绝，返回原菜单
//    7 schema 闸：组数 0 / 总行数 0xFF / 只有 2 个架势组 / 行数之和不等 -> 全部拒绝
//    8 weaponType 未知（0x0F / 0xFFFFFFFF）-> 走 15 号缓存槽照样加行（v2 改动：
//      我们不知道那个函数参数里哪个是 weapon，schema 闸已经足够保护）
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>

#define MENU_SIZE        0x470u
#define MENU_RC_OFF      0x468u
#define RC_GROUPCNT_OFF  0x04u
#define RC_TOTALROW_OFF  0x08u
#define RC_GROUPS_OFF    0x18u
#define GRP_SIZE         0x18u
#define GRP_NAME_OFF     0x00u
#define GRP_ROWS_OFF     0x08u
#define GRP_CNT_OFF      0x10u
#define ROW_SIZE         0x10u

extern void  Nioh2Menu_TestInit(const char* logPath, const char* keyName, const char* label,
                                const unsigned* ids, int nIds);
extern void* Nioh2Menu_TestExtend(void* menu, unsigned wt);
extern int   Nioh2Menu_TestRejects(void);
extern int   Nioh2Menu_TestExtended(void);
extern int   Nioh2Menu_TestShape(void* rc);
extern int   Nioh2Menu_TestMenuShape(void* menu);
extern int   Nioh2Menu_TestIsClone(void* p);
extern unsigned Nioh2Menu_TestPickWeapon(void* a, void* b, void* c);
extern int   Nioh2Menu_TestIsOurRow(unsigned long long p);
extern unsigned long long Nioh2Menu_TestRC(void* menu);
extern int   Nioh2Menu_TestOurRowCount(void);
extern unsigned long long Nioh2Menu_TestOurRowAt(int i);
extern int   Nioh2Menu_TestDumpRow(unsigned long long p);
extern void  Nioh2Menu_TestSetDump(int v);
extern int   Nioh2Menu_TestGetDump(void);
extern void  Nioh2Menu_TestSetCtx(unsigned long long rdi, unsigned edx, unsigned esi);
extern void* Nioh2Menu_TestProbe(void);
extern unsigned Nioh2Menu_TestLbRowId(void);
// 2026-10-29 修 AV 新增的可测入口
extern int   Nioh2Menu_TestCanonPtr(unsigned long long p);
extern int   Nioh2Menu_TestKnownLabelId(unsigned id);
extern int   Nioh2Menu_TestPlausibleRow(unsigned long long p);
extern unsigned long long Nioh2Menu_TestSafeReadQword(unsigned long long p, int* ok);
extern unsigned Nioh2Menu_TestWhitelistCount(void);
extern unsigned Nioh2Menu_TestWhitelistAt(unsigned i);
extern int   Nioh2Menu_TestSehRawRead(unsigned long long p, unsigned long long* out);
extern int   Nioh2Menu_TestSetBase(unsigned long long base, unsigned long long size);

static int g_pass = 0, g_fail = 0;

static void Check(int cond, const char* what)
{
    if (cond) { ++g_pass; printf("  PASS  %s\n", what); }
    else      { ++g_fail; printf("  FAIL  %s\n", what); }
}

static char g_common[] = "COMMON";
static char g_secret[] = "SECRET";
static char g_upper[]  = "UPPER";
static char g_middle[] = "MIDDLE";
static char g_lower[]  = "LOWER";

static char k_lt[]  = "LAST_TRIANGLE";
static char k_lg[]  = "LONG_TRIANGLE";
static char k_gt[]  = "GUARD_TRIANGLE";
static char k_bt[]  = "BACK_TRIANGLE";
static char k_jg[]  = "JUST_GUARD";
static char k_du[]  = "DUP_TRIANGLE";          /* 只为把 8 行填满 */
static char k_our[] = "DOWN_TRIANGLE";         /* 我们要加的键名 */

typedef struct {
    unsigned char* menu;      /* 0x470 */
    unsigned char* rc;
    unsigned char* rows;      /* 行区 */
    unsigned       gc;
    unsigned       total;
} Fake;

/* 造一个假菜单：每个组按 counts[] 填行，键名轮流取上面那 5 个 */
static Fake BuildFake(const unsigned* counts, unsigned gc, unsigned totalRows)
{
    Fake f;
    unsigned i, k, r = 0;
    unsigned long long rcBytes, rowsBytes;

    f.gc = gc;
    f.total = totalRows;

    f.menu = (unsigned char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, MENU_SIZE);
    rcBytes = (unsigned long long)(RC_GROUPS_OFF + gc * GRP_SIZE);
    rowsBytes = (unsigned long long)totalRows * ROW_SIZE;
    f.rc = (unsigned char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, rcBytes);
    f.rows = (unsigned char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, rowsBytes ? rowsBytes : 16);

    *(unsigned*)(f.rc + RC_GROUPCNT_OFF) = gc;
    *(unsigned*)(f.rc + RC_TOTALROW_OFF) = totalRows;

    for (i = 0; i < gc; ++i)
    {
        unsigned char* g = f.rc + RC_GROUPS_OFF + i * GRP_SIZE;
        unsigned char* namep;
        unsigned cnt = (i < 5) ? counts[i] : 0;
        if (i == 0) namep = (unsigned char*)g_common;
        else if (i == 1) namep = (unsigned char*)g_secret;
        else if (i == 2) namep = (unsigned char*)g_upper;
        else if (i == 3) namep = (unsigned char*)g_middle;
        else if (i == 4) namep = (unsigned char*)g_lower;
        else namep = (unsigned char*)g_secret;

        *(unsigned long long*)(g + GRP_NAME_OFF) = (unsigned long long)namep;
        *(unsigned long long*)(g + GRP_ROWS_OFF) = (unsigned long long)(f.rows + (unsigned long long)r * ROW_SIZE);
        *(unsigned*)(g + GRP_CNT_OFF) = cnt;

        for (k = 0; k < cnt; ++k)
        {
            unsigned char* row = f.rows + (unsigned long long)(r + k) * ROW_SIZE;
            unsigned char* keyp;
            switch ((r + k) % 6)
            {
            case 0: keyp = (unsigned char*)k_lt; break;
            case 1: keyp = (unsigned char*)k_lg; break;
            case 2: keyp = (unsigned char*)k_gt; break;
            case 3: keyp = (unsigned char*)k_bt; break;
            case 4: keyp = (unsigned char*)k_jg; break;
            default: keyp = (unsigned char*)k_du; break;
            }
            *(unsigned long long*)(row + 0x00) = (unsigned long long)namep;
            *(unsigned long long*)(row + 0x08) = (unsigned long long)keyp;
        }
        r += cnt;
    }
    *(unsigned long long*)(f.menu + MENU_RC_OFF) = (unsigned long long)f.rc;
    return f;
}

static unsigned GrpCount(Fake* f, unsigned i)
{
    return *(unsigned*)(f->rc + RC_GROUPS_OFF + i * GRP_SIZE + GRP_CNT_OFF);
}
static unsigned long long GrpRows(Fake* f, unsigned i)
{
    return *(unsigned long long*)(f->rc + RC_GROUPS_OFF + i * GRP_SIZE + GRP_ROWS_OFF);
}
static unsigned GrpStance(unsigned char* rc, unsigned i)
{
    unsigned char* g = rc + RC_GROUPS_OFF + i * GRP_SIZE;
    unsigned long long n = *(unsigned long long*)(g + GRP_NAME_OFF);
    const char* s = (const char*)n;
    if (s[0] == 'U') return 0;
    if (s[0] == 'M') return 1;
    if (s[0] == 'L') return 2;
    return 0xFF;
}

static int RowEq(unsigned long long a, unsigned long long b)
{
    return *(unsigned long long*)a == *(unsigned long long*)b &&
           *(unsigned long long*)(a + 8) == *(unsigned long long*)(b + 8);
}

int main(int argc, char** argv)
{
    unsigned ids[3] = { 0x2C1339, 0x32E138, 0x32E139 };
    unsigned counts[5] = { 3, 0, 5, 8, 9 };
    const char* logPath = (argc > 1) ? argv[1] : "test_menu.log";
    Fake f;
    unsigned char* snapMenu;
    unsigned char* snapRC;
    unsigned long long rcBytes, rowsBytes;
    void* out;
    void* out2;
    unsigned i, k;
    int rej0;

    Nioh2Menu_TestInit(logPath, k_our, "TEST-LB+B", ids, 3);

    printf("== T1 正常加行（25 行 -> 28 行，每组 +1）==\n");
    f = BuildFake(counts, 5, 25);
    rcBytes = (unsigned long long)(RC_GROUPS_OFF + 5 * GRP_SIZE);
    rowsBytes = 25ull * ROW_SIZE;
    snapMenu = (unsigned char*)HeapAlloc(GetProcessHeap(), 0, MENU_SIZE);
    snapRC = (unsigned char*)HeapAlloc(GetProcessHeap(), 0, rcBytes);
    memcpy(snapMenu, f.menu, MENU_SIZE);
    memcpy(snapRC, f.rc, rcBytes);

    out = Nioh2Menu_TestExtend(f.menu, 0);
    Check(out != 0, "返回非空");
    Check(out != f.menu, "返回的是克隆体（不是原菜单）");
    Check(memcmp(snapMenu, f.menu, MENU_SIZE) == 0, "原菜单 0x470 字节一个字节都没改");
    Check(memcmp(snapRC, f.rc, rcBytes) == 0, "原行容器（头+组表）一个字节都没改");

    if (out && out != f.menu)
    {
        unsigned char* nm = (unsigned char*)out;
        unsigned char* nrc = (unsigned char*)(*(unsigned long long*)(nm + MENU_RC_OFF));
        Check(nrc != 0 && nrc != f.rc, "新菜单指向新的行容器");
        if (nrc)
        {
            Check(*(unsigned*)(nrc + RC_TOTALROW_OFF) == 28, "新总行数 = 28 (25+3)");
            Check(*(unsigned*)(nrc + RC_GROUPCNT_OFF) == 5, "组数仍是 5");
            for (i = 0; i < 5; ++i)
            {
                unsigned want = counts[i] + (GrpStance(nrc, i) != 0xFF ? 1u : 0u);
                char msg[128];
                sprintf_s(msg, sizeof(msg), "组[%u] 行数 %u -> %u", i, counts[i], want);
                Check(*(unsigned*)(nrc + RC_GROUPS_OFF + i * GRP_SIZE + GRP_CNT_OFF) == want, msg);
            }
            /* 老行按组原样搬过去 */
            for (i = 0; i < 5; ++i)
            {
                unsigned long long oldRows = GrpRows(&f, i);
                unsigned long long newRows = *(unsigned long long*)(nrc + RC_GROUPS_OFF + i * GRP_SIZE + GRP_ROWS_OFF);
                int same = 1;
                for (k = 0; k < counts[i]; ++k)
                    if (!RowEq(oldRows + k * ROW_SIZE, newRows + k * ROW_SIZE)) same = 0;
                Check(same, "老行按组原样浅拷贝（指针值不变）");
            }
            /* 新行检查：三个架势组的最后一行 */
            for (i = 2; i < 5; ++i)
            {
                unsigned cnt = counts[i];
                unsigned long long newRows = *(unsigned long long*)(nrc + RC_GROUPS_OFF + i * GRP_SIZE + GRP_ROWS_OFF);
                unsigned long long row = newRows + (unsigned long long)cnt * ROW_SIZE;
                const char* ctx = *(const char**)row;
                const char* key = *(const char**)(row + 8);
                char msg[160];
                sprintf_s(msg, sizeof(msg), "增行[组 %u] context=组名(%s) key=%s", i, ctx, key);
                Check(strcmp(ctx, i == 2 ? "UPPER" : i == 3 ? "MIDDLE" : "LOWER") == 0 &&
                      strcmp(key, "DOWN_TRIANGLE") == 0, msg);
            }
        }
    }

    printf("== T2 缓存（同对象再调一次不重新分配）==\n");
    out2 = Nioh2Menu_TestExtend(f.menu, 0);
    Check(out2 == out, "第二次调用返回同一个克隆体指针");

    printf("== T3 幂等闸（行里已经有 DOWN_TRIANGLE）==\n");
    {
        Fake g = BuildFake(counts, 5, 25);
        /* 把 UPPER 的第一行 key 换成我们的键名 */
        unsigned long long rows = GrpRows(&g, 2);
        *(unsigned long long*)(rows + 8) = (unsigned long long)k_our;
        rej0 = Nioh2Menu_TestRejects();
        out = Nioh2Menu_TestExtend(g.menu, 1);
        Check(out == g.menu, "拒绝扩展：返回原菜单");
        Check(Nioh2Menu_TestRejects() == rej0 + 1, "拒绝计数 +1");
        HeapFree(GetProcessHeap(), 0, g.menu);
        HeapFree(GetProcessHeap(), 0, g.rc);
        HeapFree(GetProcessHeap(), 0, g.rows);
    }

    printf("== T4 schema 闸 ==\n");
    {
        /* a) 组数 0 */
        Fake a = BuildFake(counts, 5, 25);
        *(unsigned*)(a.rc + RC_GROUPCNT_OFF) = 0;
        rej0 = Nioh2Menu_TestRejects();
        Check(Nioh2Menu_TestExtend(a.menu, 2) == a.menu, "组数 0 -> 拒绝");
        Check(Nioh2Menu_TestRejects() == rej0 + 1, "拒绝计数 +1（组数 0）");
        HeapFree(GetProcessHeap(), 0, a.menu); HeapFree(GetProcessHeap(), 0, a.rc); HeapFree(GetProcessHeap(), 0, a.rows);

        /* b) 总行数 0xFF（AL：必须 < 0xFB） */
        {
            Fake b = BuildFake(counts, 5, 25);
            *(unsigned*)(b.rc + RC_TOTALROW_OFF) = 0xFF;
            rej0 = Nioh2Menu_TestRejects();
            Check(Nioh2Menu_TestExtend(b.menu, 3) == b.menu, "总行数 0xFF -> 拒绝");
            Check(Nioh2Menu_TestRejects() == rej0 + 1, "拒绝计数 +1（总行数）");
            HeapFree(GetProcessHeap(), 0, b.menu); HeapFree(GetProcessHeap(), 0, b.rc); HeapFree(GetProcessHeap(), 0, b.rows);
        }

        /* c) 只有 2 个架势组（把 LOWER 改成 OTHERS） */
        {
            static char g_other[] = "OTHERS";
            Fake c = BuildFake(counts, 5, 25);
            unsigned char* g = c.rc + RC_GROUPS_OFF + 4 * GRP_SIZE;
            *(unsigned long long*)(g + GRP_NAME_OFF) = (unsigned long long)g_other;
            rej0 = Nioh2Menu_TestRejects();
            Check(Nioh2Menu_TestExtend(c.menu, 4) == c.menu, "架势组只有 2 个 -> 拒绝");
            Check(Nioh2Menu_TestRejects() == rej0 + 1, "拒绝计数 +1（架势组数）");
            HeapFree(GetProcessHeap(), 0, c.menu); HeapFree(GetProcessHeap(), 0, c.rc); HeapFree(GetProcessHeap(), 0, c.rows);
        }

        /* d) 行数之和 != 总行数 */
        {
            Fake d = BuildFake(counts, 5, 25);
            *(unsigned*)(d.rc + RC_TOTALROW_OFF) = 24;
            rej0 = Nioh2Menu_TestRejects();
            Check(Nioh2Menu_TestExtend(d.menu, 5) == d.menu, "各行之和 != 总行数 -> 拒绝");
            Check(Nioh2Menu_TestRejects() == rej0 + 1, "拒绝计数 +1（行数之和）");
            HeapFree(GetProcessHeap(), 0, d.menu); HeapFree(GetProcessHeap(), 0, d.rc); HeapFree(GetProcessHeap(), 0, d.rows);
        }
    }

    printf("== T5 weaponType 未知 -> 走 15 号缓存槽照样加行（v2 改动）==\n");
    {
        Fake e = BuildFake(counts, 5, 25);
        void* got;
        rej0 = Nioh2Menu_TestRejects();
        got = Nioh2Menu_TestExtend(e.menu, 0x0F);
        Check(got != e.menu, "weapon=0x0F -> 返回克隆体（不再拒绝）");
        Check(Nioh2Menu_TestExtend(e.menu, 0x0F) == got, "再次调用命中缓存（同一指针）");
        Check(Nioh2Menu_TestRejects() == rej0, "不产生拒绝记录");
        Check(Nioh2Menu_TestIsClone(got) == 1, "克隆体被登记到 g_cache（IsOurClone）");
        Check(Nioh2Menu_TestExtend(got, 0x0F) == got, "对克隆体再调用 -> 原样返回（不会二次克隆）");
        HeapFree(GetProcessHeap(), 0, e.menu); HeapFree(GetProcessHeap(), 0, e.rc); HeapFree(GetProcessHeap(), 0, e.rows);
    }
    {
        Fake e = BuildFake(counts, 5, 25);
        void* got = Nioh2Menu_TestExtend(e.menu, 0xFFFFFFFF);
        Check(got != e.menu, "weapon=0xFFFFFFFF（未知）-> 也返回克隆体");
        HeapFree(GetProcessHeap(), 0, e.menu); HeapFree(GetProcessHeap(), 0, e.rc); HeapFree(GetProcessHeap(), 0, e.rows);
    }

    printf("== T5b 菜单指纹 CheckRCShape / ProbeMenuShape（v2 新增）==\n");
    {
        Fake e = BuildFake(counts, 5, 25);
        Check(Nioh2Menu_TestShape(e.rc) == 1, "假 RC 通过 CheckRCShape");
        Check(Nioh2Menu_TestMenuShape(e.menu) == 1, "假 MENU 通过 ProbeMenuShape");
        *(unsigned*)(e.rc + RC_GROUPCNT_OFF) = 0x99;
        Check(Nioh2Menu_TestShape(e.rc) == 0, "组数 0x99 -> 指纹不认");
        HeapFree(GetProcessHeap(), 0, e.menu); HeapFree(GetProcessHeap(), 0, e.rc); HeapFree(GetProcessHeap(), 0, e.rows);
    }

    printf("== T5c PickWeapon（v2 新增）==\n");
    Check(Nioh2Menu_TestPickWeapon((void*)0x1000, (void*)2, (void*)0) == 2, "第一个参数是指针、第二个是 2 -> 取 2");
    Check(Nioh2Menu_TestPickWeapon((void*)0x1000, (void*)0x2000, (void*)0x3000) == 0xFFFFFFFF,
          "三个参数都是指针 -> 返回 0xFFFFFFFF（未知）");

    printf("== T7 行地址区间判定（v4 新增：标签只接管「我们的行」）==\n");
    {
        Fake e = BuildFake(counts, 5, 25);
        void* got = Nioh2Menu_TestExtend(e.menu, 6);
        unsigned long long rc = Nioh2Menu_TestRC(got);
        int cnt = Nioh2Menu_TestOurRowCount();
        unsigned long long ours = cnt ? Nioh2Menu_TestOurRowAt(cnt - 1) : 0;

        Check(rc != 0 && rc != (unsigned long long)e.rc, "新菜单 +0x468 指向新行容器（不是原生 RC）");
        Check(cnt >= 3, "ExtendMenu 登记了至少 3 个「我们的行」");
        Check(ours != 0 && (ours & 0xF) == 0, "登记的行地址 16 字节对齐");
        Check(ours >= rc && ours < rc + 0x1000, "登记的行落在新行容器区间内");
        Check(Nioh2Menu_TestIsOurRow(ours) == 1, "我们插的行 -> 判定为「我们的行」（接管）");
        Check(Nioh2Menu_TestIsOurRow(rc + 0x90) == 0,
              "克隆体里原样拷来的原生行（key 不是我们的）-> 不接管");
        Check(Nioh2Menu_TestIsOurRow(rc - 0x1000) == 0, "容器之前的地址 -> 不接管");
        Check(Nioh2Menu_TestIsOurRow(rc + 0x5000) == 0, "容器之后的地址 -> 不接管");
        Check(Nioh2Menu_TestIsOurRow(0) == 0, "NULL -> 不接管");
        Check(Nioh2Menu_TestIsOurRow((unsigned long long)e.rc) == 0, "原生行容器 -> 不接管");
        HeapFree(GetProcessHeap(), 0, e.menu); HeapFree(GetProcessHeap(), 0, e.rc); HeapFree(GetProcessHeap(), 0, e.rows);
    }

    printf("== T8 行字节 dump（v5 新增：dumprow 开关，默认关）==\n");
    {
        Check(Nioh2Menu_TestGetDump() == 0, "dumprow 默认关");
        Nioh2Menu_TestSetDump(1);
        Check(Nioh2Menu_TestGetDump() == 1, "dumprow 能被打开");
        Check(Nioh2Menu_TestDumpRow(0) == 1, "DumpRow(NULL) 不崩、只记一行日志");
        Check(Nioh2Menu_TestDumpRow(0x10) == 1, "DumpRow(不可读地址) 不崩");
        {
            Fake e = BuildFake(counts, 5, 25);
            void* got = Nioh2Menu_TestExtend(e.menu, 7);
            Check(got != e.menu, "开着 dump 时 ExtendMenu 仍正常返回克隆体");
            HeapFree(GetProcessHeap(), 0, e.menu); HeapFree(GetProcessHeap(), 0, e.rc); HeapFree(GetProcessHeap(), 0, e.rows);
        }
        Nioh2Menu_TestSetDump(0);
        Check(Nioh2Menu_TestGetDump() == 0, "dumprow 能关回去（默认行为不变）");
    }

    printf("== T9 只接管左列（v6 新增：edx == lbrowid）==\n");
    {
        Fake e = BuildFake(counts, 5, 25);
        void* got = Nioh2Menu_TestExtend(e.menu, 8);
        int cnt = Nioh2Menu_TestOurRowCount();
        unsigned long long ours = Nioh2Menu_TestOurRowAt(cnt - 1);
        unsigned long long buf[4];

        buf[0] = 0; buf[1] = ours; buf[2] = 0; buf[3] = 0;
        Check(got != e.menu && ours != 0, "先拿一个「我们的行」地址");
        Check(Nioh2Menu_TestLbRowId() == 0x32E139, "lbrowid 默认 0x32E139（左列提示文本）");

        Nioh2Menu_TestSetCtx((unsigned long long)buf, 0x32E139, 0x1F8931);
        Check(Nioh2Menu_TestProbe() != 0, "我们的行 + edx=0x32E139（左列）-> 接管");

        Nioh2Menu_TestSetCtx((unsigned long long)buf, 0x1F8931, 0);
        Check(Nioh2Menu_TestProbe() == 0, "我们的行 + edx=0x1F8931（右列槽名）-> 不接管");

        Nioh2Menu_TestSetCtx((unsigned long long)buf, 0x32E13A, 0);
        Check(Nioh2Menu_TestProbe() == 0, "我们的行 + 其它 edx -> 不接管");

        Nioh2Menu_TestSetCtx((unsigned long long)e.rows, 0x32E139, 0);
        Check(Nioh2Menu_TestProbe() == 0, "原生行 + edx=0x32E139 -> 不接管（原生行完全不受影响）");

        HeapFree(GetProcessHeap(), 0, e.menu); HeapFree(GetProcessHeap(), 0, e.rc); HeapFree(GetProcessHeap(), 0, e.rows);
    }

    printf("== T6 空菜单指针 ==\n");
    Check(Nioh2Menu_TestExtend((void*)0, 0) == (void*)0, "NULL 菜单 -> 返回 NULL（不崩）");

    printf("== T10 修 AV 三件套（2026-10-29：白名单 / 形状闸 / SEH）==\n");
    {
        unsigned long long out = 0;
        int ok = -1;
        Fake e = BuildFake(counts, 5, 25);
        void* got = Nioh2Menu_TestExtend(e.menu, 9);
        int cnt = Nioh2Menu_TestOurRowCount();
        unsigned long long ours = Nioh2Menu_TestOurRowAt(cnt - 1);
        unsigned long long buf[4];
        unsigned long long imgRow[4];

        buf[0] = 0; buf[1] = ours; buf[2] = 0; buf[3] = 0;
        Check(got != e.menu && ours != 0, "T10 前置：拿到一个「我们的行」");

        /* --- ③ 调用点白名单 --- */
        Check(Nioh2Menu_TestWhitelistCount() == 2, "白名单数组容量 = 2（编译期断言同款）");
        Check(Nioh2Menu_TestWhitelistAt(0) == 0x32E139, "白名单[0] = 0x32E139（lbrowid 左列提示文本）");
        Check(Nioh2Menu_TestWhitelistAt(1) == 0x1F8931, "白名单[1] = 0x1F8931（右列武技槽名）");
        Check(Nioh2Menu_TestWhitelistAt(2) == 0xFFFFFFFF, "白名单越界读返回哨兵（不越界）");
        Check(Nioh2Menu_TestKnownLabelId(0x32E139) == 1, "IsKnownLabelId(0x32E139) = 1");
        Check(Nioh2Menu_TestKnownLabelId(0x1F8931) == 1, "IsKnownLabelId(0x1F8931) = 1");
        Check(Nioh2Menu_TestKnownLabelId(0x27FC9B) == 0, "IsKnownLabelId(0x27FC9B) = 0（实机 #17 的 edx）");
        Check(Nioh2Menu_TestKnownLabelId(0x34E7D4) == 0, "IsKnownLabelId(0x34E7D4) = 0（实机 #18/#20 的 edx）");
        Check(Nioh2Menu_TestKnownLabelId(0x3D0A77) == 0, "IsKnownLabelId(0x3D0A77) = 0（实机 #19 的 edx）");

        /* 白名单外的调用点：即使 rdi 是我们真行，也必须直接尾调原生 */
        Nioh2Menu_TestSetCtx((unsigned long long)buf, 0x27FC9B, 0);
        Check(Nioh2Menu_TestProbe() == 0, "白名单外 edx（0x27FC9B）+ 我们的行 -> 不接管（早退）");

        /* --- ① SEH 机制本身有效（裸读未映射地址必须被收住，不能崩）--- */
        Check(Nioh2Menu_TestSehRawRead((unsigned long long)buf, &out) == 1, "SEH 裸读：可读地址 -> 成功");
        Check(out == 0, "SEH 裸读：读到的值正确（buf[0]=0）");
        ok = 0;
        Check(Nioh2Menu_TestSehRawRead(0x1E8CC435380ull, &out) == 0,
              "SEH 裸读：实机那个 rdi=0x1E8CC435380（未映射）-> 被 __except 收住，不崩");

        /* --- ② 指针形状闸 --- */
        Check(Nioh2Menu_TestCanonPtr(0) == 0, "形状闸：NULL 否掉");
        Check(Nioh2Menu_TestCanonPtr(0x200000041ull) == 0, "形状闸：0x200000041 否掉（未对齐 + 是实机那个垃圾值）");
        Check(Nioh2Menu_TestCanonPtr(0x1E8CC435380ull) == 1, "形状闸：0x1E8CC435380 通过（规范且对齐）");
        Check(Nioh2Menu_TestCanonPtr(0x0000800000000000ull) == 0, "形状闸：0x800000000000 否掉（超出上界）");
        Check(Nioh2Menu_TestCanonPtr(0xFFFE0000ull) == 1, "形状闸：0xFFFE0000 通过（规范用户态）");
        Check(Nioh2Menu_TestCanonPtr(0x10008ull) == 1, "形状闸：0x10008 通过（刚好 8 对齐）");
        Check(Nioh2Menu_TestCanonPtr(0x10004ull) == 0, "形状闸：0x10004 否掉（4 对齐不满足 8）");

        /* 未映射指针：IsPlausibleRowPtr 必须 0 且不崩 */
        Check(Nioh2Menu_TestPlausibleRow(0x1E8CC435380ull) == 0, "形状闸 2：未映射 0x1E8CC435380 -> 0（不崩）");
        Check(Nioh2Menu_TestPlausibleRow(0) == 0, "形状闸 2：0 -> 0");
        Check(Nioh2Menu_TestPlausibleRow(ours) == 1, "形状闸 2：我们自己登记的行 -> 1（登记表直通）");

        /* 实机（g_base 已知）路径：字段不在映像内 -> 0；在映像内 -> 1 */
        imgRow[0] = 0x140200000ull; imgRow[1] = 0x140300000ull;  /* 模拟 nioh2.exe 映像内的两个字段 */
        Check(Nioh2Menu_TestSetBase(0x140000000ull, 0x1700000ull) == 1, "模拟取到基址 g_base=0x140000000");
        Check(Nioh2Menu_TestPlausibleRow((unsigned long long)imgRow) == 1,
              "实机路径：字段落在映像内 -> 判行成功");
        Check(Nioh2Menu_TestPlausibleRow((unsigned long long)buf) == 0,
              "实机路径：字段都不在映像内（buf[0]=0/buf[1]=ours）-> 判 0");
        Check(Nioh2Menu_TestPlausibleRow(ours) == 1, "实机路径：我们登记的行仍直通（不受映像闸影响）");
        Nioh2Menu_TestSetBase(0, 0);

        /* SafeReadQword：判可读才读，读不到置 ok=0（不崩） */
        ok = -1;
        Check(Nioh2Menu_TestSafeReadQword((unsigned long long)buf + 8, &ok) == ours && ok == 1,
              "SafeReadQword：可读地址 -> 值正确 + ok=1");
        ok = -1;
        Nioh2Menu_TestSafeReadQword(0x1E8CC435380ull, &ok);
        Check(ok == 0, "SafeReadQword：未映射地址 -> ok=0（不崩）");
        ok = -1;
        Nioh2Menu_TestSafeReadQword(0, &ok);
        Check(ok == 0, "SafeReadQword：NULL -> ok=0");

        /* 实机崩溃场景复现：白名单 edx + 那个垃圾 rdi -> 返回 0 且不崩 */
        Nioh2Menu_TestSetCtx(0x1E8CC435380ull, 0x32E139, 0);
        Check(Nioh2Menu_TestProbe() == 0, "实机场景：白名单 edx + rdi=0x1E8CC435380 -> 0，不崩");
        Nioh2Menu_TestSetCtx(0x200000041ull, 0x32E139, 0);
        Check(Nioh2Menu_TestProbe() == 0, "实机场景：白名单 edx + rdi=0x200000041 -> 0，不崩");
        Nioh2Menu_TestSetCtx((unsigned long long)buf, 0x32E139, 0x1F8931);
        Check(Nioh2Menu_TestProbe() != 0, "回归：白名单 edx + 我们的行 -> 仍然接管（功能没被闸掉）");

        HeapFree(GetProcessHeap(), 0, e.menu); HeapFree(GetProcessHeap(), 0, e.rc); HeapFree(GetProcessHeap(), 0, e.rows);
    }

    printf("\n结果: PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail;
}
