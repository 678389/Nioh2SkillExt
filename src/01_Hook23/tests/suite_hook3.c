/* 对照合成栏位扫描和 TLS 定向访问。 */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>

#include "tls.h"
#include "hook3.h"

static int g_pass = 0;
static int g_fail = 0;

#define T_CASE(id, title)   do { printf("\n== %-4s %s\n", (id), (title)); } while (0)
#define T_OK(cond, ...)     do {                                                  \
        if (cond) { ++g_pass; }                                                    \
        else { ++g_fail; printf("   FAIL  "); printf(__VA_ARGS__); printf("\n"); }  \
    } while (0)

#define TBL_SIZE   8192u

static DSH_ALIGN(16) uint8_t g_tbl[TBL_SIZE];

/* 假 T2：只有 +0x218 那个槽表指针被读 */
static DSH_ALIGN(16) struct { uint8_t pad[0x220]; } g_self;
static void* g_selfp = (void*)&g_self;

static void set_tbl(void* tbl) { memcpy((uint8_t*)&g_self + DSH_T2_TABLE_OFF, &tbl, sizeof tbl); }

static uint16_t* row_of(uint32_t w, uint32_t s)
{
    return (uint16_t*)(void*)(g_tbl + ((uint64_t)w * 3u + s) * DSH_SLOT_ROW_STRIDE + DSH_SLOT_HEADER_OFF);
}

/* 原函数替身的观测面（"参数是否原样透传"靠它取证） */
static int      g_orig_calls = 0;
static void*    g_orig_T2    = NULL;
static uint32_t g_orig_w     = 0;
static uint32_t g_orig_s     = 0;
static uint32_t g_orig_skill = 0;

static DSH_ALIGN(16) uint8_t g_agg_store[sizeof(DshTlsAgg)];
static int g_agg_used = 0;

static void* test_alloc(size_t n)
{
    if (g_agg_used || n > sizeof g_agg_store)
        return NULL;
    g_agg_used = 1;
    memset(g_agg_store, 0, sizeof g_agg_store);
    return g_agg_store;
}

static bool __fastcall OrigEmul(void* T2, uint32_t w, uint32_t s, uint32_t skill)
{
    ++g_orig_calls;
    g_orig_T2 = T2; g_orig_w = w; g_orig_s = s; g_orig_skill = skill;

    uint8_t* tbl = NULL;
    if (T2 == NULL) return false;
    memcpy(&tbl, (uint8_t*)T2 + DSH_T2_TABLE_OFF, sizeof tbl);
    if (tbl == NULL) return false;

    uint8_t* row = tbl + ((uint64_t)w * 3u + s) * DSH_SLOT_ROW_STRIDE + DSH_SLOT_HEADER_OFF;
    for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i)
        if (*(const uint16_t*)(row + (uint64_t)i * 2u) == (uint16_t)(skill & 0xFFFFu))
            return true;
    return false;
}

static bool __fastcall OrigStubTrue(void* T2, uint32_t w, uint32_t s, uint32_t skill)
{
    ++g_orig_calls; g_orig_T2 = T2; g_orig_w = w; g_orig_s = s; g_orig_skill = skill;
    return true;
}
static bool __fastcall OrigStubFalse(void* T2, uint32_t w, uint32_t s, uint32_t skill)
{
    ++g_orig_calls; g_orig_T2 = T2; g_orig_w = w; g_orig_s = s; g_orig_skill = skill;
    return false;
}

static bool RefShadowScan(void* T2, uint32_t w, uint32_t s, uint32_t skill)
{
    uint8_t* tbl = NULL;
    if (T2 == NULL) return false;
    memcpy(&tbl, (uint8_t*)T2 + DSH_T2_TABLE_OFF, sizeof tbl);
    if (tbl == NULL) return false;

    uint8_t* row = tbl + ((uint64_t)w * 3u + s) * DSH_SLOT_ROW_STRIDE + DSH_SLOT_HEADER_OFF;
    const uint16_t q = (uint16_t)(skill & 0xFFFFu);
    for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i) {
        if (i == 10u) continue;
        if (*(const uint16_t*)(row + (uint64_t)i * 2u) == q)
            return true;
    }
    return false;
}

/* 确定性填表（覆盖 w 0..0xE × s 0..2 的全部行） */
static void fill_rows_deterministic(void)
{
    memset(g_tbl, 0, sizeof g_tbl);
    for (uint32_t w = 0; w < 0xFu; ++w)
        for (uint32_t s = 0; s < 3u; ++s) {
            uint16_t* row = row_of(w, s);
            for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i)
                row[i] = (uint16_t)((w * 977u + s * 131u + i * 37u + 11u) & 0xFFFFu);
        }
}

