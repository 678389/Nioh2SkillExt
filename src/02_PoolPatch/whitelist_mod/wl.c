/* =====================================================================
 * wl.c —— 白名单模块实现：排序数组（稀疏集合）+ 32 B 位图「门」+ 二分
 * ---------------------------------------------------------------------
 * 选型理由见 wl.h 顶部注释（含与「65536 项宽表」「两级位图」的内存/速度对账）。
 *
 * 不变式（自检 T0 逐条验）
 *   I1 g_tbl[0..g_n) 按 id 严格升序；
 *   I2 id 不重复；
 *   I3 bits ∈ {1,2,3}（0 的条目一律删除，不滞留）；
 *   I4 g_gate 的某位为 1 ⟺ 表内存在 id>>8 == 该块号的条目。
 * ===================================================================== */
#include "wl.h"

#include <string.h>

static WlEntry g_tbl[WL_CAP];      /* 运行期可变副本（Wl_Init 从 WL_INIT 拷入） */
static int     g_n;                /* 当前条目数 */
static uint32_t g_gate[8];         /* 256 bit：按 id>>8 的块存在性（32 B，1 条 cache line 内） */

/* ---------------- 内部工具 ---------------- */
static inline unsigned gate_word(unsigned blk) { return blk >> 5; }
static inline uint32_t gate_mask(unsigned blk) { return 1u << (blk & 31u); }

static inline int gate_has(unsigned blk)
{
    return (g_gate[gate_word(blk)] & gate_mask(blk)) != 0u;
}
static inline void gate_set(unsigned blk)
{
    g_gate[gate_word(blk)] |= gate_mask(blk);
}
static inline void gate_clr(unsigned blk)
{
    g_gate[gate_word(blk)] &= ~gate_mask(blk);
}

/* 有序数组里的 lower_bound：返回第一个 id >= key 的下标（0..g_n） */
static int lower_bound(uint16_t key)
{
    int lo = 0, hi = g_n;
    while (lo < hi) {
        int mid = lo + ((hi - lo) >> 1);
        if (g_tbl[mid].id < key) lo = mid + 1;
        else                     hi = mid;
    }
    return lo;
}

static void gate_rebuild(void)
{
    memset(g_gate, 0, sizeof g_gate);
    for (int i = 0; i < g_n; ++i) gate_set((unsigned)(g_tbl[i].id >> 8));
}

/* ---------------- 生命周期 ---------------- */
void Wl_Init(void)
{
    if (WL_INIT_COUNT > (unsigned)WL_CAP) {   /* 编译期表超过容量：截断而不是越界 */
        g_n = WL_CAP;
    } else {
        g_n = (int)WL_INIT_COUNT;
    }
    memcpy(g_tbl, WL_INIT, (size_t)g_n * sizeof(WlEntry));
    gate_rebuild();
}

void Wl_Clear(void)
{
    g_n = 0;
    memset(g_gate, 0, sizeof g_gate);
}

/* ---------------- v2 新增：任意表载入 / 只读访问器 ---------------- */
int Wl_InitTable(const WlEntry* tbl, unsigned n)
{
    if (!tbl || n == 0u) { Wl_Clear(); return 0; }
    if (n > (unsigned)WL_CAP) n = WL_CAP;          /* 截断而不是越界 */
    g_n = (int)n;
    memcpy(g_tbl, tbl, (size_t)n * sizeof(WlEntry));
    gate_rebuild();
    return g_n;
}

int Wl_FindIndex(uint32_t skillId)
{
    int i;
    if (skillId > WL_ID_MAX) return -1;
    i = lower_bound((uint16_t)skillId);
    if (i >= g_n || g_tbl[i].id != (uint16_t)skillId) return -1;
    return i;
}

int Wl_RawCount(void) { return g_n; }

const WlEntry* Wl_RawAt(int index)
{
    if (index < 0 || index >= g_n) return 0;
    return &g_tbl[index];
}

