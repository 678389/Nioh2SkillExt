/* ============================================================================
 *  rp_cfg.h  —  热关配置（环境变量 + 同名 ini）
 *
 *  优先级（写死，不许含糊）：
 *    环境变量 NIOH2_STANCE_ALL=0/off/no   ⇒ **关**（压过 ini，最高优先）
 *    ini  [stance] enabled=0              ⇒ 关
 *    两者都没关                            ⇒ 开
 *  其它 ini 项：log=(0/1/2) interval_ms= verify_hash=1
 * ========================================================================== */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RpCfg {
    int  enabled;        /* 1 = 生效 */
    int  logLevel;       /* 0 关键行 / 1 默认（+每次刷写明细） / 2 啰嗦（+抽样行） */
    unsigned intervalMs; /* 看门狗间隔，默认 250，下限 50 */
    int  verifyHash;     /* 1 = 首次刷写做"目标字节之外零变化"快照比对 */
    int  envForceOff;    /* 1 = 环境变量强制关 */
    int  iniFound;
    int  iniEnabledRaw;  /* ini 里的 enabled 原值（-1 = 未写） */
    char iniPath[260];
} RpCfg;

void RpCfgLoad(RpCfg* c, void* selfModule);

#ifdef __cplusplus
}
#endif
