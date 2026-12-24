/* 技能行判定。键 10 和 11 使用扩展槽的筛选规则。
   原生键在默认规则下只比较键列，扩展键使用 32 位读取并拒绝超出 16 位的技能号。
   白名单未就绪时退回原键比较。 */
#include "handler.h"

#include <windows.h>
#include <stdio.h>      /* v3b：_snprintf_s（跟踪行的文本格式化） */
#include <intrin.h>

#include "wl.h"          /* 白名单模块 */
#include "wl_scope.h"    /* v2：作用域表（收敛判据） */

/* ------------------------------------------------------------------------- */
/* 内部状态                                                                   */
/* ------------------------------------------------------------------------- */

static Nioh2InpRule  g_rules[NIOH2_INP_MAX_RULES];
static volatile long g_ruleCount = 0;

static InpProbeRec      g_probe[NIOH2_INP_PROBE_SLOTS];
static volatile long    g_probeSeq = 0;
static volatile long    g_probeOn  = 0;

static volatile long    g_wlReady = 0;       /* 0 = 白名单未初始化 ⇒ 键 10/11 退回原逻辑 */
static Nioh2InpLogFn    g_logSink = 0;

static Nioh2InpStats    g_stats;

/* v2：作用域档位 + 每 (武器,段) 的候选集合 */
static volatile long    g_scopeMode = 0;     /* 0 = off/list（Scoped 等价 HandlerC） */
#define ACC_SLOTS  (11u * 3u)
static unsigned long long g_acc[ACC_SLOTS][NIOH2_INP_ACC_WORDS];

void* g_Nioh2InpHandlerAddr = (void*)0;

/* ------------------------------------------------------------------------- */
/* 小工具                                                                     */
/* ------------------------------------------------------------------------- */

static __forceinline unsigned Inp_ReadU32Raw(const void* p)
{
    /* 保留 32 位读取，避免编译器缩窄访问后漏掉高 16 位的越界检查。 */
    return *(const volatile unsigned*)p;
}

/* 仅在键 10/11 分支中读取技能号。 */
static __forceinline unsigned Inp_ReadSkillId(const void* row8)
{
#if NIOH2_INP_HANDLER_MOVZX_SKILLID
    return (unsigned)(*(const volatile unsigned short*)row8);   /* 可选的窄读取 */
#else
    return Inp_ReadU32Raw(row8);
#endif
}

/* 原逻辑：cmp dword [rcx+0x64], edx  /  sete al（= 0x100046EC）*/
static __forceinline unsigned Inp_RowKeyEq(const void* row8, unsigned key)
{
    return (Inp_ReadU32Raw((const unsigned char*)row8 + NIOH2_INP_OFF_KEY_COLUMN) == key)
           ? 1u : 0u;
}

static int Inp_RuleHit(unsigned skillId, unsigned key)
{
    long n = g_ruleCount;                 /* 默认 0 ⇒ 首句即返回，热路径零成本 */
    long i;
    if (n <= 0) return 0;
    if (n > NIOH2_INP_MAX_RULES) n = NIOH2_INP_MAX_RULES;
    for (i = 0; i < n; ++i) {
        if ((unsigned)g_rules[i].skillId == skillId && (unsigned)g_rules[i].key == key)
            return 1;
    }
    return 0;
}

static __forceinline void Inp_Bump(volatile long long* p)
{
    _InterlockedIncrement64(p);
}

/* ------------------------------------------------------------------------- */
/* v2：候选集合统计（每 (武器,段) 记"被 ACCEPT 过的不同技能号"）             */
/* 统计自上次重置以来同武器同段位的不同技能号，两列合并。 */
/* ------------------------------------------------------------------------- */
static void Inp_AccMark(unsigned weapon, unsigned stance, unsigned sid)
{
    int      idx;
    unsigned slot, w;
    if (weapon >= 11u || stance < 2u || stance > 4u) return;
    idx = Wl_FindIndex(sid);
    if (idx < 0) return;
    slot = weapon * 3u + (stance - 2u);
    if (slot >= ACC_SLOTS) return;
    w = (unsigned)idx >> 6;                 /* 64 bit / word */
    if (w >= NIOH2_INP_ACC_WORDS) return;
    _InterlockedOr64((volatile long long*)&g_acc[slot][w], (long long)(1ULL << (idx & 63)));
}