/* ---------------- 改表 ---------------- */
bool Wl_TrySet(uint32_t skillId, uint8_t bits)
{
    if (skillId > WL_ID_MAX) return false;       /* 号越界 */
    bits &= WL_BITS_BOTH;

    uint16_t key = (uint16_t)skillId;
    unsigned blk = (unsigned)(key >> 8);
    int i = lower_bound(key);
    int found = (i < g_n && g_tbl[i].id == key);

    if (found) {
        if (bits == 0u) {                        /* 删除 */
            memmove(&g_tbl[i], &g_tbl[i + 1], (size_t)(g_n - i - 1) * sizeof(WlEntry));
            --g_n;
            /* 块内最后一个条目被删掉 ⇒ 清门。有序数组里同块条目连续，只看左右邻居。 */
            int still = 0;
            if (i < g_n && (unsigned)(g_tbl[i].id >> 8) == blk)     still = 1;
            if (!still && i > 0 && (unsigned)(g_tbl[i - 1].id >> 8) == blk) still = 1;
            if (!still) gate_clr(blk);
        } else {                                 /* 改值（不动顺序，只改字节） */
            g_tbl[i].bits = bits;
            if (!gate_has(blk)) gate_set(blk);   /* 理论不可达：存在即已置位 */
        }
        return true;
    }

    if (bits == 0u) return true;                 /* 删不存在的：幂等成功 */

    if (g_n >= WL_CAP) return false;             /* 容量满 */
    memmove(&g_tbl[i + 1], &g_tbl[i], (size_t)(g_n - i) * sizeof(WlEntry));
    g_tbl[i].id   = key;
    g_tbl[i].bits = bits;
    g_tbl[i].aux  = WL_AUX_MAKE(0u, 0u);         /* 运行期新增：无参考值、无证据级别 */
    ++g_n;
    gate_set(blk);
    return true;
}

void Wl_Set(uint32_t skillId, uint8_t bits)
{
    (void)Wl_TrySet(skillId, bits);              /* 失败（越界/容量满）静默：签名要求 void */
}

/* ---------------- 查表 ---------------- */
bool Wl_CanOccupy(uint32_t skillId, unsigned slot)
{
    unsigned bit;
    if (slot == WL_SLOT10)      bit = WL_BIT_SLOT10;
    else if (slot == WL_SLOT11) bit = WL_BIT_SLOT11;
    else                        return false;

    if (skillId > WL_ID_MAX) return false;
    if (!gate_has((unsigned)(skillId >> 8))) return false;   /* 门：一次 load 挡掉绝大多数负命中 */

    uint16_t key = (uint16_t)skillId;
    int i = lower_bound(key);
    if (i >= g_n || g_tbl[i].id != key) return false;
    return (g_tbl[i].bits & bit) != 0u;
}

bool Wl_CanOccupyNoGate(uint32_t skillId, unsigned slot)
{
    unsigned bit;
    if (slot == WL_SLOT10)      bit = WL_BIT_SLOT10;
    else if (slot == WL_SLOT11) bit = WL_BIT_SLOT11;
    else                        return false;
    if (skillId > WL_ID_MAX) return false;

    uint16_t key = (uint16_t)skillId;
    int i = lower_bound(key);
    if (i >= g_n || g_tbl[i].id != key) return false;
    return (g_tbl[i].bits & bit) != 0u;
}

/* ---------------- 诊断 ---------------- */
int Wl_Count(void) { return g_n; }

uint8_t Wl_Get(uint32_t skillId)
{
    if (skillId > WL_ID_MAX) return 0u;
    uint16_t key = (uint16_t)skillId;
    int i = lower_bound(key);
    if (i >= g_n || g_tbl[i].id != key) return 0u;
    return g_tbl[i].bits;
}

int Wl_CountSlot(unsigned slot)
{
    unsigned bit;
    if (slot == WL_SLOT10)      bit = WL_BIT_SLOT10;
    else if (slot == WL_SLOT11) bit = WL_BIT_SLOT11;
    else                        return -1;
    int c = 0;
    for (int i = 0; i < g_n; ++i) if (g_tbl[i].bits & bit) ++c;
    return c;
}

int Wl_TableBytes(void) { return (int)(WL_INIT_COUNT * sizeof(WlEntry)); }
int Wl_GateBytes(void)  { return (int)sizeof g_gate; }
