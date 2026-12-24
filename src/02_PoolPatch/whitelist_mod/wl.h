/* 白名单使用技能号升序数组和高字节位图。bits 的低两位分别表示键 10 和 11。 */
#ifndef WL_H
#define WL_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 常量 ---------------- */
#define WL_SLOT10        10u          /* 第 10 列（键 10） */
#define WL_SLOT11        11u          /* 第 11 列（键 11） */
#define WL_BIT_SLOT10    0x01u        /* bits.bit0 */
#define WL_BIT_SLOT11    0x02u        /* bits.bit1 */
#define WL_BITS_BOTH     0x03u
#define WL_ID_MAX        0xFFFFu      /* 技能号是 16 位；>=65536 视为越界 */
#define WL_CAP           4096         /* 运行期容量（含 Wl_Set 新增），4 KiB×1 = 16 KiB 上限 */

/* WL_INIT 与 WL_SCOPE 必须等长且按同一技能号排序。 */
#ifndef WL_INIT_LEN
#define WL_INIT_LEN      250u         /* 历史默认值。构建数据表时显式覆盖为 270。 */
#endif
#ifndef WL_SCOPE_LEN
#define WL_SCOPE_LEN     WL_INIT_LEN  /* WL_SCOPE[] 元素数（wl_scope_table.c） */
#endif
typedef char wl_table_len_must_match[(WL_INIT_LEN == WL_SCOPE_LEN) ? 1 : -1];

/* ---------------- 条目 ---------------- */
/* 4 字节，天然对齐：id 升序排列；aux 打包「历史来源标记 + 证据级别」，
   只为审计与自检存在，热路径不读 aux。 */
typedef struct {
    uint16_t id;      /* 技能号 0x0000..0xFFFF */
    uint8_t  bits;    /* 生效值：bit0=可占第10列 bit1=可占第11列；0=不在表内 */
    uint8_t  aux;     /* bit0-1 = 历史来源标记(src) ｜ bit2-3 = 证据级别(ev) */
} WlEntry;

#define WL_AUX_MAKE(src, ev) ((uint8_t)(((src) & 0x03u) | (((ev) & 0x03u) << 2)))
#define WL_AUX_SRC(a)        ((uint8_t)((a) & 0x03u))
#define WL_AUX_EV(a)         ((uint8_t)(((a) >> 2) & 0x03u))

/* 编译期数据见 whitelist_data.c。 */
extern const WlEntry WL_INIT[];        /* 初始白名单（升序） */
extern const unsigned WL_INIT_COUNT;
extern const WlEntry WL_REF105[];      /* 仅供版本比较的早期对照表。 */
extern const unsigned WL_REF105_COUNT; /* 早期声明，当前没有定义或使用。 */
extern const char WL_GEN_INFO[];       /* 生成信息（源文件 SHA256 / 计数 / 口径） */

/* 作用域和列表模式使用的严格表。 */
extern const WlEntry WL_ALL[];
extern const unsigned WL_ALL_COUNT;
extern const char WL_ALL_GEN_INFO[];

/* ---------------- 生命周期 ---------------- */
void Wl_Init(void);                    /* 复位为编译期常量表（Wl_Set 的改动全部丢弃） */
void Wl_Clear(void);                   /* 清空为 0 条（Wl_Count() == 0） */

/* v2 新增：载入任意一张编译期表（用于 ini list=off|list 切换）
 * 表必须按 id 升序；n > WL_CAP 时截断（不越界）。返回实际装入条数。 */
int  Wl_InitTable(const WlEntry* tbl, unsigned n);

/* v2 新增：只读访问器（自检 / 收敛统计用；热路径不调用）
 * Wl_FindIndex 不在表内返回 -1；Wl_RawAt 越界返回 0。 */
int  Wl_FindIndex(uint32_t skillId);
int  Wl_RawCount(void);
const WlEntry* Wl_RawAt(int index);

/* ---------------- 查表（热路径） ---------------- */
/* skillId >= 65536 或 slot ∉ {10,11} ⇒ false（不写 errno、不抛异常、不越界） */
bool Wl_CanOccupy(uint32_t skillId, unsigned slot);

/* ---------------- 运行期改表（非热路径） ---------------- */
/* bits 只取低 2 位；bits == 0 ⇒ 删除该条（等价「移出白名单」）。
   要求的签名（void）；需要知道是否成功（容量满/号越界）用 Wl_TrySet。 */
void Wl_Set(uint32_t skillId, uint8_t bits);
bool Wl_TrySet(uint32_t skillId, uint8_t bits);

/* ---------------- 查询/诊断 ---------------- */
int      Wl_Count(void);               /* 当前条目数 */
uint8_t  Wl_Get(uint32_t skillId);     /* 0 = 不在表内；否则为 bits */
int      Wl_CountSlot(unsigned slot);  /* 该槽位可占的条目数（slot 非法 ⇒ -1） */

/* 仅供自检对照：跳过 32 B 位图「门」的纯二分版本。
   热路径请用 Wl_CanOccupy（多一层门，负命中更快）。 */
bool Wl_CanOccupyNoGate(uint32_t skillId, unsigned slot);

/* 内存占用（字节），自检里用来跟 65536 B 宽表对账 */
int Wl_TableBytes(void);               /* 编译期表：WL_INIT_COUNT × 4 */
int Wl_GateBytes(void);                /* 位图门：256 bit = 32 B */

#ifdef __cplusplus
}
#endif
#endif /* WL_H */