/* ------------------------------------------------------------------------- */
/* 运行期间记录切段和阶段性计数。 */
/*   —— 缺陷 2 的修法。为什么放在这里而不是 Pool_OnDetach：正常退出时          */
/*      DllMain 收到的是 DLL_PROCESS_DETACH + reserved != NULL，v3 的          */
/*      `if (!reserved) Pool_OnDetach();` 因此一次都不成立 ⇒ 汇总永远不打印。  */
/*   本段只读 g_acc 位图（popcount）与自己的跟踪状态；**不写任何判据状态**，  */
/*   REJECT 从不入图，故 candidates 天然去重且不含 REJECT。                    */
/* ------------------------------------------------------------------------- */
static Nioh2InpTextFn   g_textSink = 0;
static volatile long    g_trSeq    = 0;      /* 合法 10/11 查询序号        */
static volatile long    g_trW      = -1;     /* 上一次的 weapon            */
static volatile long    g_trS      = -1;     /* 上一次的 stance（2/3/4）   */
static volatile long    g_trHave   = 0;      /* 是否已经见过合法上下文      */
static volatile long    g_trDone   = 0;      /* 当前段是否已结算输出过      */

void Nioh2Inp_SetTextSink(Nioh2InpTextFn fn) { g_textSink = fn; }

static void Inp_TrackEmit(const char* tag, unsigned w, unsigned s)
{
    char line[160];
    if (!g_textSink) return;
    _snprintf_s(line, sizeof(line), _TRUNCATE,
                "[POOL] %s w=%u s=%u candidates=%d", tag, w, s,
                Nioh2Inp_AcceptCount(w, s));
    line[sizeof(line) - 1] = 0;
    g_textSink(line);
}

static void Inp_TrackQuery(unsigned weapon, unsigned stance)
{
    long n, pw, ps;

    if (weapon > 10u || stance < 2u || stance > 4u) return;   /* 非法上下文：不计、不打 */
    n = _InterlockedIncrement(&g_trSeq);

    if (!g_trHave) {
        _InterlockedExchange(&g_trW, (long)weapon);
        _InterlockedExchange(&g_trS, (long)stance);
        _InterlockedExchange(&g_trHave, 1);
        _InterlockedExchange(&g_trDone, 0);
    } else {
        pw = g_trW; ps = g_trS;
        if ((unsigned)pw != weapon || (unsigned)ps != stance) {
            if (!g_trDone) Inp_TrackEmit("slot", (unsigned)pw, (unsigned)ps);   /* 结算上一段 */
            _InterlockedExchange(&g_trW, (long)weapon);
            _InterlockedExchange(&g_trS, (long)stance);
            _InterlockedExchange(&g_trDone, 0);
        }
    }

    /* 中途退出也要有读数：每满 500 条合法查询打一次当前段快照 */
    if (n > 0 && (n % (long)NIOH2_INP_TRACK_EVERY) == 0)
        Inp_TrackEmit("live", weapon, stance);
}

void Nioh2Inp_TrackFlush(void)
{
    unsigned w, s;
    if (!g_trHave || g_trDone) return;
    w = (unsigned)g_trW; s = (unsigned)g_trS;
    if (w > 10u || s < 2u || s > 4u) { _InterlockedExchange(&g_trDone, 1); return; }
    Inp_TrackEmit("slot", w, s);                 /* 最后一段不会自己切换 ⇒ 收尾补一条 */
    _InterlockedExchange(&g_trDone, 1);
}

void Nioh2Inp_TrackReset(void)
{
    _InterlockedExchange(&g_trSeq,  0);
    _InterlockedExchange(&g_trW,   -1);
    _InterlockedExchange(&g_trS,   -1);
    _InterlockedExchange(&g_trHave, 0);
    _InterlockedExchange(&g_trDone, 0);
}

