/* 诊断接口。发布配置定义 K23_NO_DIAG，使用本头文件中的空实现。 */
#ifndef K23_DIAG_H
#define K23_DIAG_H

#include <stdint.h>
#include <stddef.h>

#define K23_DIAG_ENV          "NIOH2_K23_DIAG"

/* 整个 session 的诊断日志上限（超过后停写 EV/W2/R10，只留 HB，并写一行截断标记）*/
#define K23_DIAG_CAP_BYTES    524288u        /* 512 KB */

/* 节律（毫秒） */
#define K23_DIAG_HB_MS          500u   /* 心跳上限频率            */
#define K23_DIAG_W2_MS          200u   /* 第二钩写 d008 行限流    */
#define K23_DIAG_R10_MS         500u   /* 组码原始字节行限流      */
#define K23_DIAG_ACT_SAMPLE_MS    8u   /* act 采样限流（入口只读）*/
#define K23_DIAG_CYCLE_MIN_MS    60u   /* 周期最短寿命（抖动抑制）*/
#define K23_DIAG_CYCLE_IDLE_MS  1200u  /* 周期静默多久由心跳强制收口 */
#define K23_DIAG_R10_MAX_LINES    8    /* 组码图案去重上限        */

enum K23DiagWhy {
    K23_WHY_OK = 0,        /* d008 写了 + 第三钩以该 sid 命中（A 路 true）      */
    K23_WHY_H3_MISS,       /* d008 写了，第三钩查了但没命中                     */
    K23_WHY_NO_H3,         /* d008 写了，第三钩一次都没被调用                   */
    K23_WHY_NO_CALLS,      /* 本周期三个钩子一次都没被调用                      */
    K23_WHY_NO_K1,         /* 第二/三钩有调用，第一钩 0 次（入口闸之前就断）    */
    K23_WHY_NO_H2,         /* 有键10 记录，第二钩 0 次（0x87BE70 之前就断）     */
    K23_WHY_NO_KEY10,      /* 有记录，但没有任何 cond 落在 [0x2FD,0x303]        */
    K23_WHY_GRP_MISMATCH,  /* 有键10 记录，但组 1 码字节不是 03/01              */
    K23_WHY_W2_301,        /* 第二钩 0x301 硬 false 出口                        */
    K23_WHY_W2_WL,         /* 第二钩白名单闸拒                                  */
    K23_WHY_W2_TYPE,       /* 第二钩 actor 类型闸拒                             */
    K23_WHY_W2_COL,        /* 第二钩私有路径：槽候选 != sid                     */
    K23_WHY_W2_MGR,        /* 第二钩私有路径：skillMgr 为空                     */
    K23_WHY_W2_LEARN,      /* 第二钩私有路径：0xA24660 持有判定为假             */
    K23_WHY_H2_NOWRITE,    /* 以上都不成立却没写 d008（理论不可达 ⇒ 观测到即异常）*/
    K23_WHY_K1_STALL,      /* 周期由心跳超时收口，且第一钩计数为 0（热路径停摆） */
    K23_WHY_COUNT
};

const char* k23_diag_why_text(int why);

/* sink = 落字函数（asi 里传 k23_log；自检里传捕获器）。sink 为 NULL 时只计数不落字。*/
void k23_diag_init(void (*sink)(const char* msg));
int  k23_diag_load_env(void);          /* 幂等：只读一次环境变量（只读）        */
int  k23_diag_on(void);                /* 只读一个 volatile long               */
void k23_diag_set(int on);             /* 自检/对照实验用                      */
void k23_diag_set_sink(void (*sink)(const char* msg));
void k23_diag_set_clock(uint32_t (*fn)(void));   /* 自检注入确定性时钟        */

/* 横幅用的一行状态文本："diag=ON (NIOH2_K23_DIAG, cap=512KB, ev=1 hb=1)" */
unsigned k23_diag_state_text(char* out, unsigned cap);

/* 已落字的诊断字节数 / 是否已截断（自检与汇总行用） */
uint64_t k23_diag_bytes(void);
int      k23_diag_truncated(void);

int  k23_diag_act_need(void);
void k23_diag_h1_act(uint32_t act, int got);            /* 入口 act 采样        */
void k23_diag_h1_call(void);                            /* 每次调用累加         */
void k23_diag_h1_key10(uint32_t marker, const uint8_t* rec8);  /* 键10 记录    */
void k23_diag_h1_skipped(void);                         /* 组 0 真被跳过（对照）*/

void k23_diag_h2_call(void);
void k23_diag_h2_tls(uint32_t marker, uint32_t sid, uint32_t col);  /* 写 d008 */
void k23_diag_h2_reject(int why);                       /* 各拒绝出口           */

void k23_diag_h2_seen(uint32_t marker, const uint8_t* rec8);

/* 本周期 ARS 表容量（超出部分只在行尾计 "+N more"）*/
#define K23_DIAG_ARR_MAX       16
/* 本周期 DET 行上限（超出计数丢弃；只要有一行就证明"被求值过"）*/
#define K23_DIAG_DET_MAX       24

#define K23_D3_SID_TARGET      0xA4F2u
#define K23_D3_ANIM_TARGET     0x0FD2u
#define K23_D3_CELL_1787       1787u

#define K23_D3_SID_TARGET2     0xA62Fu

