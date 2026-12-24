/* 三站补丁接口。站点信息以 inpatch.c 的 g_InpSites 为准。 */
#ifndef NIOH2_INP_INPATCH_H
#define NIOH2_INP_INPATCH_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned long long Nioh2InpU64;

/* 三个站点各自核对编译版本对应的签名。 */
#define NIOH2_INP_SITE_COUNT    3
#define NIOH2_INP_SIG_LEN       32u

/* ---- K4 池补丁常量 ------------------------------------------------------ */
#define NIOH2_POOL_SITE_COUNT   3
#define NIOH2_POOL_SLOT_COUNT   9        /* v2：K0,K1,K2 + 6 个出口（v1 是 7） */
#define NIOH2_POOL_BLOB_MAX     0x200u   /* blob 上限        */
#define NIOH2_POOL_CAVE_PAD     0x40u    /* 在站点附近分配可执行区域，使相对地址可达。 */
#define NIOH2_POOL_GATE_LEN_MAX 16u
#define NIOH2_POOL_E9_FIRST     0xE9u    /* 站点首字节被别人占了的标志        */

/* 日志回调（安装/拒绝都往里写；由 pool_module.c 装成文件写入器） */
typedef void (*Nioh2PoolLogFn)(const char* line);

typedef struct Nioh2InpSiteInfo {
    int      mode;
    unsigned siteRva;
    unsigned acceptRva;
    unsigned rejectRva;
    unsigned coverLen;       /* cmp + jne 的机器码长度 = accept - site */
    unsigned char residLen;  /* cover - 5：写 5 B E9 之后**保持原值**的残余死字节数 */
} Nioh2InpSiteInfo;

extern const Nioh2InpSiteInfo g_InpSites[NIOH2_INP_SITE_COUNT];
extern const unsigned char    g_InpExpect[NIOH2_INP_SITE_COUNT][NIOH2_INP_SIG_LEN];

/* ========================================================================= */
/* 池补丁的离线构建与校验（不分配可执行内存，不修改站点）             */
/* ========================================================================= */

/* blob 长度 / 内容（blob 来自 pool_stub.asm 的 PoolBlobBase..PoolBlobEnd） */
unsigned Inp_PoolBlobLen(void);
void     Inp_PoolBlobCopy(unsigned char* out);

/* 7 个 dq 槽在 blob 内的偏移：{K, A0, R0, A1, R1, A2, R2}，n 最多 7 */
void     Inp_PoolSlotOffsets(unsigned* offs, unsigned n);

/* v2：9 个槽的偏移 {K0, K1, K2, A0, R0, A1, R1, A2, R2}，n 最多 9 */
void     Inp_PoolSlotOffsets9(unsigned* offs, unsigned n);

/* 站点入口在 blob 内的偏移：{stub0, stub1, stub2} */
void     Inp_PoolStubOffsets(unsigned* offs, unsigned n);

/* 拼出完整 cave（blob + 9 个 dq 已填）。返回写入字节数；cap 不够返回 0。
 * v1 兼容版（7 槽，三站点同一内核）；v2 用下面这个 3 内核版。
 * kernelsAbs[0..2] = 写进 PoolSlotK0/K1/K2 的地址（site0 / site1 / site2 各一个）。 */
unsigned Inp_PoolBuildCave(unsigned char* out, unsigned cap,
                           Nioh2InpU64 base, Nioh2InpU64 kernelAbs);

unsigned Inp_PoolBuildCave9(unsigned char* out, unsigned cap,
                            Nioh2InpU64 base, const Nioh2InpU64 kernelsAbs[3]);

/* 站点签名闸。返回 1 = 可装；0 = 拒绝（why 里给原因）。
 * 判定顺序（**顺序即语义**）：
 *   ① 不可读/字节不足            → "unreadable"（拒绝）
 *   ② 首字节 == 0xE9             → "occupied-E9"（拒绝，**不许硬装**）
 *   ③ 前 coverLen 字节 ≠ 期望    → "mismatch"（拒绝）
 * why 至少 96 字节。 */
int Inp_PoolGateCheck(const unsigned char* siteBytes, unsigned avail, int mode,
                      char* why, unsigned whyCap);

/* 站点规划（离线：把「现场字节 + cave 绝对地址」变成一张可核对的计划表） */
typedef struct Nioh2PoolSitePlan {
    int                mode;
    unsigned           siteRva, acceptRva, rejectRva, coverLen;
    unsigned           gateLen;
    unsigned char      gate[NIOH2_POOL_GATE_LEN_MAX];  /* 期望现场字节 */
    unsigned           entryOff;        /* cave 内入口偏移                  */
    unsigned char      e9[5];           /* 计划写到站点处的 5 B（E9 rel32）  */
    unsigned long long site;            /* = base + siteRva                 */
    unsigned long long detour;          /* = cave + entryOff                */
} Nioh2PoolSitePlan;

/* 返回 1 = 规划成功；0 = 被闸拒绝（why 给原因）。caveAbs 传 0 时跳过 E9 位移计算。 */
int Inp_PoolPlanSite(const unsigned char* siteBytes, unsigned avail, int mode,
                     Nioh2InpU64 base, unsigned long long caveAbs,
                     Nioh2PoolSitePlan* out, char* why, unsigned whyCap);

/* ========================================================================= */
/* 运行期：分配 / 装钩 / 回滚                  */
/* ========================================================================= */
void Inp_PoolSetLog(Nioh2PoolLogFn fn);

/* base = 宿主 exe 的加载基址；kernelAbs = 写进 PoolSlotK 的地址。
 * 成功返回 1（installed == 3）；任何一个站点被闸拒绝 ⇒ 整包放弃并回滚，返回 0。 */
int  Inp_PoolInstall(Nioh2InpU64 base, Nioh2InpU64 kernelAbs);

/* v2：三站点可用不同内核（由 pool_mode.h 选择）。
 * kernelsAbs[i] = 站点 i 的内核入口绝对地址；任一个为 0 ⇒ 拒绝。 */
int  Inp_PoolInstall9(Nioh2InpU64 base, const Nioh2InpU64 kernelsAbs[3]);
void Inp_PoolRestore(void);
int  Inp_PoolInstalledCount(void);
void* Inp_PoolCavePtr(void);
unsigned Inp_PoolCaveLen(void);
const char* Inp_PoolLastError(void);

/* 某个站点装钩前备份的现场字节（coverLen 个；返回拷贝长度） */
int Inp_PoolGetBackup(int mode, unsigned char* out16);

/* 在站点附近为共享代码分配空间。 */
void* Inp_AllocNear(void* hint, unsigned len);

#ifdef __cplusplus
}
#endif
#endif /* NIOH2_INP_INPATCH_H */