/* ------------------------------------------------------------------------- */
/* 技能行判定 */
/*   scoped == 0 ⇒ 与现役件逐值等同（多出来的两个参数被完全忽略）             */
/* ------------------------------------------------------------------------- */
static __declspec(noinline) bool Inp_HandlerCore(const void* row8, int keyIndex,
                                                 unsigned weapon, unsigned stance, int scoped)
{
    const unsigned key = (unsigned)keyIndex;
    unsigned sid;
    unsigned verdict;
    int      source;

    if ((key & NIOH2_INP_VCOL_MASK) != NIOH2_INP_VCOL_FIRST) {
        Inp_Bump(&g_stats.qOther);
        if (g_ruleCount > 0) {
            if (Inp_RuleHit(Inp_ReadSkillId(row8), key)) return true;
        }
        return Inp_RowKeyEq(row8, key) != 0u;
    }

    if (key == NIOH2_INP_VCOL_FIRST) Inp_Bump(&g_stats.qKey10);
    else                             Inp_Bump(&g_stats.qKey11);

    if (g_wlReady == 0 || Wl_Count() <= 0) {
        if (key == NIOH2_INP_VCOL_FIRST) Inp_Bump(&g_stats.fbKey10);
        else                             Inp_Bump(&g_stats.fbKey11);
        verdict = Inp_RowKeyEq(row8, key);
        source  = NIOH2_INP_SRC_FALLBACK;
    } else {
        sid = Inp_ReadSkillId(row8);
        if (sid > 0xFFFFu) {
            verdict = 0u;
            source  = NIOH2_INP_SRC_WL_MISS;
        } else if (Inp_RuleHit(sid, key)) {
            verdict = 1u;
            source  = NIOH2_INP_SRC_RULE;
        } else if (scoped) {
            /* v2：白名单位图 ∧ 作用域位（上下文非法时 Wl_CanOccupyScoped 自己 fail-open） */
            Inp_Bump(&g_stats.wlQueries);
            verdict = Wl_CanOccupyScoped(sid, key, weapon, stance) ? 1u : 0u;
            source  = verdict ? NIOH2_INP_SRC_WL : NIOH2_INP_SRC_WL_MISS;
        } else {
            Inp_Bump(&g_stats.wlQueries);
            /* ---- 以下三行与现役件逐字相同（off / list 档走这里） ---- */
            verdict = (Wl_CanOccupy(sid, key) != false) ? 1u : 0u;
            source  = verdict ? NIOH2_INP_SRC_WL : NIOH2_INP_SRC_WL_MISS;
        }
        if (verdict) {
            if (key == NIOH2_INP_VCOL_FIRST) Inp_Bump(&g_stats.aKey10);
            else                             Inp_Bump(&g_stats.aKey11);
            Inp_AccMark(weapon, stance, sid);
        }
    }

    if (g_logSink) g_logSink(key, Inp_ReadSkillId(row8), (int)verdict, source, weapon, stance);
    return verdict != 0u;
}

__declspec(noinline) bool Nioh2Inp_HandlerC(const void* row8, int keyIndex)
{
    return Inp_HandlerCore(row8, keyIndex, 0xFFFFFFFFu, 0xFFFFFFFFu, 0);
}

__declspec(noinline) bool Nioh2Inp_HandlerCScoped(const void* row8, int keyIndex,
                                                  unsigned weapon, unsigned stance)
{
    bool v = Inp_HandlerCore(row8, keyIndex, weapon, stance, g_scopeMode != 0);
    /* v3b：判决回调之后做状态跟踪（判据本体 Inp_HandlerCore 一字未动）。
     * 放在 core 之外正是为了让 core 的机器码与 v3 逐字节相同。 */
    if ((unsigned)keyIndex == NIOH2_INP_VCOL_FIRST || (unsigned)keyIndex == NIOH2_INP_VCOL_LAST)
        Inp_TrackQuery(weapon, stance);
    return v;
}