int hook3_suite_main(void)
{
    printf("============================================================\n");
    printf(" K3 第三钩 0x7D8D60 + TLS 五块 · 离线自检\n");
    printf(" 规格书：T3_第三钩与TLS规格书_2026-10-28.md\n");
    printf(" 本进程内运行，只使用本地测试内存\n");
    printf("============================================================\n");

    T_CASE("T00", "环境准备：TLS 槽 + 静态分配器");
    g_dsh_alloc = test_alloc;
    T_OK(dsh_tls_init(), "dsh_tls_init() 失败");
    printf("   d008 idx = %u,  agg idx = %u\n", g_dsh_tls_d008, g_dsh_tls_agg);
    dsh_tls_set_pair(NULL);
    set_tbl(g_tbl);

    T_CASE("T01", "[1] 钩点常量：rva / 回跳 / 函数体长度");
    T_OK(DSH_HOOK3_SITE_INDEX == 2u,                        "站点索引应为 #2");
    T_OK(DSH_HOOK3_RVA == 0x7D8D60u,                        "rva 应为 0x7D8D60");
    T_OK(DSH_HOOK3_PROLOGUE_LEN == 7u,                      "prologue 应为 7 B");
    T_OK(DSH_HOOK3_RESUME_RVA == 0x7D8D67u,                 "回跳应为 0x7D8D67");
    T_OK(DSH_HOOK3_RESUME_RVA == DSH_HOOK3_RVA + 7u,        "回跳 = 站点 + 7");
    T_OK(DSH_HOOK3_BODY_LEN == 73u,                         "函数体 0x7D8D60-0x7D8DA8 = 73 B");
    T_OK(sizeof kDshSiteBytes == 73u,                       "站点字节表长度 = 73");
    printf("   rva=0x%X resume=0x%X prologue=%uB body=%uB\n",
           DSH_HOOK3_RVA, DSH_HOOK3_RESUME_RVA,
           DSH_HOOK3_PROLOGUE_LEN, DSH_HOOK3_BODY_LEN);

    T_CASE("T02", "[1] 73 B 函数体逐条解码：22 条指令，核对预期长度");
    {
        static const int kExpLen[22] = { 7,3,2,3,3,4,3,3,4,6,3,7,4,2,3,4,4,2,2,1,2,1 };
        static const int kExpOff[22] = { 0,7,10,12,15,18,22,25,28,32,38,41,48,52,54,57,61,65,67,69,70,72 };
        int off = 0, k = 0;
        while (off < (int)DSH_HOOK3_BODY_LEN && k < 22) {
            int n = DshX64InsnLen(kDshSiteBytes + off, (int)DSH_HOOK3_BODY_LEN - off);
            T_OK(n > 0,                              "insn #%d @+%d 解码失败", k, off);
            T_OK(n == kExpLen[k],                    "insn #%d @+%d 长度 %d，预期 %d", k, off, n, kExpLen[k]);
            T_OK(off == kExpOff[k],                  "insn #%d 偏移 %d，预期 %d", k, off, kExpOff[k]);
            if (n <= 0) break;
            off += n; ++k;
        }
        T_OK(off == 73,  "解码累计 %d B，应为 73", off);
        T_OK(k == 22,    "解出 %d 条指令，应为 22", k);
        printf("   decoded %d insns / %d bytes (0x7D8D60..0x7D8DA8)\n", k, off);
    }

    T_CASE("T03", "[1] 首条指令 = 7 B 且无 RIP-relative => 必须整体搬 7 B");
    {
        int n0 = DshX64InsnLen(kDshSiteBytes, (int)DSH_HOOK3_BODY_LEN);
        T_OK(n0 == 7,                                   "首条指令长度 %d，应为 7", n0);
        T_OK(DSH_SLOT_COL_COUNT == 31u,                  "扫描上界应为 0x1F");
        T_OK(DSH_T2_TABLE_OFF == 0x218u,                 "[rcx+0x218] 偏移");
        T_OK(DSH_SLOT_ROW_STRIDE == 0x3Eu,               "行跨距 0x3E");
        T_OK(DSH_SLOT_HEADER_OFF == 0x458u,              "行头 0x458");

        /* 该 7 B 里没有任何需要重定位的 RIP-relative 寻址 */
        T_OK(DshX64HasRipRelative(kDshSiteBytes, 7) == false,
             "首条指令含 RIP-relative，trampoline 必须重定位");
        printf("   首条指令 = %d B，无 RIP-relative\n", n0);

        int n5 = DshX64InsnLen(kDshSiteBytes + 5, (int)DSH_HOOK3_BODY_LEN - 5);
        T_OK(n5 == 2,                                   "site+5 应是 2 字节指令，实得 %d", n5);
        T_OK(kDshSiteBytes[5] == 0x00 && kDshSiteBytes[6] == 0x00,
             "site+5 应为 00 00（add [rax],al 的操作数）");
        printf("   [错误覆盖] 若只写 5 B E9，site+5 残骸 00 00 解出 %d B 指令"
               " (= add byte ptr [rax], al) => 战斗热路径上往任意地址写内存\n", n5);
    }

    T_CASE("T04", "[1] trampoline：7 B 原字节 + FF 25 / imm64(0x7D8D67) = 21 B");
    {
        uint8_t tb[DSH_TRAMP_LEN];
        memset(tb, 0xCC, sizeof tb);
        int n = DshBuildTrampoline(kDshSiteBytes, (uint64_t)DSH_HOOK3_RESUME_RVA, tb);
        T_OK(n == DSH_TRAMP_LEN,                        "trampoline 长度 %d，应为 %d", n, DSH_TRAMP_LEN);
        T_OK(memcmp(tb, kDshSiteBytes, 7) == 0,         "前 7 B 必须与原指令逐字节相同");
        T_OK(tb[7] == 0xFF && tb[8] == 0x25 &&
             tb[9] == 0 && tb[10] == 0 && tb[11] == 0 && tb[12] == 0,
             "偏移 7..12 必须是 FF 25 00 00 00 00");

        uint64_t resume = 0;
        for (int i = 0; i < 8; ++i)
            resume |= (uint64_t)tb[13 + i] << (8 * i);
        T_OK(resume == 0x7D8D67u,                       "imm64 回跳 = 0x%llX，应为 0x7D8D67",
             (unsigned long long)resume);
        printf("   tramp = %d B  { ", n);
        for (int i = 0; i < n; ++i) printf("%02X ", tb[i]);
        printf("}\n   imm64 回跳 = 0x%llX\n", (unsigned long long)resume);
    }

    T_CASE("T05", "[1] 签名闸：干净镜像 / 被旧 asi 改成 E9 的镜像 都要过；真篡改要拒");
    {
        uint8_t img[64];
        memcpy(img, kDshSiteBytes, 32);
        memset(img + 32, 0xCC, 32);

        T_OK(DshSigMatches(img), "干净镜像应过闸");

        /* 模拟旧 asi：前 5 字节被 E9 rel32 覆盖 */
        uint8_t imgE9[64];
        memcpy(imgE9, img, sizeof img);
        imgE9[0] = 0xE9;
        imgE9[1] = 0x11; imgE9[2] = 0x22; imgE9[3] = 0x33; imgE9[4] = 0x44;
        T_OK(DshSigMatches(imgE9), "首字节 E9 的镜像应过闸（从 +5 起比）");

        uint8_t bad1[64]; memcpy(bad1, img, sizeof bad1); bad1[10] ^= 0xFF;
        T_OK(!DshSigMatches(bad1), "篡改 +10 必须被拒");

        uint8_t bad2[64]; memcpy(bad2, imgE9, sizeof bad2); bad2[6] ^= 0xFF;
        T_OK(!DshSigMatches(bad2), "E9 形态下篡改 +6 必须被拒");

        uint8_t bad3[64]; memcpy(bad3, imgE9, sizeof bad3); bad3[5] ^= 0xFF;
        T_OK(!DshSigMatches(bad3), "E9 形态下篡改 +5 必须被拒");
        printf("   clean=Y  e9=Y  tamper(+10)=N  tamper(e9,+6)=N  tamper(e9,+5)=N\n");
    }

    T_CASE("T06", "[2] 槽表几何：(w,s) -> row = tbl + (w*3+s)*0x3E + 0x458");
    {

        int okgeo = 1;
        okgeo &= ((uint8_t*)row_of(0, 0) - g_tbl == 0x458 +  0 * 0x3E);   /* w*3+s = 0  */
        okgeo &= ((uint8_t*)row_of(1, 0) - g_tbl == 0x458 +  3 * 0x3E);   /* w*3+s = 3  */
        okgeo &= ((uint8_t*)row_of(0, 1) - g_tbl == 0x458 +  1 * 0x3E);   /* w*3+s = 1  */
        okgeo &= ((uint8_t*)row_of(1, 1) - g_tbl == 0x458 +  4 * 0x3E);   /* w*3+s = 4  */
        okgeo &= ((uint8_t*)row_of(0xA, 2) - g_tbl == 0x458 + 32 * 0x3E); /* w*3+s = 32 */
        okgeo &= ((uint8_t*)row_of(0xE, 2) - g_tbl == 0x458 + 44 * 0x3E); /* w*3+s = 44 */
        T_OK(okgeo, "行几何不符");
        T_OK((uint8_t*)(row_of(0, 0) + 30) == (uint8_t*)row_of(0, 0) + 0x3C,
             "第 30 格字节偏移应为 0x3C (=30*2)");
        printf("   (0,0) -> +0x%X   (1,0) -> +0x%X   (0,1) -> +0x%X\n",
               0x458 + 0 * 0x3E, 0x458 + 3 * 0x3E, 0x458 + 1 * 0x3E);
        printf("   (0xA,2) -> +0x%X   (0xE,2) -> +0x%X   末格 +0x3C\n",
               0x458 + 32 * 0x3E, 0x458 + 44 * 0x3E);
    }

    T_CASE("T07", "[2] 普通路径（B 路）不再调原函数 —— 合成两例，答案 == 对照扫描（跳第 10 格）");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        dsh_tls_set_pair(NULL);
        g_dsh_orig3 = OrigStubTrue;
        g_orig_calls = 0;

        uint16_t* row = row_of(3, 2);
        row[12] = 0x1234u;                     /* 非第 10 格命中 */
        row[10] = 0x4321u;                     /* 第 10 格是另一个号（必须看不见） */

        bool r1 = DshDetour3(g_selfp, 3u, 2u, 0x1234u);
        T_OK(g_orig_calls == 0, "B 路不调原函数（TLS 空也一样）：orig_calls=%d", g_orig_calls);
        T_OK(r1 == true,                              "row[12]=0x1234 ⇒ 普通路径命中 true");
        T_OK(r1 == RefShadowScan(g_selfp, 3u, 2u, 0x1234u),
             "答案 == RefShadowScan（对照扫描）");

        bool r0 = DshDetour3(g_selfp, 3u, 2u, 0x4321u);
        T_OK(r0 == false, "row[10]=0x4321 但查询 0x4321 ⇒ false（第 10 格看不见）");
        T_OK(r0 == RefShadowScan(g_selfp, 3u, 2u, 0x4321u), "同上 == RefShadowScan");

        bool r2 = DshDetour3(g_selfp, 3u, 1u, 0x1234u);
        T_OK(r2 == false, "w/s 参与行地址：(3,1) 上的同号不命中 ⇒ false");
        g_dsh_orig3 = OrigStubFalse;                   /* 换一个会返回 0 的 orig：结论必须不变 */
        bool r3 = DshDetour3(g_selfp, 3u, 2u, 0x1234u);
        T_OK(r3 == true, "原函数换成一个恒返回 0 的桩，结果仍是 true（结论不依赖原函数）");
        T_OK(g_orig_calls == 0, "四次调用后 orig 仍未被调用（%d）", g_orig_calls);
    }

    T_CASE("T08", "[2] 普通路径穷举 (w,s,skill)：detour == RefShadowScan；与原函数的差异**只**在第 10 格独命中");
    {
        fill_rows_deterministic();
        dsh_tls_set_pair(NULL);
        g_dsh_orig3 = OrigEmul;                        /* 若被调到就会计进 g_orig_calls */

        long compared = 0, mism_ref = 0, mism_orig = 0, slot10_only = 0;
        long orig_calls0 = g_orig_calls, orig_expected = 0;   /* 我们自己调 OrigEmul 的次数 */
        for (uint32_t w = 0; w < 0xFu; ++w)
            for (uint32_t s = 0; s < 3u; ++s) {
                const uint16_t* row = row_of(w, s);
                for (uint32_t k = 0; k < 0x100u; ++k) {
                    uint32_t skill = (k & 1u) ? (k * 5u + 7u) : k;   /* 混一些高位 */
                    bool a = DshDetour3(g_selfp, w, s, skill);
                    bool b = RefShadowScan(g_selfp, w, s, skill);
                    bool c = OrigEmul(g_selfp, w, s, skill);
                    ++orig_expected;
                    ++compared;
                    if (a != b) ++mism_ref;
                    if (a != c) { ++mism_orig; if (c && !a) ++slot10_only; }
                }
                /* 必中样本：该行第 10 格的值（确定性填表下同值不会出现在别的格里）*/
                {
                    uint32_t k10 = (uint32_t)row[DSH_SHADOW_COL];
                    bool a = DshDetour3(g_selfp, w, s, k10);
                    bool b = RefShadowScan(g_selfp, w, s, k10);
                    ++compared;
                    if (a != b) ++mism_ref;
                    if (!a) { ++mism_orig; ++slot10_only; }   /* 原函数在第 10 格看见它 */
                }
            }
        T_OK(mism_ref == 0,   "%ld / %ld 处 detour != RefShadowScan（跳格没做对）", mism_ref, compared);
        T_OK(compared > 10000, "样本量太小：%ld", compared);
        T_OK(slot10_only > 0, "样本里没有'第 10 格独命中'的样本（对照没有牙）：%ld", slot10_only);
        T_OK(mism_orig == slot10_only,
             "与原函数的差异 %ld 处 == 第 10 格独命中 %ld 处（差异没有第二种来源）", mism_orig, slot10_only);
        T_OK(g_orig_calls - orig_calls0 == orig_expected,
             "detour 自己一次都没调 orig：orig 调用数 %ld == 测试自己调的次数 %ld",
             g_orig_calls - orig_calls0, orig_expected);
        printf("   compared=%ld  mism(ref)=%ld  mism(orig)=%ld  slot10-only=%ld  orig_calls=%ld\n",
               compared, mism_ref, mism_orig, slot10_only, g_orig_calls - orig_calls0);
    }

    T_CASE("T09", "[2] B 路（col=0xFFFFFFFF 未定向）== RefShadowScan；'≡ 原函数'这条旧不变式已作废");
    {
        fill_rows_deterministic();
        DshTlsPair undirected = { 0xFFFFFFFFu, 0u };
        dsh_tls_set_pair(&undirected);
        g_dsh_orig3 = OrigEmul;

        long compared = 0, mism = 0, orig_calls0 = g_orig_calls;
        for (uint32_t w = 0; w < 0xFu; ++w)
            for (uint32_t s = 0; s < 3u; ++s)
                for (uint32_t k = 0; k < 0x40u; ++k) {
                    bool a = DshDetour3(g_selfp, w, s, k);              /* 走 B 路 */
                    bool b = RefShadowScan(g_selfp, w, s, k);           /* 参考写法 */
                    ++compared;
                    if (a != b) ++mism;
                }
        T_OK(mism == 0, "%ld / %ld 处不等 => B 路与参考写法不一致", mism, compared);
        T_OK(compared > 2000, "样本量太小：%ld", compared);
        T_OK(g_orig_calls == orig_calls0, "B 路未调用原函数（%ld 次）", g_orig_calls - orig_calls0);

        /* 旧不变式（B 路 ≡ 原函数）反证：构造"第 10 格独命中"，两者必须分道 */
        {
            uint16_t* row = row_of(0, 0);
            for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i) row[i] = 0u;
            row[DSH_SHADOW_COL] = 0x0777u;
            bool b_route = DshDetour3(g_selfp, 0u, 0u, 0x0777u);
            bool orig    = OrigEmul(g_selfp, 0u, 0u, 0x0777u);
            T_OK(b_route == false && orig == true,
                 "旧不变式反证：row[10]=0x777 时 B 路=%d / 原函数=%d（必须 0 / 1）",
                 (int)b_route, (int)orig);
        }
        printf("   compared=%ld   mismatched=%ld   (col=0xFFFFFFFF 时 B 路 == 参考写法)\n", compared, mism);
        dsh_tls_set_pair(NULL);
    }

    T_CASE("T10", "[3] 私有路径 col=10：只比 row[10*2]，不比其它格");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        g_dsh_orig3 = OrigEmul;
        uint16_t* row = row_of(0, 0);

        /* 构造：第 10 格 ≠ 查询号，第 5 格 = 查询号 => 原函数 true，A 路必须 false */
        row[5]  = 0x2FDu;
        row[10] = 0x0042u;
        DshTlsPair p10 = { 10u, 0x2FDu };
        dsh_tls_set_pair(&p10);

        bool a = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        bool b = OrigEmul(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(a == false, "A 路 col=10 只比第 10 格 => 应为 false，实得 %d", (int)a);
        T_OK(b == true,  "对照：原函数全扫应命中第 5 格 => true，实得 %d", (int)b);
        printf("   row[10]=0x42, row[5]=0x2FD, 查询=0x2FD  =>  A路=%d (原函数=%d)\n", (int)a, (int)b);

        /* 第 10 格 = 查询号 => true */
        row[10] = 0x2FDu;
        bool c = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(c == true, "A 路 col=10 命中第 10 格 => 应为 true，实得 %d", (int)c);
        printf("   row[10]=0x2FD, 查询=0x2FD               =>  A路=%d\n", (int)c);

        /* 干净路径不受影响：清空第 10 格后第 5 格仍不该被看到 */
        row[10] = 0u;
        bool d = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(d == false, "row[10]=0 时 A 路必须 false，实得 %d", (int)d);

        T_OK((uint8_t*)(row + 10) == (uint8_t*)row + 0x14, "第 10 列字节偏移应为 0x14 (10*2)");
        dsh_tls_set_pair(NULL);
    }

    T_CASE("T11", "[3] 私有路径 col=11：只比 row[11*2]，不比第 10 格");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        g_dsh_orig3 = OrigEmul;
        uint16_t* row = row_of(0, 0);

        row[10] = 0x2FDu;                              /* 第 10 格命中，第 11 格空 */
        row[11] = 0x0000u;
        DshTlsPair p11 = { 11u, 0x2FDu };
        dsh_tls_set_pair(&p11);

        bool a = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(a == false, "col=11 时不许看第 10 格 => 应为 false，实得 %d", (int)a);
        printf("   row[10]=0x2FD, row[11]=0, 查询=0x2FD  =>  A路(col=11)=%d\n", (int)a);

        row[11] = 0x2FDu;
        bool c = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(c == true, "col=11 命中第 11 格 => 应为 true，实得 %d", (int)c);
        printf("   row[11]=0x2FD, 查询=0x2FD            =>  A路(col=11)=%d\n", (int)c);

        T_OK((uint8_t*)(row + 11) == (uint8_t*)row + 0x16, "第 11 列字节偏移应为 0x16 (11*2)");
        dsh_tls_set_pair(NULL);
    }

    T_CASE("T12", "[3] 第二闸不匹配 ⇒ 退化为 B 路（跳过第 10 格），不是「退化为完整 31 格」");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        g_dsh_orig3 = OrigEmul;
        uint16_t* row = row_of(0, 0);
        row[10] = 0x2FDu;

        DshTlsPair pBad = { 10u, 0x9999u };            /* id 与查询号不等 => 第二闸不过 */
        dsh_tls_set_pair(&pBad);

        bool a   = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        bool ref = RefShadowScan(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(a == false,   "退化到 B 路后第 10 格仍看不见 => false，实得 %d", (int)a);
        T_OK(ref == false, "对照扫描同样 false（两边一致）");
        T_OK(a == ref,     "detour == RefShadowScan");

        row[10] = 0u;
        row[12] = 0x2FDu;                              /* 非第 10 格命中仍必须为真 */
        T_OK(DshDetour3(g_selfp, 0u, 0u, 0x2FDu) == true,
             "同一行第 12 格命中 => true（不是一刀切 false）");
        printf("   TLS={col=10,id=0x9999}, 查询=0x2FD, row[10]=0x2FD: detour=%d ref=%d\n",
               (int)a, (int)ref);
        printf("   row[12]=0x2FD 时 detour=%d\n", (int)DshDetour3(g_selfp, 0u, 0u, 0x2FDu));
        dsh_tls_set_pair(NULL);
    }

    T_CASE("T13", "[4] 跳过第 10 格：只在第 10 格命中的查询，普通路径必须不命中");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        g_dsh_orig3 = OrigEmul;

        uint16_t* row = row_of(0, 0);
        for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i)
            row[i] = (i == DSH_SHADOW_COL) ? 0x2FDu : 0x0000u;

        /* (a) 普通路径 = TLS 空 => B 路（不再直通原函数）=> 第 10 格必须看不见 */
        dsh_tls_set_pair(NULL);
        long oc0 = g_orig_calls;
        bool plain = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(plain == false, "普通路径（TLS 空）看不见第 10 格 => false，实得 %d", (int)plain);
        T_OK(g_orig_calls == oc0, "TLS 空也不再调原函数（B 路自实现）");

        /* (b) B 路（TLS 有值、未定向）=> 同样看不见 */
        DshTlsPair undirected = { 0xFFFFFFFFu, 0x2FDu };
        dsh_tls_set_pair(&undirected);
        bool broad = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(broad == false, "B 路（col=0xFFFFFFFF）同样看不见第 10 格，实得 %d", (int)broad);

        bool ref = RefShadowScan(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(ref == false && ref == plain && ref == broad,
             "对照扫描 = %d，与被测路径一致", (int)ref);

        /* (d) 相邻格不受影响：第 11 格命中照样 true */
        row[10] = 0x0101u;
        row[11] = 0x2FDu;
        T_OK(DshDetour3(g_selfp, 0u, 0u, 0x2FDu) == true, "第 11 格命中 => true（只藏第 10 格）");

        /* (e) 我们自己的键 10 通道还在：私有路径定向比第 10 格 => true */
        row[10] = 0x2FDu;
        row[11] = 0x0000u;
        DshTlsPair p10 = { 10u, 0x2FDu };
        dsh_tls_set_pair(&p10);
        T_OK(DshDetour3(g_selfp, 0u, 0u, 0x2FDu) == true,
             "私有路径 d008={10,0x2FD} 仍能看见第 10 格 => true（键 10 的通道没被砍）");

        printf("   row[10]=0x2FD，其余 30 格全 0，查询=0x2FD\n");
        printf("   普通路径(TLS空)          = %d   ← 必须 0\n", (int)plain);
        printf("   B 路(col=0xFFFFFFFF)     = %d   ← 必须 0\n", (int)broad);
        printf("   对照扫描(跳第10格)  = %d   ← 必须 0（与上两行一致）\n", (int)ref);
        dsh_tls_set_pair(NULL);
    }

    T_CASE("G2", "[7] 抢招修复复现：槽表 slot10=0x40D6 对普通查询隐身，slot12=0x0C19 仍可见");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        g_dsh_orig3 = OrigEmul;
        uint16_t* row = row_of(2, 1);
        row[DSH_SHADOW_COL] = 0x40D6u;
        row[12]             = 0x0C19u;          /* 同行的普通技能 */

        dsh_tls_set_pair(NULL);
        T_OK(DshDetour3(g_selfp, 2u, 1u, 0x40D6u) == false,
             "普通路径查 0x40D6 => 0（看不见第 10 格 = 原版记录过不了首检）");
        T_OK(DshDetour3(g_selfp, 2u, 1u, 0x0C19u) == true,
             "普通路径查 0x0C19（第 12 格）=> 1（只藏第 10 格）");

        DshTlsPair p40 = { 10u, 0x40D6u };
        dsh_tls_set_pair(&p40);
        T_OK(DshDetour3(g_selfp, 2u, 1u, 0x40D6u) == true,
             "私有路径 d008={10,0x40D6} 查 0x40D6 => 1（我们自己的通道）");

        dsh_tls_set_pair(NULL);
        T_OK(DshDetour3(g_selfp, 2u, 1u, 0x40D6u) == false,
             "清空 d008 后再次隐身（状态不残留）");
        printf("   row[10]=0x40D6（合成槽表键 10 的值）, row[12]=0x0C19\n");
        printf("   普通查 0x40D6 → 必须 0 / 普通查 0x0C19 → 必须 1 / 私有查 0x40D6 → 必须 1\n");
    }

    T_CASE("G3", "[7] 回归：RefShadowScan 对照与我们的 B 路**答案一致**（两者都跳第 10 格）");
    {
        fill_rows_deterministic();
        dsh_tls_set_pair(NULL);
        g_dsh_orig3 = OrigEmul;

        long compared = 0, mism = 0;
        for (uint32_t w = 0; w < 0xFu; ++w)
            for (uint32_t s = 0; s < 3u; ++s) {
                const uint16_t* row = row_of(w, s);
                for (uint32_t k = 0; k < 0x100u; ++k) {
                    bool a = DshDetour3(g_selfp, w, s, k);
                    bool b = RefShadowScan(g_selfp, w, s, k);
                    ++compared;
                    if (a != b) ++mism;
                }
                /* 关键样本：第 10 / 11 / 12 格的值各查一遍 */
                for (uint32_t col = 9u; col <= 11u; ++col) {
                    uint32_t v = (uint32_t)row[col];
                    bool a = DshDetour3(g_selfp, w, s, v);
                    bool b = RefShadowScan(g_selfp, w, s, v);
                    ++compared;
                    if (a != b) ++mism;
                }
            }
        T_OK(mism == 0, "%ld / %ld 处 ref != ours（对照与实现分叉）", mism, compared);
        T_OK(compared > 10000, "样本量太小：%ld", compared);

        /* 对照本身有牙：构造第 10 格独命中，ref 必须与原函数分道 */
        {
            uint16_t* row = row_of(0, 0);
            for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i) row[i] = 0u;
            row[DSH_SHADOW_COL] = 0x0666u;
            bool ours = DshDetour3(g_selfp, 0u, 0u, 0x0666u);
            bool ref  = RefShadowScan(g_selfp, 0u, 0u, 0x0666u);
            bool orig = OrigEmul(g_selfp, 0u, 0u, 0x0666u);
            T_OK(ours == false && ref == false && orig == true,
                 "row[10]=0x666：ours=%d / ref=%d / orig=%d（必须 0/0/1）",
                 (int)ours, (int)ref, (int)orig);
        }
        printf("   compared=%ld   mismatched=%ld   (RefShadowScan == our B route)\n", compared, mism);
        dsh_tls_set_pair(NULL);
    }

    T_CASE("T14", "[5] TLS 结构体布局：d008 / d018 / d010 / d014 / d00c / 聚合 0x70 / 对齐");
    {
        T_OK(sizeof(DshTlsPair) == 8,                     "sizeof(DshTlsPair)=%zu", sizeof(DshTlsPair));
        T_OK(offsetof(DshTlsPair, col) == 0,              "Pair.col 应在 +0");
        T_OK(offsetof(DshTlsPair, id) == 4,               "Pair.id  应在 +4");

        T_OK(sizeof(DshTlsRelease) == 0x20,               "sizeof(d018)=%zu", sizeof(DshTlsRelease));
        T_OK(offsetof(DshTlsRelease, button) == 0x10,     "d018.button 应在 +0x10");
        T_OK(offsetof(DshTlsRelease, skill) == 0x14,      "d018.skill  应在 +0x14");
        T_OK(offsetof(DshTlsRelease, time) == 0x18,       "d018.time   应在 +0x18");
        T_OK(offsetof(DshTlsRelease, armed) == 0x1c,      "d018.armed  应在 +0x1c");

        T_OK(sizeof(DshTlsFollow) == 0x18,                "sizeof(d010)=%zu", sizeof(DshTlsFollow));
        T_OK(offsetof(DshTlsFollow, skill) == 0x10,       "d010.skill 必须在 +0x10（不是 +0x18）");
        T_OK(offsetof(DshTlsFollow, armed) == 0x14,       "d010.armed  应在 +0x14");
        T_OK(offsetof(DshTlsFollow, skill) + sizeof(uint32_t) <= sizeof(DshTlsFollow),
             "d010.skill 必须整个落在 0x18 以内");

        T_OK(sizeof(DshTlsHold) == 0x18,                  "sizeof(d014)=%zu", sizeof(DshTlsHold));
        T_OK(offsetof(DshTlsHold, time) == 0x10,          "d014.time 应在 +0x10");
        T_OK(offsetof(DshTlsHold, bits) == 0x14,          "d014.bits 应在 +0x14");

        T_OK(sizeof(DshTlsSub) == 0x20,                   "sizeof(d00c)=%zu", sizeof(DshTlsSub));
        T_OK(offsetof(DshTlsSub, armed) == 0x14,          "d00c.armed 应在 +0x14");
        T_OK(offsetof(DshTlsSub, done) == 0x18,           "d00c.done  应在 +0x18");

        T_OK(sizeof(DshTlsAgg) == 0x70,                   "聚合块总长 %zu，应为 0x70 (112)", sizeof(DshTlsAgg));
        T_OK(offsetof(DshTlsAgg, release) == 0x00,        "Agg.release 应在 +0x00");
        T_OK(offsetof(DshTlsAgg, hold) == 0x20,           "Agg.hold    应在 +0x20");
        T_OK(offsetof(DshTlsAgg, follow) == 0x38,         "Agg.follow  应在 +0x38");
        T_OK(offsetof(DshTlsAgg, sub) == 0x50,            "Agg.sub     应在 +0x50");
        T_OK(offsetof(DshTlsAgg, sub) + sizeof(DshTlsSub) <= sizeof(DshTlsAgg),
             "d00c 溢出聚合块");

        T_OK(__alignof(DshTlsAgg) == 8,                   "聚合块对齐 %zu，应为 8", (size_t)__alignof(DshTlsAgg));
        T_OK(__alignof(DshTlsRelease) == 8,               "d018 对齐应为 8");
        T_OK(__alignof(DshTlsFollow) == 8,                "d010 对齐应为 8");
        T_OK(__alignof(DshTlsHold) == 8,                  "d014 对齐应为 8");
        T_OK(__alignof(DshTlsSub) == 8,                   "d00c 对齐应为 8");
        T_OK(__alignof(DshTlsPair) == 4,                  "d008 对齐应为 4");

        /* 自洽校验：四块之和 == 聚合长度 == 四次 HeapAlloc 请求之和 */
        size_t sum = sizeof(DshTlsRelease) + sizeof(DshTlsHold) + sizeof(DshTlsFollow) + sizeof(DshTlsSub);
        T_OK(sum == 0x70,                                 "四块之和 %zu != 0x70", sum);
        T_OK(sum == sizeof(DshTlsAgg),                    "四块之和与聚合块不等");

        printf("   d008  8 B   col@+0 id@+4\n");
        printf("   d018  0x20  button@+0x10 skill@+0x14 time@+0x18 armed@+0x1c\n");
        printf("   d010  0x18  skill@+0x10  armed@+0x14      <-- skill 在 +0x10，不是 +0x18\n");
        printf("   d014  0x18  time@+0x10   bits@+0x14\n");
        printf("   d00c  0x20  armed@+0x14  done@+0x18\n");
        printf("   Agg   0x%zX  release@0 / hold@0x20 / follow@0x38 / sub@0x50   align=%zu\n",
               sizeof(DshTlsAgg), (size_t)__alignof(DshTlsAgg));
    }

    T_CASE("T15", "[6] d010 越界哨兵：+0x10 可写、+0x18 必须被拒且哨兵完好");
    {
        uint8_t buf[sizeof(DshTlsFollow) + 16];
        memset(buf, 0x00, sizeof buf);
        memset(buf + sizeof(DshTlsFollow), 0xA5, 16);         /* 尾部哨兵 */
        DshTlsFollow* f = (DshTlsFollow*)(void*)buf;

        /* (a) 正规写法：技能号落 +0x10，哨兵不动 */
        uint32_t oob_before = g_dsh_put_oob_count;
        DshPutResult r = dsh_follow_set_skill(f, 0x2FDu);
        uint32_t at10 = *(uint32_t*)(buf + 0x10);
        T_OK(r == DSH_PUT_OK,                              "dsh_follow_set_skill 被拒（应成功）");
        T_OK(at10 == 0x2FDu,                               "技能号必须落在 +0x10，实得 0x%X", at10);
        T_OK(*(uint32_t*)(buf + 0x14) == 0u,               "armed (+0x14) 不该被技能号污染");
        T_OK(*(uint32_t*)(buf + 0x18) == 0xA5A5A5A5u,      "尾部哨兵必须完好（没越界）");
        printf("   写 skill=0x2FD => buf[+0x10]=0x%X, buf[+0x14]=0x%X, 哨兵[+0x18]=0x%08X\n",
               *(uint32_t*)(buf + 0x10), *(uint32_t*)(buf + 0x14), *(uint32_t*)(buf + 0x18));

        DshPutResult bad = dsh_put_u32(buf, sizeof(DshTlsFollow), 0x18u, 0xDEADBEEFu);
        T_OK(bad == DSH_PUT_OOB,                           "写 +0x18 必须返回 OOB，实得 %d", (int)bad);
        T_OK(g_dsh_put_oob_count == oob_before + 1,        "越界计数未增加");
        T_OK(*(uint32_t*)(buf + 0x18) == 0xA5A5A5A5u,      "越界写被拦后哨兵必须完好");
        printf("   写 +0x18 (E4k 的错法) => 返回 OOB=%d, 哨兵仍为 0x%08X, 拦截计数=%u\n",
               (int)(bad == DSH_PUT_OOB), *(uint32_t*)(buf + 0x18), g_dsh_put_oob_count);

        /* (c) 证明这个哨兵"有牙"：绕过检查器直接写穿，哨兵必须变化 */
        uint32_t dead = 0xDEADBEEFu;
        memcpy(buf + 0x18, &dead, 4);
        T_OK(*(uint32_t*)(buf + 0x18) != 0xA5A5A5A5u,
             "哨兵无牙：写穿后检测不到，本测试就失去意义");
        printf("   绕过检查器直接写穿 => 哨兵变为 0x%08X（证明检测有效）\n",
               *(uint32_t*)(buf + 0x18));

        /* (d) armed 走自己的专用入口 */
        memset(buf + sizeof(DshTlsFollow), 0xA5, 16);
        DshPutResult ra = dsh_follow_set_armed(f, 1u);
        T_OK(ra == DSH_PUT_OK,                             "dsh_follow_set_armed 被拒");
        T_OK(*(uint32_t*)(buf + 0x14) == 1u,               "armed 必须落在 +0x14");
        T_OK(*(uint32_t*)(buf + 0x18) == 0xA5A5A5A5u,      "写 armed 不该波及 +0x18");
    }

    T_CASE("T16", "[附加] 私有路径守卫：w>=0xF / s>=3 / T2==NULL / 表空 => false 且不越界读");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        g_dsh_orig3 = OrigEmul;

        DshTlsPair p = { 10u, 0x2FDu };
        dsh_tls_set_pair(&p);

        long rej0 = g_dsh_guard_reject;
        bool a = DshDetour3(g_selfp, 0xFu, 0u, 0x2FDu);
        bool b = DshDetour3(g_selfp, 0u, 3u, 0x2FDu);
        bool c = DshDetour3(NULL,   0u, 0u, 0x2FDu);
        T_OK(a == false && b == false && c == false, "越界参数应被守卫拒绝（false）");
        T_OK(g_dsh_guard_reject >= rej0 + 3, "守卫拒绝计数未增加（%ld -> %ld）", rej0, g_dsh_guard_reject);

        /* 表指针为空 => 与 0x7D8D6A 同款 false */
        set_tbl(NULL);
        bool d = DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        T_OK(d == false, "槽表指针为空时应 false");
        set_tbl(g_tbl);
        printf("   w=0xF / s=3 / T2=NULL / tbl=NULL  => 全部 false，拒绝计数 +%ld\n",
               g_dsh_guard_reject - rej0);
        dsh_tls_set_pair(NULL);
    }

    T_CASE("T17", "[附加] 探针计数：直通 / 私有 / 命中 三条计数都在跑");
    {
        memset(g_tbl, 0, sizeof g_tbl);
        set_tbl(g_tbl);
        g_dsh_orig3 = OrigEmul;
        row_of(0, 0)[10] = 0x2FDu;

        long h0 = g_dsh_hits, p0 = g_dsh_passthru, q0 = g_dsh_private;
        dsh_tls_set_pair(NULL);
        (void)DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        DshTlsPair p = { 10u, 0x2FDu };
        dsh_tls_set_pair(&p);
        (void)DshDetour3(g_selfp, 0u, 0u, 0x2FDu);
        dsh_tls_set_pair(NULL);

        T_OK(g_dsh_hits - h0 == 2,      "hits 应 +2，实得 %ld", g_dsh_hits - h0);
        T_OK(g_dsh_passthru - p0 == 1,  "passthru 应 +1，实得 %ld", g_dsh_passthru - p0);
        T_OK(g_dsh_private - q0 == 1,   "private 应 +1，实得 %ld", g_dsh_private - q0);
        printf("   hits=%ld passthru=%ld private=%ld guard_reject=%ld orig_missing=%ld\n",
               g_dsh_hits, g_dsh_passthru, g_dsh_private, g_dsh_guard_reject, g_dsh_orig_missing);
        T_OK(g_dsh_orig_missing == 0, "orig 从未缺装配（应为 0）");
    }

    printf("\n============================================================\n");
    printf(" RESULT:  PASS = %d    FAIL = %d    TOTAL = %d\n", g_pass, g_fail, g_pass + g_fail);
    printf("============================================================\n");
    if (g_fail == 0)
        printf(" 全部通过\n");
    else
        printf(" 有 %d 项未过 \n", g_fail);
    return (g_fail == 0) ? 0 : 1;
}

/* ---- K23 合并自检入口的计数出口（本 TU 内 static 计数，唯一出口） ---- */
int hook3_suite_pass(void)  { return g_pass; }
int hook3_suite_fail(void)  { return g_fail; }
int hook3_suite_total(void) { return g_pass + g_fail; }
