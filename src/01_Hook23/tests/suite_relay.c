/* 在测试进程的自有内存中检查转接距离、边界、失败回退和调用结果。 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "k23_relay.h"

static int g_pass = 0;
static int g_fail = 0;
static int g_total = 0;

#define RC(cond, ...)                                                         \
    do {                                                                      \
        g_total++;                                                            \
        if (cond) { g_pass++; printf("  PASS  "); }                            \
        else      { g_fail++; printf("  FAIL  "); }                            \
        printf(__VA_ARGS__);                                                  \
        printf("\n");                                                         \
    } while (0)

typedef struct RcArena {
    void* page[4];
    int   limit;        /* 最多发几页                        */
    int   next;
    int   alloc_calls;
    int   free_calls;
    int   fail;         /* 1 = 一律返回 NULL（模拟 near 耗尽）*/
} RcArena;

static void* rc_alloc(void* ctx, unsigned len)
{
    RcArena* a = (RcArena*)ctx;
    a->alloc_calls++;
    if (a->fail) return NULL;
    if (len > K23_RELAY_PAGE) return NULL;
    if (a->next >= a->limit) return NULL;
    return a->page[a->next++];
}

static void rc_free(void* ctx, void* p)
{
    RcArena* a = (RcArena*)ctx;
    a->free_calls++;
    (void)p;
}

static const uint8_t kSite16[16] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0xA5, 0x5A, 0xA5, 0x5A, 0xA5
};