void Nioh2Inp_SetScopeMode(int on) { _InterlockedExchange(&g_scopeMode, on ? 1 : 0); }
int  Nioh2Inp_GetScopeMode(void)   { return (int)g_scopeMode; }

/* ---- 候选集合统计的读取 ---- */
int Nioh2Inp_AcceptMask(unsigned weapon, unsigned stance, unsigned long long* out, int nWords)
{
    unsigned slot;
    int i, n;
    if (!out || nWords <= 0) return 0;
    if (weapon >= 11u || stance < 2u || stance > 4u) return 0;
    slot = weapon * 3u + (stance - 2u);
    if (slot >= ACC_SLOTS) return 0;
    n = nWords < NIOH2_INP_ACC_WORDS ? nWords : NIOH2_INP_ACC_WORDS;
    for (i = 0; i < n; ++i) out[i] = g_acc[slot][i];
    return n;
}

int Nioh2Inp_AcceptCount(unsigned weapon, unsigned stance)
{
    unsigned long long m[NIOH2_INP_ACC_WORDS];
    int i, n, c = 0;
    n = Nioh2Inp_AcceptMask(weapon, stance, m, NIOH2_INP_ACC_WORDS);
    for (i = 0; i < n; ++i) c += (int)__popcnt64(m[i]);
    return c;
}

void Nioh2Inp_AcceptReset(void)
{
    unsigned s;
    int w;
    for (s = 0; s < ACC_SLOTS; ++s)
        for (w = 0; w < NIOH2_INP_ACC_WORDS; ++w) g_acc[s][w] = 0ULL;
}


/* ------------------------------------------------------------------------- */
/* 探针版（只在 probe 模式启用；生产 cave 直接指向入口 thunk）                 */
/* ------------------------------------------------------------------------- */
__declspec(noinline) bool Nioh2Inp_ProbeC(const void* row8, int keyIndex, unsigned stanceType)
{
    const bool hit = Nioh2Inp_HandlerC(row8, keyIndex);

    if (g_probeOn) {
        long s = _InterlockedIncrement(&g_probeSeq) - 1;
        InpProbeRec* r = &g_probe[(unsigned long)s % (unsigned long)NIOH2_INP_PROBE_SLOTS];
        r->seq    = (unsigned)s;
        r->stance = stanceType;
        r->key    = (unsigned)keyIndex;
        r->hit    = hit ? 1u : 0u;
        r->row8   = (unsigned long long)(size_t)row8;
        r->rid    = (unsigned long long)Inp_ReadU32Raw((const unsigned char*)row8 - 8);
    }
    return hit;
}

/* ------------------------------------------------------------------------- */
/* handler 地址（cave 的 dq 槽要它）                                          */
/* ------------------------------------------------------------------------- */
void* Nioh2Inp_HandlerAddress(void)
{
    void* p = (void*)(size_t)&Nioh2Inp_HandlerC;
    g_Nioh2InpHandlerAddr = p;
    return p;
}

/* ------------------------------------------------------------------------- */
/* 白名单接入                                                                 */
/* ------------------------------------------------------------------------- */
void Nioh2Inp_PoolInitWhitelist(void)
{
    _InterlockedExchange(&g_wlReady, 0);      /* 先落 0：Wl_Init 期间若有别的线程进来 ⇒ 退回原逻辑 */
    Wl_Init();
    _InterlockedExchange(&g_wlReady, 1);
}

void Nioh2Inp_PoolSetWhitelistReady(int on)
{
    _InterlockedExchange(&g_wlReady, on ? 1 : 0);
}

int Nioh2Inp_PoolWhitelistReady(void)
{
    return (int)g_wlReady;
}

int Nioh2Inp_PoolWhitelistAvailable(void)
{
    if (g_wlReady == 0) return 0;
    return Wl_Count() > 0 ? 1 : 0;
}

int Nioh2Inp_PoolKeyIsVirtual(unsigned key)
{
    return ((key & NIOH2_INP_VCOL_MASK) == NIOH2_INP_VCOL_FIRST) ? 1 : 0;
}