/* 走到 hook2.c 的哪一步（DET 行的 st= 字段；与 why 码体系并列）*/
enum K23DiagStep {
    K23_ST_SEEN         = 1,  /* hook2.c sid 读完之后：应用点已见到这条记录      */
    K23_ST_TYPE_REJECT  = 2,  /* 517 actor 类型闸拒（call_orig 原样直通）        */
    K23_ST_TYPE_OK      = 3,  /* 517 类型闸通过                                  */
    K23_ST_COL_REJECT   = 4,  /* 533 槽候选 != sid（硬 false，why=W2_COL）       */
    K23_ST_MGR_REJECT   = 5,  /* 539 skillMgr 空（why=W2_MGR）                   */
    K23_ST_LEARN_REJECT = 6,  /* 545 持有判定为假（why=W2_LEARN）                */
    K23_ST_PASS_PRIV    = 7,  /* 550 私有路径复核通过                            */
    K23_ST_TLS          = 8   /* 570-575 写了 d008（唯一落地出口）               */
};

/* 应用点见到一条私有区间记录（marker != 0）：记 ARS 表 + 目标记录 st=1。
 * 调用点 = hook2.c 读完 sid 之后（marker 扫描与 h2_seen 之后）。*/
void k23_diag_h2_rec(uint32_t marker, uint32_t sid, const uint8_t* rec8);

/* `if (cand != sid)` 之前：只累加相等/不等两个计数，不参与判定。*/
void k23_diag_h2_private(uint32_t cand, uint32_t sid);

/* 逐步标记：只对目标记录落字（其余记录一条都不落）。col/cand 未知时传
 * SLOT_COL_NONE(0xFFFFFFFF) / 0xFFFFFFFF，行里打成 `-`。*/
void k23_diag_h2_step(int step, const uint8_t* rec8, uint32_t sid,
                      uint32_t col, uint32_t cand);

void k23_diag_k3_call(void);
void k23_diag_k3_route(int a_route);                    /* 1 = A 路 0 = B 路    */
void k23_diag_k3_result(int hit);                       /* 1 = true 0 = false   */

void k23_diag_k3_bhit(void);

void k23_diag_tick(void);
/* 卸载时一行汇总（只读全部计数） */
void k23_diag_summary(void);

/* 自检入口：把当前周期的累计值取出来（只读；不影响状态机）*/
void k23_diag_peek(uint32_t* cyc_h1, uint32_t* cyc_h2, uint32_t* cyc_key10,
                   uint32_t* cyc_grp, uint32_t* cyc_tls, uint32_t* seq);

#define K23_DIAG_ACTS_MAX      4
int  k23_diag_peek_acts(uint32_t* vals, uint32_t* ms);

int  k23_diag_peek_arr(uint32_t* sids, uint64_t* ptrs, int max);
void k23_diag_peek_priv(long* eq, long* ne, long* det_cyc, long* det_drop);

uint32_t k23_diag_ev_count(void);
uint32_t k23_diag_hb_count(void);

#ifdef K23_DIAG_SELFTEST
void        k23_diag_reset(void);
void        k23_diag_reload_env(void);
const char* k23_diag_last_line(void);
const char* k23_diag_last_ev(void);
const char* k23_diag_last_rj(void);
const char* k23_diag_last_ars(void);
const char* k23_diag_last_det(void);
void        k23_diag_use_selftest_sink(void);
int         k23_diag_selftest_seen(const char* needle);   /* 最近 8 行里找子串 */
extern int  g_selftest_lines;
#endif

#if defined(K23_NO_DIAG)

#define k23_diag_why_text(...)          ((const char*)0)
#define k23_diag_init(...)               ((void)0)
#define k23_diag_load_env(...)           (0)
#define k23_diag_on(...)                 (0)
#define k23_diag_set(...)                ((void)0)
#define k23_diag_set_sink(...)           ((void)0)
#define k23_diag_set_clock(...)          ((void)0)
#define k23_diag_state_text(...)         (0u)
#define k23_diag_bytes(...)              ((uint64_t)0)
#define k23_diag_truncated(...)          (0)

#define k23_diag_act_need(...)           (0)
#define k23_diag_h1_act(...)             ((void)0)
#define k23_diag_h1_call(...)            ((void)0)
#define k23_diag_h1_key10(...)           ((void)0)
#define k23_diag_h1_skipped(...)         ((void)0)

#define k23_diag_h2_call(...)            ((void)0)
#define k23_diag_h2_tls(...)             ((void)0)
#define k23_diag_h2_reject(...)          ((void)0)
#define k23_diag_h2_seen(...)            ((void)0)
#define k23_diag_h2_rec(...)             ((void)0)
#define k23_diag_h2_private(...)         ((void)0)
#define k23_diag_h2_step(...)            ((void)0)

#define k23_diag_k3_call(...)            ((void)0)
#define k23_diag_k3_route(...)           ((void)0)
#define k23_diag_k3_result(...)          ((void)0)
#define k23_diag_k3_bhit(...)            ((void)0)

#define k23_diag_tick(...)               ((void)0)
#define k23_diag_summary(...)            ((void)0)
#define k23_diag_peek(...)               ((void)0)
#define k23_diag_peek_acts(...)          (0)
#define k23_diag_peek_arr(...)           (0)
#define k23_diag_peek_priv(...)          ((void)0)
#define k23_diag_ev_count(...)           (0u)
#define k23_diag_hb_count(...)           (0u)

#ifdef K23_DIAG_SELFTEST
#define k23_diag_reset(...)              ((void)0)
#define k23_diag_reload_env(...)         (0)
#define k23_diag_last_line(...)          ((const char*)0)
#define k23_diag_last_ev(...)            ((const char*)0)
#define k23_diag_last_rj(...)            ((const char*)0)
#define k23_diag_last_ars(...)           ((const char*)0)
#define k23_diag_last_det(...)           ((const char*)0)
#define k23_diag_use_selftest_sink(...)  ((void)0)
#define k23_diag_selftest_seen(...)      (0)
#endif

#endif /* K23_NO_DIAG */

#endif /* K23_DIAG_H */
