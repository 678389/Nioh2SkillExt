/* K2 和 K3 共用线程局部存储。D008 保存临时指针，其他状态在首次使用时分配并清零。 */
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#if defined(_MSC_VER)
#  define DSH_ALIGN(n)            __declspec(align(n))
#else
#  define DSH_ALIGN(n)            _Alignas(n)
#endif

#if defined(__cplusplus)
#  define DSH_STATIC_ASSERT(c, m) static_assert(c, m)
#else
#  define DSH_STATIC_ASSERT(c, m) _Static_assert(c, m)
#endif

typedef struct DSH_ALIGN(4) DshTlsPair {
    uint32_t col;   /* +0x00  10 / 11 / 0xFFFFFFFF(=未定向) */
    uint32_t id;    /* +0x04  *(uint32_t*)(rec+0x2C)；要求 rec+0x2E == 0，否则第二闸静默失败 */
} DshTlsPair;

DSH_STATIC_ASSERT(sizeof(DshTlsPair) == 8,       "d008 = 2 x u32，写多 1 个 dword 就覆盖 dec_cond 的栈局部量");
DSH_STATIC_ASSERT(offsetof(DshTlsPair, col) == 0, "第三钩用 [0] 读 col");
DSH_STATIC_ASSERT(offsetof(DshTlsPair, id) == 4,  "第三钩用 [1] 读 id");

typedef struct DSH_ALIGN(8) DshTlsRelease {
    void*    actor;    /* +0x00  记录指针（多 actor 时用来判"这是同一条记录吗"） */
    void*    obj;      /* +0x08  *(void**)(actor[0x0b] + 0x20) */
    uint32_t button;   /* +0x10  (uint32_t)(uint16_t)rec+0x14 */
    uint32_t skill;
    float    time;     /* +0x18  actor+0x28 的位型 */
    uint32_t armed;    /* +0x1c  0/1；决定它是否参与 */
} DshTlsRelease;

DSH_STATIC_ASSERT(sizeof(DshTlsRelease) == 0x20,              "HeapAlloc 请求就是 0x20（dec_cond.c:150）");
DSH_STATIC_ASSERT(offsetof(DshTlsRelease, button) == 0x10,    "dec_cond.c:162");
DSH_STATIC_ASSERT(offsetof(DshTlsRelease, skill)  == 0x14,    "dec_hook2.c:54");
DSH_STATIC_ASSERT(offsetof(DshTlsRelease, time)   == 0x18,    "dec_cond.c:164");
DSH_STATIC_ASSERT(offsetof(DshTlsRelease, armed)  == 0x1c,    "dec_hook2.c:52");

typedef struct DSH_ALIGN(8) DshTlsFollow {
    void*    actor;    /* +0x00 */
    void*    obj;      /* +0x08  *(void**)(actor+0x58)+0x20 */
    uint32_t skill;
    uint32_t armed;    /* +0x14  1 = 已布防 */
} DshTlsFollow;

DSH_STATIC_ASSERT(sizeof(DshTlsFollow) == 0x18,             "HeapAlloc 请求就是 0x18（dec_h47f0.c:15）");
DSH_STATIC_ASSERT(offsetof(DshTlsFollow, skill) == 0x10,     "dec_h47f0.c:23");
DSH_STATIC_ASSERT(offsetof(DshTlsFollow, armed) == 0x14,     "dec_h47f0.c:24");
/* 编译期就堵死"技能号写到 +0x18"这一种写法：字段必须整个落在 0x18 以内 */
DSH_STATIC_ASSERT(offsetof(DshTlsFollow, skill) + sizeof(uint32_t) <= sizeof(DshTlsFollow),
                  "d010 技能号越界：+0x18 是堆越界 8 字节（E4k 的错）");

typedef struct DSH_ALIGN(8) DshTlsHold {
    void*    actor;    /* +0x00 */
    void*    obj;      /* +0x08  *(void**)(actor[0x0b]+0x20) */
    float    time;     /* +0x10  上一次观测的 actor+0x28 */
    uint32_t bits;     /* +0x14  1u << (rec+0x0B & 0x1F) */
} DshTlsHold;