/* ------------------------------------------------------------------------- */
/* 扩展规则表（默认空；产品路径不调用）                                       */
/* ------------------------------------------------------------------------- */
int Nioh2Inp_RuleAdd(unsigned short skillId, unsigned key)
{
    long n = g_ruleCount;
    long i;
    if (key > 0xFFFFu) return 0;
    if (n >= NIOH2_INP_MAX_RULES) return 0;
    for (i = 0; i < n; ++i) {
        if (g_rules[i].skillId == skillId && (unsigned)g_rules[i].key == key) return 2;
    }
    g_rules[n].skillId = skillId;
    g_rules[n].key     = (unsigned short)key;
    _InterlockedIncrement(&g_ruleCount);
    return 1;
}

int Nioh2Inp_RuleAddMulti(unsigned short skillId, const unsigned* keys, int count)
{
    int ok = 0, i;
    if (!keys || count <= 0) return 0;
    for (i = 0; i < count; ++i) {
        if (Nioh2Inp_RuleAdd(skillId, keys[i]) == 1) ++ok;
    }
    return ok;
}

int Nioh2Inp_RuleRemove(unsigned short skillId, unsigned key)
{
    long n = g_ruleCount;
    long i;
    for (i = 0; i < n; ++i) {
        if (g_rules[i].skillId == skillId && (unsigned)g_rules[i].key == key) {
            g_rules[i] = g_rules[n - 1];
            _InterlockedDecrement(&g_ruleCount);
            return 1;
        }
    }
    return 0;
}

void Nioh2Inp_RuleClear(void)
{
    _InterlockedExchange(&g_ruleCount, 0);
}

int Nioh2Inp_RuleCount(void)
{
    return (int)g_ruleCount;
}

/* ------------------------------------------------------------------------- */
/* 探针                                                                       */
/* ------------------------------------------------------------------------- */
void Nioh2Inp_ProbeEnable(int on)  { _InterlockedExchange(&g_probeOn, on ? 1 : 0); }
int  Nioh2Inp_ProbeIsOn(void)      { return (int)g_probeOn; }

void Nioh2Inp_ProbeReset(void)
{
    unsigned i;
    for (i = 0; i < NIOH2_INP_PROBE_SLOTS; ++i) {
        g_probe[i].seq = 0; g_probe[i].stance = 0; g_probe[i].key = 0;
        g_probe[i].hit = 0; g_probe[i].row8 = 0;   g_probe[i].rid = 0;
    }
    _InterlockedExchange(&g_probeSeq, 0);
}

unsigned Nioh2Inp_ProbeCount(void)
{
    long n = g_probeSeq;
    if (n < 0) return 0;
    if (n > (long)NIOH2_INP_PROBE_SLOTS) return NIOH2_INP_PROBE_SLOTS;
    return (unsigned)n;
}

int Nioh2Inp_ProbeGet(unsigned index, InpProbeRec* out)
{
    if (!out || index >= NIOH2_INP_PROBE_SLOTS) return 0;
    *out = g_probe[index];
    return 1;
}

/* ------------------------------------------------------------------------- */
/* 统计 / 日志                                                                */
/* ------------------------------------------------------------------------- */
const Nioh2InpStats* Nioh2Inp_Stats(void) { return &g_stats; }

void Nioh2Inp_StatsReset(void)
{
    _InterlockedExchange64(&g_stats.qOther,   0);
    _InterlockedExchange64(&g_stats.qKey10,   0);
    _InterlockedExchange64(&g_stats.qKey11,   0);
    _InterlockedExchange64(&g_stats.aKey10,   0);
    _InterlockedExchange64(&g_stats.aKey11,   0);
    _InterlockedExchange64(&g_stats.fbKey10,  0);
    _InterlockedExchange64(&g_stats.fbKey11,  0);
    _InterlockedExchange64(&g_stats.wlQueries, 0);
}

void Nioh2Inp_SetLogSink(Nioh2InpLogFn fn) { g_logSink = fn; }