int relay_suite_main(void)
{
    HMODULE  host_mod = GetModuleHandleW(NULL);
    uint64_t host     = (uint64_t)(uintptr_t)host_mod;
    uint64_t site2    = host + 0x87BE70ull;      /* 第二钩站点（host 内） */
    uint64_t site3    = host + 0x7D8D60ull;      /* 第三钩站点（host 内） */

    uint64_t far2     = site2 + 0x2BAD70000ull;
    uint64_t far3     = site3 + 0x1BAD70000ull;

    printf("\n============================================================================\n");
    printf(" R. 近距中继（relay cave）—— 站点 E9 -> cave 的 FF 25 -> detour\n");
    printf("    host=0x%llX  self 侧 detour 距离 = 0x2BAD70000（合成距离）\n",
           (unsigned long long)host);
    printf("============================================================================\n");

    printf("\n---------------- R-A. 远距 detour（≈11.7 GB）⇒ 自动走 cave 中继 ----------------\n");
    {
        K23RelayAllocator sysa = k23_relay_sys_allocator;   /* 真分配器 */
        K23RelayPlan plan;
        char why[160];
        int  ok;

        sysa.ctx = (void*)(uintptr_t)host;     /* cave 必须落在 host 附近 */
        memset(&plan, 0, sizeof(plan));

        ok = k23_relay_plan(site2, far2, 5u, &sysa, &plan, why, sizeof(why));

        RC(ok == 1,
           "远距 detour（dist = 0x%llX B）⇒ 规划成功（走中继，不再拒绝）",
           (unsigned long long)(far2 - site2));
        RC(plan.mode == K23_RELAY_MODE_RELAY, "mode = RELAY（不是 DIRECT）");
        RC(k23_rel32_fits(site2, far2) == 0,
           "反向对照：detour 本身确实在 ±2 GB 外（直跳不可能）");
        RC(plan.relay_va != 0ull,
           "relay_va = 0x%llX（真 VirtualAlloc 页）",
           (unsigned long long)plan.relay_va);
        RC(k23_rel32_fits(site2, plan.relay_va) == 1,
           "cave 落在站点 ±2 GB 内（site dist = %lld B）",
           (long long)plan.site_dist);

        RC(plan.site_patch[0] == 0xE9u, "站点首字节 = E9");
        RC(k23_rel32_decode(plan.site_patch, site2) == plan.relay_va,
           "站点 E9 反解 = 0x%llX == cave（rel32 解码回来的地址 == cave 地址）",
           (unsigned long long)k23_rel32_decode(plan.site_patch, site2));

        /* cave 形态：FF 25 00 00 00 00 + imm64(detour) */
        {
            const uint8_t* cave = (const uint8_t*)(uintptr_t)plan.relay_va;
            uint64_t tgt = 0;

            RC(cave[0] == 0xFFu && cave[1] == 0x25u &&
               cave[2] == 0x00u && cave[3] == 0x00u &&
               cave[4] == 0x00u && cave[5] == 0x00u,
               "cave = FF 25 00 00 00 00（jmp qword ptr [rip+0]）");

            memcpy(&tgt, cave + 6, 8);
            RC(tgt == far2,
               "cave 里 imm64 = 0x%llX == detour（中继终点正确）",
               (unsigned long long)tgt);
            RC(K23_RELAY_LEN == 14u, "中继体长度 = %u B（6 + 8）", (unsigned)K23_RELAY_LEN);
        }

        /* 真页证据：同页可写可读（不是"假装分配"的栈缓冲） */
        {
            uint8_t* cave = (uint8_t*)(uintptr_t)plan.relay_va;
            cave[K23_RELAY_LEN] = 0x5A;
            RC(cave[K23_RELAY_LEN] == 0x5A,
               "cave 是真 VirtualAlloc 页（offset 14 写入 0x5A 后读回一致）");
        }

        /* 同一远距下的 K3 形态：7 B 覆盖 = E9 rel32 + 2 x NOP */
        {
            K23RelayPlan p7;
            int ok7;
            memset(&p7, 0, sizeof(p7));
            ok7 = k23_relay_plan(site3, far3, 7u, &sysa, &p7, why, sizeof(why));
            RC(ok7 == 1 && p7.mode == K23_RELAY_MODE_RELAY,
               "K3（7 B 覆盖）同样走中继");
            RC(ok7 == 1 && p7.site_patch[5] == 0x90u && p7.site_patch[6] == 0x90u,
               "7 B 覆盖尾部 = 90 90（覆盖长度仍 = prologue 长度）");
            RC(ok7 == 1 && k23_rel32_decode(p7.site_patch, site3) == p7.relay_va,
               "K3 形态 E9 反解 == 其 cave");
            RC(ok7 == 1 && p7.relay_va != plan.relay_va,
               "K3 的 cave 与 K2 的 cave 是两页（0x%llX vs 0x%llX）",
               (unsigned long long)p7.relay_va, (unsigned long long)plan.relay_va);
            if (ok7 == 1) k23_relay_free_near(NULL, (void*)(uintptr_t)p7.relay_va);
        }

        k23_relay_free_near(NULL, (void*)(uintptr_t)plan.relay_va);
    }

    printf("\n---------------- R-B. cave 分配失败 ⇒ 拒绝装钩 + 站点 16 B 一字未改 ----------------\n");
    {
        uint8_t          buf[16];
        K23RelayPlan     plan;
        RcArena          arena;
        K23RelayAllocator faker;
        char             why[160];
        int              ok;

        memcpy(buf, kSite16, sizeof(buf));            /* 合成站点副本 */
        memset(&plan, 0xCC, sizeof(plan));            /* 哨兵：失败时 plan 一个字节都不许动 */
        memset(&arena, 0, sizeof(arena));
        arena.fail = 1;                               /* 模拟 ±2 GB 内再也拿不到页 */
        faker.alloc = rc_alloc;
        faker.free  = rc_free;
        faker.ctx   = &arena;

        ok = k23_relay_plan(site2, far2, 5u, &faker, &plan, why, sizeof(why));

        RC(ok == 0, "分配器返回 NULL ⇒ 规划失败（拒绝装钩）");
        RC(strstr(why, K23_RELAY_WHY_UNAVAILABLE) != NULL,
           "失败原因写清 \"%s\"（原文：%s）", K23_RELAY_WHY_UNAVAILABLE, why);
        RC(arena.alloc_calls == 1,
           "分配器只被调用 %d 次（没有偷偷在别处重试）", arena.alloc_calls);

        {
            const uint8_t* p = (const uint8_t*)&plan;
            unsigned i;
            int sentinel_ok = 1;
            for (i = 0; i < sizeof(plan); ++i) {
                if (p[i] != 0xCCu) { sentinel_ok = 0; break; }
            }
            RC(sentinel_ok, "失败时 plan 全 0xCC 哨兵未动（out 一个字节都没写）");
        }

        RC(k23_relay_commit(buf, 5u, NULL) == 0, "commit(NULL) ⇒ 0（没有 plan 就绝不落笔）");
        RC(memcmp(buf, kSite16, 16) == 0,
           "站点 16 B 缓冲逐字节未变（拒绝 = 零写入，16/16 字节相同）");
        RC(k23_relay_commit(buf, 5u, &plan) == 0,
           "commit(非法 plan) ⇒ 0（哨兵 mode 被识破）");
        RC(memcmp(buf, kSite16, 16) == 0, "仍然一字未改");
    }

    printf("\n---------------- R-C. 近距 detour ⇒ 仍直接 E9，不分配 cave ----------------\n");
    {
        uint64_t         near_detour = site2 + 0x1000ull;   /* 同模块内，够得着 */
        K23RelayPlan     plan;
        RcArena          arena;
        K23RelayAllocator faker;
        char             why[160];
        int              ok;

        memset(&plan, 0, sizeof(plan));
        memset(&arena, 0, sizeof(arena));
        arena.limit = 4;
        faker.alloc = rc_alloc;
        faker.free  = rc_free;
        faker.ctx   = &arena;

        ok = k23_relay_plan(site2, near_detour, 5u, &faker, &plan, why, sizeof(why));

        RC(ok == 1, "近距（dist = 0x%llX）⇒ 规划成功", (unsigned long long)(near_detour - site2));
        RC(plan.mode == K23_RELAY_MODE_DIRECT, "mode = DIRECT（仍走直跳）");
        RC(plan.relay_va == 0ull, "relay_va = 0（没有分配 cave）");
        RC(arena.alloc_calls == 0,
           "分配器调用次数 = %d（快路径不退化，不白占一页）", arena.alloc_calls);
        RC(k23_rel32_decode(plan.site_patch, site2) == near_detour,
           "E9 直接解回 detour = 0x%llX",
           (unsigned long long)k23_rel32_decode(plan.site_patch, site2));
    }

    printf("\n---------------- R-D. 两钩同时走中继 ⇒ 各自 cave 互不覆盖 ----------------\n");
    {
        void*  pa = k23_relay_alloc_near((void*)(uintptr_t)host, K23_RELAY_PAGE);
        void*  pb = k23_relay_alloc_near((void*)(uintptr_t)host, K23_RELAY_PAGE);
        RcArena          arena;
        K23RelayAllocator faker;
        K23RelayPlan     plan2;
        K23RelayPlan     plan3;
        uint8_t          body2[K23_RELAY_LEN];
        uint8_t          body3[K23_RELAY_LEN];
        char             why[160];
        int              ok2, ok3;

        RC(pa != NULL && pb != NULL && pa != pb,
           "真分配到手两页：0x%llX / 0x%llX（两次 VirtualAlloc 拿到不同页）",
           (unsigned long long)(uintptr_t)pa, (unsigned long long)(uintptr_t)pb);

        memset(&arena, 0, sizeof(arena));
        arena.page[0] = pa;
        arena.page[1] = pb;
        arena.limit   = 2;
        faker.alloc = rc_alloc;
        faker.free  = rc_free;
        faker.ctx   = &arena;

        memset(&plan2, 0, sizeof(plan2));
        memset(&plan3, 0, sizeof(plan3));

        ok2 = k23_relay_plan(site2, far2, 5u, &faker, &plan2, why, sizeof(why));
        /* 第一钩写完 cave 之后立刻留底：第二钩写自己的 cave 不许碰到它 */
        if (ok2 == 1) memcpy(body2, (const uint8_t*)(uintptr_t)plan2.relay_va, K23_RELAY_LEN);

        ok3 = k23_relay_plan(site3, far3, 7u, &faker, &plan3, why, sizeof(why));
        if (ok3 == 1) memcpy(body3, (const uint8_t*)(uintptr_t)plan3.relay_va, K23_RELAY_LEN);

        RC(ok2 == 1 && ok3 == 1, "两钩都规划成中继（分配器被调用 %d 次）", arena.alloc_calls);
        RC(arena.alloc_calls == 2, "分配器被调用 2 次（每钩各申请自己的页）");
        RC(plan2.relay_va != plan3.relay_va,
           "两个 cave 地址不同：0x%llX vs 0x%llX（互不覆盖）",
           (unsigned long long)plan2.relay_va, (unsigned long long)plan3.relay_va);
        RC(plan2.target_va != plan3.target_va, "两个 E9 落点不同（各指自己那页的 FF 25）");

        /* 各自的 FF 25 目标 = 各自的 detour，且互不相同 */
        {
            uint64_t t2 = 0, t3 = 0;
            if (ok2 == 1) memcpy(&t2, body2 + 6, 8);
            if (ok3 == 1) memcpy(&t3, body3 + 6, 8);
            RC(t2 == far2, "第 1 页 imm64 = 0x%llX == 第二钩 detour", (unsigned long long)t2);
            RC(t3 == far3, "第 2 页 imm64 = 0x%llX == 第三钩 detour", (unsigned long long)t3);
            RC(t2 != t3, "两个 FF 25 目标互不相同（各跳各的 detour）");
        }
        RC(memcmp(body2, body3, K23_RELAY_LEN) != 0,
           "两页 14 B 中继体内容不同（真的各写各的）");

        /* 第二钩写完之后，第一页仍是最初那 14 B（逐字节） */
        {
            int same = 1;
            if (ok2 == 1) {
                const uint8_t* again = (const uint8_t*)(uintptr_t)plan2.relay_va;
                same = (memcmp(again, body2, K23_RELAY_LEN) == 0);
            }
            RC(ok2 == 1 && same, "第 1 页在第二钩写完之后逐字节未变（互不覆盖）");
        }

        /* 站点字节：各自 E9 反解回各自 cave */
        RC(ok2 == 1 && k23_rel32_decode(plan2.site_patch, site2) == plan2.relay_va,
           "第二钩站点 E9 反解 == 自己那页");
        RC(ok3 == 1 && k23_rel32_decode(plan3.site_patch, site3) == plan3.relay_va,
           "第三钩站点 E9 反解 == 自己那页");

        /* commit 到两个独立缓冲：只覆盖各自 cover_len，边界外不动 */
        {
            uint8_t a16[16], b16[16];
            memset(a16, 0x11, sizeof(a16));
            memset(b16, 0x22, sizeof(b16));
            RC(ok2 == 1 && k23_relay_commit(a16, 5u, &plan2) == 1 &&
                          memcmp(a16, plan2.site_patch, 5) == 0 && a16[5] == 0x11u,
               "K2 commit 只写 5 B，offset 5 起保持原样");
            RC(ok3 == 1 && k23_relay_commit(b16, 7u, &plan3) == 1 &&
                          memcmp(b16, plan3.site_patch, 7) == 0 && b16[7] == 0x22u,
               "K3 commit 只写 7 B，offset 7 起保持原样");
        }

        /* 清理（真页必须整页释放；顺序在全部断言之后） */
        if (ok2 == 1 || ok3 == 1) {
            if (ok2 == 1) k23_relay_free_near(NULL, (void*)(uintptr_t)plan2.relay_va);
            if (ok3 == 1) k23_relay_free_near(NULL, (void*)(uintptr_t)plan3.relay_va);
        } else {
            if (pa != NULL) k23_relay_free_near(NULL, pa);
            if (pb != NULL) k23_relay_free_near(NULL, pb);
        }
    }

    printf("\n---------------- R-E. rel32 边界 ----------------\n");
    {
        uint8_t  enc[5];
        uint64_t lo = host + 0x100000ull;

        RC(k23_rel32_fits(lo, lo + 5ull + 0x7FFF0000ull) == 1,
           "正向 +0x7FFF0000 恰好够得着（上限，留 64 KiB 余量）");
        RC(k23_rel32_fits(lo, lo + 5ull + 0x7FFF0001ull) == 0,
           "正向 +0x7FFF0001 超界（差一字节也不行）");
        RC(k23_rel32_fits(lo, lo + 5ull - 0x7FFF0000ull) == 1, "负向 -0x7FFF0000 够得着");
        RC(k23_rel32_fits(lo, lo + 5ull - 0x7FFF0001ull) == 0, "负向 -0x7FFF0001 超界");
        RC(k23_rel32_dist(lo, lo + 5ull + 0x1000ull) == 0x1000ll,
           "位移基准 = 下一条指令（site + 5）");

        RC(k23_rel32_encode(enc, lo, lo + 5ull + 0x1234ull) == 1 &&
           k23_rel32_decode(enc, lo) == lo + 5ull + 0x1234ull,
           "编码 → 反解往返一致");
        RC(k23_rel32_encode(enc, lo, lo + 5ull + 0x90000000ull) == 0,
           "超出 int32 物理边界 ⇒ 编码拒绝（不产出溢出的 E9）");
        {
            uint8_t bad[5] = { 0x90, 0x00, 0x00, 0x00, 0x00 };
            RC(k23_rel32_decode(bad, lo) == 0ull, "非 E9 首字节 ⇒ 反解返回 0");
        }
    }

    printf("\n---------------- R-F. plan 参数闸 ----------------\n");
    {
        K23RelayPlan     plan;
        K23RelayAllocator sysa = k23_relay_sys_allocator;
        char             why[160];

        sysa.ctx = (void*)(uintptr_t)host;
        memset(&plan, 0xCC, sizeof(plan));
        RC(k23_relay_plan(0ull, far2, 5u, &sysa, &plan, why, sizeof(why)) == 0, "site = 0 被拒");
        RC(k23_relay_plan(site2, 0ull, 5u, &sysa, &plan, why, sizeof(why)) == 0, "detour = 0 被拒");
        RC(k23_relay_plan(site2, far2, 6u, &sysa, &plan, why, sizeof(why)) == 0,
           "cover_len = 6 被拒（只认 5 / 7）");
        RC(k23_relay_plan(site2, far2, 5u, NULL, &plan, why, sizeof(why)) == 0,
           "分配器为空且直跳够不着 ⇒ 拒绝（不硬写一个到不了的 E9）");
    }

    printf("\n---------------- R-G. 端到端执行：E9 -> FF 25 -> detour（真 CPU）----------------\n");
    {
        void*  sitePage = k23_relay_alloc_near((void*)(uintptr_t)host, K23_RELAY_PAGE);
        void*  detPage  = k23_relay_alloc_near((void*)(uintptr_t)host, K23_RELAY_PAGE);
        K23RelayAllocator sysa = k23_relay_sys_allocator;
        K23RelayPlan plan;
        char   why[160];
        uint64_t site_va;
        int    ok;

        RC(sitePage != NULL && detPage != NULL && sitePage != detPage,
           "拿到两页可执行内存：site=0x%llX det=0x%llX",
           (unsigned long long)(uintptr_t)sitePage, (unsigned long long)(uintptr_t)detPage);

        site_va = (uint64_t)(uintptr_t)sitePage;
        sysa.ctx = (void*)(uintptr_t)host;
        memset(&plan, 0, sizeof(plan));

        /* detour 假装在 site 外 0x90000000（> ±2 GB）⇒ 必须走中继 */
        ok = k23_relay_plan(site_va, site_va + 0x90000000ull, 5u, &sysa,
                            &plan, why, sizeof(why));
        RC(ok == 1 && plan.mode == K23_RELAY_MODE_RELAY,
           "远距 detour ⇒ RELAY（cave=0x%llX）", (unsigned long long)plan.relay_va);
        RC(ok == 1 && k23_rel32_decode(plan.site_patch, site_va) == plan.relay_va,
           "站点 E9 反解 == cave");

        if (ok == 1 && sitePage != NULL && detPage != NULL) {
            uint8_t* site = (uint8_t*)sitePage;
            uint8_t* cave = (uint8_t*)(uintptr_t)plan.relay_va;
            uint8_t* det  = (uint8_t*)detPage;
            uint64_t det_va = (uint64_t)(uintptr_t)detPage;
            int (*fn)(void);
            int got;

            /* detour 本体：mov eax,0x1234 ; ret */
            det[0] = 0xB8; det[1] = 0x34; det[2] = 0x12; det[3] = 0x00;
            det[4] = 0x00; det[5] = 0xC3;
            FlushInstructionCache(GetCurrentProcess(), det, 6);

            /* 站点：E9 rel32 -> cave，其余 0xC3 只是安全网（E9 一定先跳走） */
            memcpy(site, plan.site_patch, 5);
            site[5] = 0xC3;
            FlushInstructionCache(GetCurrentProcess(), site, 6);

            /* 把 cave 的 imm64 换成本进程内的真实函数地址（形态不变） */
            memcpy(cave + 6, &det_va, 8);
            FlushInstructionCache(GetCurrentProcess(), cave, K23_RELAY_LEN);

            fn  = (int (*)(void))(void*)site;
            got = fn();
            RC(got == 0x1234,
               "执行级中继：site E9 -> cave FF 25 -> detour 返回 0x%X（期望 0x1234）", got);

            /* 站点被 E9 覆盖后，offset 5.. 未动（安全网 0xC3 仍在原处） */
            RC(site[5] == 0xC3u, "E9 只吃 5 B，站点 offset 5 原样");
        }

        if (sitePage != NULL) k23_relay_free_near(NULL, sitePage);
        if (detPage  != NULL) k23_relay_free_near(NULL, detPage);
        if (ok == 1)          k23_relay_free_near(NULL, (void*)(uintptr_t)plan.relay_va);
    }

    printf("\n--- R 段结果：PASS %d / FAIL %d / 共 %d ---\n", g_pass, g_fail, g_total);
    return (g_fail == 0) ? 0 : 1;
}

int relay_suite_pass(void)  { return g_pass; }
int relay_suite_fail(void)  { return g_fail; }
int relay_suite_total(void) { return g_total; }