DSH_STATIC_ASSERT(sizeof(DshTlsHold) == 0x18,          "HeapAlloc 请求就是 0x18（dec_hook2.c:321）");
DSH_STATIC_ASSERT(offsetof(DshTlsHold, time) == 0x10,   "dec_hook2.c:340");
DSH_STATIC_ASSERT(offsetof(DshTlsHold, bits) == 0x14,   "dec_hook2.c:346");

typedef struct DSH_ALIGN(8) DshTlsSub {
    void*    actor;    /* +0x00 */
    void*    obj;      /* +0x08 */
    float    time;     /* +0x10 */
    uint32_t armed;    /* +0x14 */
    uint32_t done;     /* +0x18 */
    uint32_t _pad;     /* +0x1c  预留 */
} DshTlsSub;

DSH_STATIC_ASSERT(sizeof(DshTlsSub) == 0x20,           "HeapAlloc 请求就是 0x20（dec_hook2.c:258）");
DSH_STATIC_ASSERT(offsetof(DshTlsSub, armed) == 0x14,   "dec_h4890.c:17");
DSH_STATIC_ASSERT(offsetof(DshTlsSub, done)  == 0x18,   "dec_h4890.c:20");

typedef struct DSH_ALIGN(8) DshTlsAgg {
    DshTlsRelease release;   /* +0x00  0x20   ← d018 */
    DshTlsHold    hold;      /* +0x20  0x18   ← d014 */
    DshTlsFollow  follow;    /* +0x38  0x18   ← d010 */
    DshTlsSub     sub;       /* +0x50  0x20   ← d00c */
} DshTlsAgg;

DSH_STATIC_ASSERT(sizeof(DshTlsAgg) == 0x70,                    "四块堆内存合计 0x70 = 112 B");
DSH_STATIC_ASSERT(offsetof(DshTlsAgg, release) == 0x00,          "d018 排头");
DSH_STATIC_ASSERT(offsetof(DshTlsAgg, hold)    == 0x20,          "0x00 + 0x20");
DSH_STATIC_ASSERT(offsetof(DshTlsAgg, follow)  == 0x38,          "0x20 + 0x18");
DSH_STATIC_ASSERT(offsetof(DshTlsAgg, sub)     == 0x50,          "0x38 + 0x18");
DSH_STATIC_ASSERT(offsetof(DshTlsAgg, sub) + sizeof(DshTlsSub) <= sizeof(DshTlsAgg),
                  "d00c 不能越出聚合块");

extern uint32_t g_dsh_tls_d008;   /* TLS_OUT_OF_INDEXES = 未初始化 */
extern uint32_t g_dsh_tls_agg;

typedef void* (*DshAllocFn)(size_t bytes_zeroed);
extern DshAllocFn g_dsh_alloc;

bool  dsh_tls_init(void);         /* 幂等。false = TlsAlloc 失败 */
void  dsh_tls_exit(void);

DshTlsPair* dsh_tls_get_pair(void);          /* 可空：空 = 不在私有窗口内 */
void        dsh_tls_set_pair(DshTlsPair* p);

DshTlsAgg*  dsh_tls_get_agg(void);           /* 首次调用按需零初始化分配；可空 */

typedef enum DshPutResult {
    DSH_PUT_OK  = 0,
    DSH_PUT_OOB = 1     /* 越界被拒：目标字节不在 [blk, blk+cap) 内 */
} DshPutResult;

DshPutResult dsh_put_u32(void* blk, size_t cap, size_t off, uint32_t value);
DshPutResult dsh_put_ptr(void* blk, size_t cap, size_t off, void* value);
DshPutResult dsh_put_f32(void* blk, size_t cap, size_t off, float value);

/* d010 的专用写入口（偏移来自 offsetof，禁裸字面量） */
DshPutResult dsh_follow_set_skill(DshTlsFollow* f, uint32_t skill);
DshPutResult dsh_follow_set_armed(DshTlsFollow* f, uint32_t armed);

/* 被拒次数（自检用来证明边界检查真的开过火） */
extern uint32_t g_dsh_put_oob_count;
