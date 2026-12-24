/* Only read opens of three archive files beneath the game root qualify.
   CreateFileW, CreateFileA and CreateFile2 share a path classifier.
   RD_PURE_ONLY builds the standalone classifier for tests. */
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>

#include "rd_pack.h"   /* 包名唯一定义处（RD_PACK_NAME） */

/* =====================================================================
 * [A] 纯逻辑段
 * ===================================================================== */

#define RD_MAX_PATH        1024
#define RD_TARGET_COUNT    3
#define RD_MAX_SEG         256

/* 返回码 */
#define RD_HIT             1
#define RD_MISS            0
#define RD_E_NULL         (-1)
#define RD_E_EMPTY        (-2)
#define RD_E_LONG         (-3)
#define RD_E_SMALL        (-4)

/* 白名单：只这三个文件名，别的一律放行 */
static const wchar_t* const RD_NAMES[RD_TARGET_COUNT] = {
    L"archive_00.lnk",
    L"lfm_order_00.bin",
    L"load_inf_00.bin"
};

/* 唯一允许的父目录名（"只匹配文件名 + 父目录名"的第 2 半） */
#define RD_PARENT      L"archive"
#define RD_PARENT_LEN  7

/* ---- 微型字符工具（不依赖 CRT 的宽字符函数，便于纯逻辑自洽） ---- */

static size_t rd_len(const wchar_t* s)
{
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static int rd_is_sep(wchar_t c)
{
    return (c == L'\\' || c == L'/') ? 1 : 0;
}

static wchar_t rd_upper(wchar_t c)
{
    if (c >= L'a' && c <= L'z') return (wchar_t)(c - 32);
    return c;
}

/* 大小写不敏感比较前 n 个字符（遇到 NUL 视为相等终止） */
static int rd_eqi_n(const wchar_t* a, const wchar_t* b, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (rd_upper(a[i]) != rd_upper(b[i])) return 0;
        if (!a[i]) return 1;
    }
    return 1;
}

static int rd_eqi(const wchar_t* a, const wchar_t* b)
{
    size_t la = rd_len(a), lb = rd_len(b);
    if (la != lb) return 0;
    return rd_eqi_n(a, b, la);
}

/* Win32 语义：末段的尾随空格/点会被系统吃掉 → 判定前先剥掉 */
static size_t rd_strip_tail(const wchar_t* s, size_t n)
{
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'.')) n--;
    return n;
}

/* 廉价前置过滤：只看末段文件名。返回 0..2 = 命中白名单下标，-1 = 不是目标。
 * 这是热路径的第一道闸：99.99% 的 CreateFileW 调用在这里就被放行，
 * 既不查 CWD，也不做路径归一化。任何完整判定都以此为先决条件。 */
int rd_tail_index(const wchar_t* in)
{
    size_t len, i, e, n;
    int t;
    if (!in) return -1;
    len = rd_len(in);
    if (len == 0) return -1;
    e = len;
    while (e > 0 && rd_is_sep(in[e - 1])) e--;   /* 先跳过尾随分隔符：'x\y\' 的末段仍是 y */
    if (e == 0) return -1;
    i = e;
    while (i > 0 && !rd_is_sep(in[i - 1])) i--;
    n = rd_strip_tail(in + i, e - i);
    if (n == 0) return -1;
    for (t = 0; t < RD_TARGET_COUNT; t++) {
        if (rd_len(RD_NAMES[t]) == n && rd_eqi_n(in + i, RD_NAMES[t], n)) return t;
    }
    return -1;
}

/* 只考虑只读打开。依次检查访问权限、打开方式与标志。
 * access/disp/flags 取 Win32 位值；这里用字面量，避免纯逻辑段引入 windows.h。 */
#define RD_GENERIC_READ          0x80000000u
#define RD_GENERIC_WRITE         0x40000000u
#define RD_GENERIC_ALL           0x10000000u
#define RD_FILE_WRITE_DATA       0x00000002u
#define RD_FILE_APPEND_DATA      0x00000004u
#define RD_FILE_WRITE_EA         0x00000010u
#define RD_FILE_WRITE_ATTRIBUTES 0x00000100u
#define RD_DELETE                0x00010000u
#define RD_OPEN_EXISTING         3u
#define RD_DELETE_ON_CLOSE       0x04000000u

int rd_flags_ok(unsigned long access, unsigned long disp, unsigned long flags)
{
    const unsigned long deny = RD_GENERIC_WRITE | RD_GENERIC_ALL | RD_FILE_WRITE_DATA |
                               RD_FILE_APPEND_DATA | RD_FILE_WRITE_EA |
                               RD_FILE_WRITE_ATTRIBUTES | RD_DELETE;
    if (disp != RD_OPEN_EXISTING) return 0;               /* 只改「打开已存在」 */
    if (!(access & RD_GENERIC_READ)) return 0;            /* 必须是要读 */
    if (access & deny) return 0;                          /* 写/删类一律放行 */
    if (flags & RD_DELETE_ON_CLOSE) return 0;
    return 1;
}

/* ============ CreateFile2 兜底：只做「参数形态归一」，判定本体仍然是上面那个 ============
 * CreateFile2(name, access, share, disposition, pCreateExParams)
 * 与 CreateFileW 的硬差异（官方文档 CreateFile2 / CREATEFILE2_EXTENDED_PARAMETERS）：
 *   ① 路径参数仍是 **LPCWSTR** ⇒ 判定链原样复用，没有 ANSI 那一跳；
 *   ② **没有 dwFlagsAndAttributes**：FILE_FLAG_* 在 ext->dwFileFlags、
 *      FILE_ATTRIBUTE_* 在 ext->dwFileAttributes —— 两个不同字段，别混成一个；
 *   ③ dwCreationDisposition 仍是单个处置值（合法 1..5，不可组合）：CREATE_ALWAYS(2) /
 *      OPEN_ALWAYS(4) **会建文件**（语义与 W 相同）⇒ 必须放行；
 *   ④ pCreateExParams 可为 NULL（可选参数）。
 * 纪律：这里**不许**出现第二份「只读？OPEN_EXISTING？有 DELETE_ON_CLOSE？」的实现。 */
#define RD_CF2_DISP_MASK 0x0000000Fu

/* 只用本项目需要的字段，避免依赖 _WIN32_WINNT >= 0x0602 的头；
 * 字段顺序/偏移与 SDK 的 CREATEFILE2_EXTENDED_PARAMETERS 完全一致。 */
typedef struct {
    unsigned long dwSize;
    unsigned long dwFileAttributes;
    unsigned long dwFileFlags;
    unsigned long dwSecurityQosFlags;
    void*         lpSecurityAttributes;
    void*         hTemplateFile;
} RdCf2Params;

/* 从扩展参数里取 FILE_FLAG_*：只读调用方声明提供过的部分 */
unsigned long rd_cf2_ext_flags(const RdCf2Params* p)
{
    if (!p) return 0;                     /* 可选参数：没给就是没有标志 */
    if (p->dwSize < 12) return 0;         /* dwFileFlags 在偏移 8；不足 12 字节不许读 */
    return p->dwFileFlags;
}

/* CreateFile2 的打开方式判定。
 * dispAndFlags 低 4 位 = 处置值，其余位按 FILE_FLAG_* 处理：对合法调用是恒等变换
 * （合法处置值只有 1..5），对「把标志塞进同一个 DWORD」的写法更保守（照样认出来）。 */
int rd_flags_ok2(unsigned long access, unsigned long dispAndFlags, unsigned long extFileFlags)
{
    unsigned long disp  = dispAndFlags & RD_CF2_DISP_MASK;
    unsigned long flags = (dispAndFlags & ~RD_CF2_DISP_MASK) | extFileFlags;
    return rd_flags_ok(access, disp, flags);
}

/* 日志里区分「命中来源」：W = CreateFileW / A = CreateFileA / 2 = CreateFile2 */
#define RD_SRC_W 0
#define RD_SRC_A 1
#define RD_SRC_2 2

const char* rd_src_tag(int src)
{
    if (src == RD_SRC_A) return "A";
    if (src == RD_SRC_2) return "2";
    return "W";
}

/* --- 归一化：把任意写法压成「无 \\?\ 前缀、全 \、绝对、已折叠 . / ..、末段去尾随空格点」--- */
static int rd_append(wchar_t* out, size_t cap, size_t* pos, const wchar_t* s, size_t n)
{
    size_t i;
    if (*pos + n + 1 > cap) return 0;
    for (i = 0; i < n; i++) out[*pos + i] = s[i];
    *pos += n;
    out[*pos] = 0;
    return 1;
}

/* 归一化。scratch 由调用方给（本项目里是 g_scratch，加锁使用），保证零堆分配。
 * 返回 RD_MISS(0) 表示归一化成功但无需判定（如 Volume{...} 设备路径）；
 * 负值 = 失败（调用方一律放行）。 */
int rd_normalize(const wchar_t* in, const wchar_t* cwd,
                 wchar_t* out, size_t cap,
                 wchar_t* scratch, size_t scap)
{
    const wchar_t* p;
    size_t len, sp = 0, op = 0, i;
    size_t seg[RD_MAX_SEG];
    int nseg = 0, fixed_seg = 0, unc = 0;
    int is_abs_drive = 0;

    if (!in || !out || !scratch || !cwd) return RD_E_NULL;
    if (cap < 4 || scap < 4) return RD_E_SMALL;
    out[0] = 0;

    len = rd_len(in);
    if (len == 0) return RD_E_EMPTY;
    if (len + 2 > scap) return RD_E_LONG;

    p = in;

    /* 1) 设备前缀 \\?\  \\?\UNC\  \\.\ */
    if (p[0] == L'\\' && p[1] == L'\\' && (p[2] == L'?' || p[2] == L'.') && p[3] == L'\\') {
        p += 4;
        if ((p[0] == L'U' || p[0] == L'u') && (p[1] == L'N' || p[1] == L'n') &&
            (p[2] == L'C' || p[2] == L'c') && p[3] == L'\\') {
            p += 4;
            unc = 1;
        }
    }

    /* 2) 压重复分隔符 + / → \ （开头的 UNC 双斜线在下面单独补回） */
    {
        int lastsep = 0;
        if (unc) { scratch[sp++] = L'\\'; scratch[sp++] = L'\\'; lastsep = 1; }
        for (i = 0; p[i]; i++) {
            wchar_t c = p[i];
            if (rd_is_sep(c)) {
                if (lastsep) continue;
                c = L'\\';
                lastsep = 1;
            } else {
                lastsep = 0;
            }
            if (sp + 1 >= scap) return RD_E_LONG;
            scratch[sp++] = c;
        }
        scratch[sp] = 0;
    }
    if (sp == 0) return RD_E_EMPTY;

    /* 3) 决定基底：绝对盘符 / UNC / 盘根相对 / 相对 */
    {
        size_t k = 0;
        int has_drive = (sp >= 2 && scratch[1] == L':' &&
                         ((scratch[0] >= L'A' && scratch[0] <= L'Z') ||
                          (scratch[0] >= L'a' && scratch[0] <= L'z'))) ? 1 : 0;

        if (has_drive) {
            if (!rd_append(out, cap, &op, scratch, 2)) return RD_E_SMALL;
            k = 2;
            is_abs_drive = 1;
            if (scratch[k] == L'\\') k++;
        } else if (unc) {
            /* \\server\share 是固定基底，不许被 .. 弹出 */
            if (!rd_append(out, cap, &op, scratch, sp > 1 ? 2 : sp)) return RD_E_SMALL;
            k = 2;
            while (k < sp && nseg < 2) {
                size_t st;
                while (k < sp && scratch[k] == L'\\') k++;
                st = k;
                while (k < sp && scratch[k] != L'\\') k++;
                if (k > st) {
                    if (!rd_append(out, cap, &op, L"\\", 1)) return RD_E_SMALL;
                    if (!rd_append(out, cap, &op, scratch + st, k - st)) return RD_E_SMALL;
                    nseg++;
                }
            }
            fixed_seg = nseg;
        } else if (sp >= 1 && scratch[0] == L'\\') {
            /* 盘根相对 "\archive\x"：用 CWD 的盘符 */
            if (cwd[0] && cwd[1] == L':') {
                if (!rd_append(out, cap, &op, cwd, 2)) return RD_E_SMALL;
            } else {
                return RD_MISS;                    /* 拿不到盘符 → 不判定 */
            }
            k = 1;
            is_abs_drive = 1;
        } else {
            /* 纯相对：拼 CWD（假定 CWD 已是绝对路径） */
            if (!rd_append(out, cap, &op, cwd, rd_len(cwd))) return RD_E_SMALL;
            k = 0;
            /* 去掉 CWD 尾随分隔符，统一由段循环补 */
            while (op > 1 && out[op - 1] == L'\\') op--;
            out[op] = 0;
            /* 关键：CWD 自己的段也要进栈，否则前导 .. 弹不动它们
             * （实测踩过：..\..\..\archive\x 会误判成「游戏根\archive\x」） */
            {
                size_t p = (op > 1 && out[1] == L':') ? 2 : 0;
                while (p < op) {
                    while (p < op && out[p] == L'\\') p++;
                    if (p >= op) break;
                    if (nseg >= RD_MAX_SEG) return RD_E_LONG;
                    seg[nseg++] = p - 1;              /* 段前分隔符的位置 */
                    while (p < op && out[p] != L'\\') p++;
                }
                fixed_seg = 0;
            }
        }

        /* 4) 段循环：折叠 . 与 ..；UNC 的 server/share 固定不动 */
        while (k < sp) {
            size_t st;
            while (k < sp && scratch[k] == L'\\') k++;
            st = k;
            while (k < sp && scratch[k] != L'\\') k++;
            if (k == st) break;
            {
                size_t n = k - st;
                if (n == 1 && scratch[st] == L'.') continue;
                if (n == 2 && scratch[st] == L'.' && scratch[st + 1] == L'.') {
                    if (nseg > fixed_seg) {
                        op = seg[--nseg];
                        out[op] = 0;
                    }
                    continue;
                }
                if (nseg >= RD_MAX_SEG) return RD_E_LONG;
                if (!rd_append(out, cap, &op, L"\\", 1)) return RD_E_SMALL;
                seg[nseg++] = op - 1;
                if (!rd_append(out, cap, &op, scratch + st, n)) return RD_E_SMALL;
            }
        }
        (void)is_abs_drive;
    }

    /* 5) 末段去尾随空格/点，再去尾随分隔符（保留 "X:\" 这种根） */
    for (;;) {
        if (op > 1 && (out[op - 1] == L' ' || out[op - 1] == L'.')) { op--; out[op] = 0; continue; }
        if (op > 1 && out[op - 1] == L'\\' && !(op == 3 && out[1] == L':')) { op--; out[op] = 0; continue; }
        break;
    }
    if (op == 0) return RD_E_EMPTY;
    out[op] = 0;
    return RD_HIT;    /* 归一化成功 */
}

/* 是否落在 self_root（我们自己的包目录）之下 —— 防自咬 / 防二次改道 */
static int rd_under(const wchar_t* path, const wchar_t* root)
{
    size_t rl;
    if (!root || !root[0]) return 0;
    rl = rd_len(root);
    if (rl == 0) return 0;
    if (!rd_eqi_n(path, root, rl)) return 0;
    return (path[rl] == 0 || rd_is_sep(path[rl])) ? 1 : 0;
}

/* 严格模式：父目录的父目录必须「正好等于」root（= 游戏根），
 * 这一条同时干掉「别处同名 archive 目录」和「mods 目录里的其他 lnk」。 */
int rd_match(const wchar_t* norm, const wchar_t* root, const wchar_t* self_root)
{
    size_t len, i, j, k, nlen;
    int t, idx = -1;

    if (!norm || !norm[0]) return 0;
    len = rd_len(norm);

    i = len;
    while (i > 0 && !rd_is_sep(norm[i - 1])) i--;       /* i = 文件名的起点 */
    nlen = rd_strip_tail(norm + i, len - i);
    if (nlen == 0) return 0;
    for (t = 0; t < RD_TARGET_COUNT; t++) {
        if (rd_len(RD_NAMES[t]) == nlen && rd_eqi_n(norm + i, RD_NAMES[t], nlen)) { idx = t; break; }
    }
    if (idx < 0) return 0;                               /* 文件名不在白名单 */

    if (i == 0) return 0;                                /* 没有父目录 */
    j = i - 1;                                           /* 文件名前的分隔符 */
    k = j;
    while (k > 0 && !rd_is_sep(norm[k - 1])) k--;         /* k = 父目录名起点 */
    if (j - k != RD_PARENT_LEN) return 0;                 /* 父目录名长度不对 */
    if (!rd_eqi_n(norm + k, RD_PARENT, RD_PARENT_LEN)) return 0;   /* 父目录 ≠ archive */

    if (rd_under(norm, self_root)) return 0;              /* 自己的包目录，不接力 */

    if (root && root[0]) {
        size_t rl = rd_len(root);
        size_t pl = (k > 0) ? (k - 1) : 0;                /* 父目录的父目录长度 */
        while (pl > 1 && norm[pl - 1] == L'\\') pl--;
        if (pl != rl) return 0;                           /* 不在游戏根下的 archive\ */
        if (!rd_eqi_n(norm, root, rl)) return 0;
    }
    return idx + 1;                                       /* 1..3 = 命中的白名单下标+1 */
}

/* 目标路径 = <mods_archive>\<文件名>（统一取白名单里的规范大小写） */
int rd_target_path(const wchar_t* mods_archive, int idx, wchar_t* out, size_t cap)
{
    size_t dl, nl, i;
    if (!mods_archive || !out || idx < 0 || idx >= RD_TARGET_COUNT) return RD_E_NULL;
    dl = rd_len(mods_archive);
    nl = rd_len(RD_NAMES[idx]);
    if (dl + 1 + nl + 1 > cap) return RD_E_SMALL;
    for (i = 0; i < dl; i++) out[i] = mods_archive[i];
    out[dl] = L'\\';
    for (i = 0; i < nl; i++) out[dl + 1 + i] = RD_NAMES[idx][i];
    out[dl + 1 + nl] = 0;
    return RD_HIT;
}

/* ============ 初始化期数据闸门（3/3） ============
 * 纯函数：三件在不在，由调用方探好后以位图喂进来（bit i = RD_NAMES[i] 存在），
 * 于是「0/1/2/3 件」四种组合可以离线打靶，完全不必碰文件系统。
 *
 * 纪律（初始化检查）：**不是 3/3 就整套不装，一个槽都不写。**
 * 初始化期混装是「可预见的错误」（忘了拷一个文件），直接拒绝最干净；
 * 运行期混装是「意外」（文件被删/被杀软隔离），那时宁可混装也别崩（走 MISS 回落）。
 * 分层不是折中，是两个不同的失效场景，处理方式本来就该不同。 */
#define RD_GATE_OK       1     /* 3/3 → 装 */
#define RD_GATE_NONE     0     /* 0/3 → 不装 */
#define RD_GATE_PARTIAL (-2)   /* 1~2/3 → 不装（拒绝半套） */
#define RD_GATE_ALL_MASK ((1 << RD_TARGET_COUNT) - 1)

int rd_gate(int presentMask, int* outHave, int* outMissingMask)
{
    int i, have = 0, missing = 0;
    for (i = 0; i < RD_TARGET_COUNT; i++) {
        if (presentMask & (1 << i)) have++;
        else missing |= (1 << i);
    }
    if (outHave) *outHave = have;
    if (outMissingMask) *outMissingMask = missing;
    if (have == RD_TARGET_COUNT) return RD_GATE_OK;
    return (have == 0) ? RD_GATE_NONE : RD_GATE_PARTIAL;
}

/* ============ 判定总入口（纯函数：喂字符串，出结论 + 目标路径） ============
 * 返回 1 = 命中并给出 out_target；0 = 放行；负值 = 输入错误（放行）。
 * 所有 Win32 事实（CWD / 游戏根 / 包目录 / 文件是否存在）都由调用方以参数喂进来，
 * 所以这函数可以在没有游戏的机器上跑 40 条用例。 */
int rd_decide(const wchar_t* in, const wchar_t* cwd,
              const wchar_t* root, const wchar_t* self_root,
              const wchar_t* mods_archive,
              wchar_t* out_target, size_t cap,
              wchar_t* scratch, size_t scap,
              int* out_idx,
              wchar_t* out_norm, size_t normcap)
{
    wchar_t norm[RD_MAX_PATH];
    int n, m;
    if (out_idx) *out_idx = -1;
    if (out_norm && normcap) out_norm[0] = 0;
    if (!in || !cwd || !root || !self_root || !mods_archive || !out_target) return RD_E_NULL;
    if (rd_tail_index(in) < 0) return RD_MISS;            /* 廉价过滤（先于一切） */

    n = rd_normalize(in, cwd, norm, RD_MAX_PATH, scratch, scap);
    if (n != RD_HIT) return (n < 0) ? n : RD_MISS;
    if (out_norm && normcap) {
        size_t i = 0;
        while (norm[i] && i + 1 < normcap) { out_norm[i] = norm[i]; i++; }
        out_norm[i] = 0;
    }

    m = rd_match(norm, root, self_root);
    if (m <= 0) return RD_MISS;

    if (rd_target_path(mods_archive, m - 1, out_target, cap) != RD_HIT) return RD_E_SMALL;
    if (out_idx) *out_idx = m - 1;
    return RD_HIT;
}

/* ---- 配置文件解析（也是纯函数，能单测） ----
 * 支持 "#; " 注释、空行、key=value、值两侧去空格。命中返回 1 并写出值。 */
int rd_cfg_get(const char* text, const char* key, char* out, size_t cap)
{
    size_t kl, i = 0;
    if (!text || !key || !out || cap < 2) return 0;
    kl = 0;
    while (key[kl]) kl++;

    while (text[i]) {
        size_t ls = i, le, k = 0, vs, ve;
        while (text[i] && text[i] != '\n' && text[i] != '\r') i++;
        le = i;
        while (i && (text[i] == '\n' || text[i] == '\r')) i++;

        while (ls < le && (text[ls] == ' ' || text[ls] == '\t')) ls++;
        if (ls >= le || text[ls] == '#' || text[ls] == ';') continue;
        while (le > ls && (text[le - 1] == ' ' || text[le - 1] == '\t')) le--;

        vs = ls;
        while (vs < le && text[vs] != '=') vs++;
        if (vs >= le) continue;
        ve = vs + 1;
        while (ve < le && (text[ve] == ' ' || text[ve] == '\t')) ve++;
        while (vs > ls && (text[vs - 1] == ' ' || text[vs - 1] == '\t')) vs--;

        if (vs - ls != kl) continue;
        for (k = 0; k < kl; k++) {
            char a = text[ls + k], b = key[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (k != kl) continue;

        {
            size_t n = le - ve;
            if (n + 1 > cap) n = cap - 1;
            for (k = 0; k < n; k++) out[k] = text[ve + k];
            out[n] = 0;
        }
        return 1;
    }
    return 0;
}

/* =====================================================================
 * [B] Win32 段
 * ===================================================================== */
#ifndef RD_PURE_ONLY

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <string.h>
#pragma comment(lib, "psapi.lib")

#ifdef RD_WITH_MINHOOK
#include "MinHook.h"
#endif

typedef HANDLE (WINAPI *PFN_CreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef HANDLE (WINAPI *PFN_CreateFileA)(LPCSTR,  DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
/* CreateFile2：没有 dwFlagsAndAttributes、没有 LPSECURITY_ATTRIBUTES 形参；
 * 标志与安全属性都塞在最后一个 pCreateExParams 里（这里用 LPVOID 表示，不依赖新 SDK）。 */
typedef HANDLE (WINAPI *PFN_CreateFile2)(LPCWSTR, DWORD, DWORD, DWORD, LPVOID);

/* detour 前置声明（rd_patch_module 要用到函数地址） */
static HANDLE WINAPI rd_detour_CreateFileW(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static HANDLE WINAPI rd_detour_CreateFileA(LPCSTR,  DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static HANDLE WINAPI rd_detour_CreateFile2(LPCWSTR, DWORD, DWORD, DWORD, LPVOID);

/* ---------- 全局状态 ---------- */
static HANDLE            g_hLog       = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION  g_logLock;
static CRITICAL_SECTION  g_decideLock;
static int               g_locksReady = 0;

static PFN_CreateFileW   g_realW = NULL;      /* kernel32!CreateFileW 真身 */
static PFN_CreateFileA   g_realA = NULL;
static PFN_CreateFile2   g_real2 = NULL;      /* kernel32!CreateFile2 真身（Win7 上可能为 NULL） */
static PFN_CreateFileW   g_callW = NULL;      /* detour 内部该调的「真身」（inline 时 = trampoline） */
static PFN_CreateFileA   g_callA = NULL;
static PFN_CreateFile2   g_call2 = NULL;

static int               g_cf2 = 1;           /* CreateFile2 兜底开关：缺省开 */
static int               g_enabled = 0;       /* 1 = 已装且三件齐 */
static int               g_modeInline = 0;
static ULONGLONG         g_t0 = 0;

static wchar_t           g_gameRoot[RD_MAX_PATH];
static wchar_t           g_selfRoot[RD_MAX_PATH];   /* <根>\mods\<包名> */
static wchar_t           g_modsArchive[RD_MAX_PATH];/* <根>\mods\<包名>\archive */
static wchar_t           g_scratch[RD_MAX_PATH];

static char              g_pack[128] = RD_PACK_NAME;   /* 缺省值来自 rd_pack.h（唯一定义处） */

/* IAT 打补丁记账（崩溃安全：任何一步失败，全部按记录回滚） */
typedef struct { void** slot; void* orig; } RdSlot;
static RdSlot            g_slots[64];
static int               g_slotN = 0;

static volatile LONG     g_hit[RD_TARGET_COUNT];
static volatile LONG     g_hitSrc[3];                  /* 按入口分：W / A / 2 */
static volatile LONG     g_tailRej[RD_TARGET_COUNT];   /* 文件名中了但路径闸门没过（排障用） */
static volatile LONG     g_miss = 0;
static volatile LONG     g_pass = 0;
static __declspec(thread) int t_inDetour = 0;

/* ---------- 日志 ---------- */
static void rd_w2u8(const wchar_t* w, char* out, size_t cap)
{
    int n;
    if (cap == 0) return;
    out[0] = 0;
    if (!w) return;
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
    if (n <= 0) out[0] = 0;
}

static void rd_logf(const char* fmt, ...)
{
    char buf[2048];
    int n;
    va_list ap;
    DWORD wr = 0;
    if (g_hLog == INVALID_HANDLE_VALUE) return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n > sizeof(buf) - 3) n = (int)sizeof(buf) - 3;
    if (g_locksReady) EnterCriticalSection(&g_logLock);
    WriteFile(g_hLog, buf, (DWORD)n, &wr, NULL);
    WriteFile(g_hLog, "\r\n", 2, &wr, NULL);
    if (g_locksReady) LeaveCriticalSection(&g_logLock);
}

static void rd_log_init(const wchar_t* dllDir)
{
    wchar_t path[RD_MAX_PATH];
    size_t i;
    for (i = 0; dllDir[i] && i + 1 < RD_MAX_PATH; i++) path[i] = dllDir[i];
    path[i] = 0;
    /* <dll目录>\<包名>.log */
    {
        char ansi[512];
        size_t k = 0, j;
        for (j = 0; g_pack[j] && k < sizeof(ansi) - 1; j++) ansi[k++] = g_pack[j];
        ansi[k] = 0;
        if (i + k + 20 < RD_MAX_PATH) {
            size_t j2;
            for (j2 = 0; ansi[j2] && i + j2 + 1 < RD_MAX_PATH; j2++) path[i + 1 + j2] = (wchar_t)ansi[j2];
            path[i] = L'\\';
            i = i + 1 + j2;
            path[i] = 0;
        }
    }
    {
        const wchar_t* suf = L".log";          /* 日志 = <dll目录>\<包名>.log */
        size_t j;
        for (j = 0; suf[j] && i + j + 1 < RD_MAX_PATH; j++) path[i + j] = suf[j];
        path[i + j] = 0;
    }
    /* 开日志一定要用真身，且发生在装钩之前 —— 不会自咬 */
    g_hLog = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* ---------- 路径工具（Win32 侧） ---------- */
static int rd_file_exists(const wchar_t* p)
{
    DWORD a = GetFileAttributesW(p);
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

static void rd_dir_of(const wchar_t* file, wchar_t* out, size_t cap)
{
    size_t i, n;
    if (!file || !out || cap < 2) return;
    n = 0;
    while (file[n] && n + 1 < cap) { out[n] = file[n]; n++; }
    out[n] = 0;
    i = n;
    while (i > 0 && out[i - 1] != L'\\' && out[i - 1] != L'/') i--;
    if (i > 0) i--;
    if (i == 2 && out[1] == L':') i = 3;      /* 保留 "D:\" */
    out[i] = 0;
}

static void rd_join(wchar_t* out, size_t cap, const wchar_t* a, const wchar_t* b)
{
    size_t i = 0, j;
    while (a[i] && i + 1 < cap) { out[i] = a[i]; i++; }
    if (i > 0 && out[i - 1] != L'\\' && i + 1 < cap) out[i++] = L'\\';
    for (j = 0; b[j] && i + 1 < cap; j++) out[i++] = b[j];
    out[i] = 0;
}

/* ---------- 配置 ---------- */
static void rd_read_config(const wchar_t* dllDir, int* wantRedirect, int* wantInline,
                           int* strict, int* wantCf2)
{
    wchar_t path[RD_MAX_PATH];
    char    txt[4096];
    HANDLE  h;
    DWORD   got = 0;
    char    v[128] = { 0 };
    wchar_t name[256];
    size_t  i;

    *wantRedirect = 1;      /* 缺省开：装了就该干活 */
    *wantInline   = 0;      /* 默认使用 IAT */
    *strict       = 1;
    *wantCf2      = 1;      /* 缺省开：CreateFile2 兜底现在就上 */

    for (i = 0; i < 255 && g_pack[i]; i++) name[i] = (wchar_t)g_pack[i];
    name[i] = 0;
    rd_join(path, RD_MAX_PATH, dllDir, name);
    {
        size_t l = rd_len(path);
        const wchar_t* suf = L".ini";          /* 配置 = <dll目录>\<包名>.ini */
        size_t j;
        for (j = 0; suf[j] && l + j + 1 < RD_MAX_PATH; j++) path[l + j] = suf[j];
        path[l + j] = 0;
    }

    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;      /* 没配置文件 = 用缺省 */
    if (!ReadFile(h, txt, sizeof(txt) - 1, &got, NULL)) got = 0;
    txt[got] = 0;
    CloseHandle(h);

    if (rd_cfg_get(txt, "redirect", v, sizeof(v))) *wantRedirect = (v[0] == '1') ? 1 : 0;
    v[0] = 0;
    if (rd_cfg_get(txt, "mode", v, sizeof(v)) && v[0]) {
        if ((v[0] == 'b' || v[0] == 'B')) *wantInline = 1;   /* both */
        else if ((v[0] == 'i' || v[0] == 'I') && (v[1] == 'n' || v[1] == 'N')) *wantInline = 1;
        else *wantInline = 0;                                 /* iat */
    }
    v[0] = 0;
    if (rd_cfg_get(txt, "strict", v, sizeof(v))) *strict = (v[0] == '0') ? 0 : 1;
    v[0] = 0;
    if (rd_cfg_get(txt, "cf2", v, sizeof(v))) *wantCf2 = (v[0] == '0') ? 0 : 1;
    v[0] = 0;
    if (rd_cfg_get(txt, "pack", v, sizeof(v)) && v[0]) {
        size_t k = 0;
        while (v[k] && k < sizeof(g_pack) - 1) { g_pack[k] = v[k]; k++; }
        g_pack[k] = 0;
    }
}

/* ---------- IAT 打补丁 ---------- */
static int rd_record_slot(void** slot)
{
    if (g_slotN >= (int)(sizeof(g_slots) / sizeof(g_slots[0]))) return 0;
    g_slots[g_slotN].slot = slot;
    g_slots[g_slotN].orig = *slot;
    g_slotN++;
    return 1;
}

static void rd_rollback_slots(void)
{
    while (g_slotN > 0) {
        DWORD prot = 0;
        void** slot;
        g_slotN--;
        slot = g_slots[g_slotN].slot;
        if (!slot) continue;
        if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prot)) {
            *slot = g_slots[g_slotN].orig;
            VirtualProtect(slot, sizeof(void*), prot, &prot);
        }
        g_slots[g_slotN].slot = NULL;
    }
}

static int rd_patch_module(HMODULE mod, HMODULE self, int* slotsInModule)
{
    BYTE* base = (BYTE*)mod;
    IMAGE_DOS_HEADER* dos;
    IMAGE_NT_HEADERS64* nt;
    IMAGE_DATA_DIRECTORY dir;
    IMAGE_IMPORT_DESCRIPTOR* imp;
    DWORD i;

    if (!mod || mod == self) return 0;      /* 自己的导入表不碰（日志/配置走真身更干净） */
    dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;

    dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return 0;
    imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);

    for (i = 0; imp[i].Name; i++) {
        IMAGE_THUNK_DATA64* oft;
        IMAGE_THUNK_DATA64* ft;
        if (!(imp[i].OriginalFirstThunk && imp[i].FirstThunk)) continue;
        /* 不按 DLL 名过滤：EXE 可能从 api-ms-win-core-file-* 导入，
         * 过滤名字会漏。真正的保险是下面「槽值必须仍等于真身」。 */
        oft = (IMAGE_THUNK_DATA64*)(base + imp[i].OriginalFirstThunk);
        ft  = (IMAGE_THUNK_DATA64*)(base + imp[i].FirstThunk);
        {
            DWORD k;
            for (k = 0; oft[k].u1.AddressOfData; k++) {
                const char* fn;
                void** slot;
                void*  want = NULL;
                void*  real = NULL;
                if (IMAGE_SNAP_BY_ORDINAL64(oft[k].u1.Ordinal)) continue;
                fn = (const char*)((IMAGE_IMPORT_BY_NAME*)(base + (size_t)oft[k].u1.AddressOfData))->Name;
                slot = (void**)&ft[k].u1.Function;

                if (_stricmp(fn, "CreateFileW") == 0) {
                    want = (void*)&rd_detour_CreateFileW;
                    real = (void*)g_realW;
                } else if (_stricmp(fn, "CreateFileA") == 0) {
                    want = (void*)&rd_detour_CreateFileA;
                    real = (void*)g_realA;
                } else if (_stricmp(fn, "CreateFile2") == 0) {
                    /* CreateFile2 兜底缺省开。关掉它 / 本机没有该导出时
                     * **优雅跳过**：不动这条槽，日志在 rd_init 里已经说明原因。 */
                    if (!g_cf2 || !g_real2) continue;
                    want = (void*)&rd_detour_CreateFile2;
                    real = (void*)g_real2;
                } else {
                    continue;
                }
                if (!want || !real) continue;

                /* 仅接管仍指向原函数的槽，保留其他模块的修改。 */
                {
                    void* cur = *slot;
                    if (cur == want) continue;                       /* 已是我们的 */
                    if (cur != real) continue;
                    if (!rd_record_slot(slot)) return -1;
                    {
                        DWORD prot = 0;
                        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prot)) {
                            g_slotN--;                                /* 撤销这条记录 */
                            return -1;
                        }
                        *slot = want;
                        VirtualProtect(slot, sizeof(void*), prot, &prot);
                    }
                    (*slotsInModule)++;
                }
            }
        }
    }
    return 0;
}

static int rd_patch_all_modules(HMODULE self, int* slotsTotal, int* modsTouched)
{
    HMODULE mods[512];
    DWORD   need = 0, got = 0, i;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) return -1;
    got = need / sizeof(HMODULE);
    if (got > 512) got = 512;
    *slotsTotal = 0;
    *modsTouched = 0;
    for (i = 0; i < got; i++) {
        int inMod = 0;
        if (rd_patch_module(mods[i], self, &inMod) != 0) return -1;
        if (inMod) { *slotsTotal += inMod; (*modsTouched)++; }
    }
    return 0;
}

/* ---------- 决策 + 计数 + 日志 ----------
 * 三个入口（W / A / 2）都走这里：**判定只有这一份**，src 只影响两件事——
 * 打开方式该怎么解释（CreateFile2 要先做参数形态归一）和日志里那个来源标签。 */
static int rd_try_redirect(int src, LPCWSTR name, DWORD access, DWORD disp, DWORD flags,
                           wchar_t* tgt, size_t cap)
{
    wchar_t cwd[RD_MAX_PATH];
    wchar_t seen[RD_MAX_PATH];
    int idx = -1, r;
    if (!g_enabled) return 0;
    if (!name) return 0;
    {
        int tail = rd_tail_index(name);
        if (tail < 0) { InterlockedIncrement(&g_pass); return 0; }
        if ((src == RD_SRC_2)
                ? !rd_flags_ok2((unsigned long)access, (unsigned long)disp, (unsigned long)flags)
                : !rd_flags_ok((unsigned long)access, (unsigned long)disp, (unsigned long)flags)) {
            InterlockedIncrement(&g_pass);
            return 0;
        }
        if (!GetCurrentDirectoryW(RD_MAX_PATH, cwd)) cwd[0] = 0;

        EnterCriticalSection(&g_decideLock);
        r = rd_decide(name, cwd, g_gameRoot, g_selfRoot, g_modsArchive,
                      tgt, cap, g_scratch, RD_MAX_PATH, &idx, seen, RD_MAX_PATH);
        if (r != RD_HIT) {
            /* 关键排障信息：文件名命中了，但路径闸门没过。
             * 这是「为什么没生效」和「装晚了」的分界线 —— 每个文件只打 2 条，避免刷屏。 */
            if (InterlockedIncrement(&g_tailRej[tail]) <= 2) {
                char nb[64], ob[2048], sb[2048];
                rd_w2u8(RD_NAMES[tail], nb, sizeof(nb));
                rd_w2u8(name, ob, sizeof(ob));
                rd_w2u8(seen, sb, sizeof(sb));
                if (sb[0] == 0) {
                    rd_logf("REDIRECT 未命中 tail=%s 来源=[%s] 原=%s 归一化失败（r=%d）",
                            nb, rd_src_tag(src), ob, r);
                } else {
                    rd_logf("REDIRECT 未命中 tail=%s 来源=[%s] 原=%s 归一化=%s（不在游戏根的 archive\\ 下，或落在自己的包目录）",
                            nb, rd_src_tag(src), ob, sb);
                }
            }
            LeaveCriticalSection(&g_decideLock);
            InterlockedIncrement(&g_pass);
            return 0;
        }
        if (!rd_file_exists(tgt)) {
            char nb[64], ob[1024], tb[1024];
            rd_w2u8(RD_NAMES[idx], nb, sizeof(nb));
            rd_w2u8(name, ob, sizeof(ob));
            rd_w2u8(tgt, tb, sizeof(tb));
            InterlockedIncrement(&g_miss);
            /* 回落原版：保证「没有数据也不崩」；但这条日志意味着本次会话是混装 */
            rd_logf("REDIRECT MISS [%s] %s 原=%s 目标=%s → 已回落原版（本次会话=混装）",
                    rd_src_tag(src), nb, ob, tb);
            LeaveCriticalSection(&g_decideLock);
            return 0;
        }
        {
            char nb[64], ob[2048], tb[2048];
            LONG n;
            rd_w2u8(RD_NAMES[idx], nb, sizeof(nb));
            rd_w2u8(name, ob, sizeof(ob));
            rd_w2u8(tgt, tb, sizeof(tb));
            n = InterlockedIncrement(&g_hit[idx]);
            InterlockedIncrement(&g_hitSrc[src]);
            rd_logf("REDIRECT [%s] %s（第 %ld 次）原=%s 新=%s", rd_src_tag(src), nb, (long)n, ob, tb);
            {
                LONG a = g_hit[0], b = g_hit[1], c = g_hit[2];
                int done = (a > 0) + (b > 0) + (c > 0);
                rd_logf("REDIRECT 自检 %d/%d 件已改道（装好≠生效，命中才算）", done, RD_TARGET_COUNT);
            }
        }
        LeaveCriticalSection(&g_decideLock);
        return 1;
    }
}

/* ---------- detour ---------- */
static HANDLE WINAPI rd_detour_CreateFileW(LPCWSTR name, DWORD access, DWORD share,
                                           LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                           DWORD flags, HANDLE tmpl)
{
    wchar_t tgt[RD_MAX_PATH];
    if (g_enabled && !t_inDetour) {
        int r;
        t_inDetour = 1;
        r = rd_try_redirect(RD_SRC_W, name, access, disp, flags, tgt, RD_MAX_PATH);
        t_inDetour = 0;
        if (r == 1) return g_callW(tgt, access, share, sa, disp, flags, tmpl);
    }
    return g_callW(name, access, share, sa, disp, flags, tmpl);
}

static HANDLE WINAPI rd_detour_CreateFileA(LPCSTR name, DWORD access, DWORD share,
                                           LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                           DWORD flags, HANDLE tmpl)
{
    wchar_t wide[RD_MAX_PATH];
    wchar_t tgt[RD_MAX_PATH];
    if (g_enabled && name && !t_inDetour) {
        int wl = MultiByteToWideChar(CP_ACP, 0, name, -1, wide, RD_MAX_PATH);
        if (wl > 0) {
            int r;
            t_inDetour = 1;
            r = rd_try_redirect(RD_SRC_A, wide, access, disp, flags, tgt, RD_MAX_PATH);
            t_inDetour = 0;
            /* 改道目标是我们的副本：一律用 W 入口打开（宽路径，不受 ANSI 代码页影响） */
            if (r == 1) return g_callW(tgt, access, share, sa, disp, flags, tmpl);
        }
    }
    return g_callA(name, access, share, sa, disp, flags, tmpl);
}

/* CreateFile2 兜底（缺省开）。
 * 与 W 的差别只在这里：处置值与 FILE_FLAG_* 的「住哪」不同 —— 处置值在第 4 个参数，
 * 标志在 pCreateExParams->dwFileFlags（可能为 NULL）。取出来交给 rd_flags_ok2 归一，
 * 判定本体与 W 完全同一份代码。改道时把原始 pCreateExParams **原样转发**（不改调用者语义）。 */
static HANDLE WINAPI rd_detour_CreateFile2(LPCWSTR name, DWORD access, DWORD share,
                                           DWORD dispAndFlags, LPVOID ext)
{
    wchar_t tgt[RD_MAX_PATH];
    if (g_enabled && name && !t_inDetour) {
        unsigned long ef = rd_cf2_ext_flags((const RdCf2Params*)ext);
        int r;
        t_inDetour = 1;
        r = rd_try_redirect(RD_SRC_2, name, access, dispAndFlags, ef, tgt, RD_MAX_PATH);
        t_inDetour = 0;
        if (r == 1) return g_call2(tgt, access, share, dispAndFlags, ext);
    }
    return g_call2(name, access, share, dispAndFlags, ext);
}

/* ---------- 可选 inline 层（MinHook）----------
 * 为什么可以存在：IAT 只改「导入表里的指针」，覆盖不到
 *   ① 自己 GetProcAddress 拿地址再调用；② 别的模块的导入表（我们也扫了，但那是
 *   初始化时刻已加载的模块）；③ ntdll 层直调。
 * 代价：改的是 kernel32 函数体首字节 → 影响全进程，回滚要还原字节。
 * 因此缺省关闭，配置 mode=both 才装。 */
#ifdef RD_WITH_MINHOOK
static PFN_CreateFileW g_trampW = NULL;
static PFN_CreateFileA g_trampA = NULL;

static int rd_install_inline(void)
{
    if (MH_Initialize() != MH_OK) {
        rd_logf("REDIRECT 注意 inline: MH_Initialize 失败（IAT 层不受影响）");
        return 0;
    }
    if (MH_CreateHook((LPVOID)(void*)g_realW, (LPVOID)&rd_detour_CreateFileW,
                      (LPVOID*)&g_trampW) != MH_OK || !g_trampW) {
        rd_logf("REDIRECT 注意 inline: CreateFileW 挂钩失败（IAT 层不受影响）");
        MH_Uninitialize();
        return 0;
    }
    if (MH_CreateHook((LPVOID)(void*)g_realA, (LPVOID)&rd_detour_CreateFileA,
                      (LPVOID*)&g_trampA) != MH_OK || !g_trampA) {
        rd_logf("REDIRECT 注意 inline: CreateFileA 挂钩失败，丢弃 inline 层");
        MH_RemoveHook((LPVOID)(void*)g_realW);
        g_trampW = NULL;
        MH_Uninitialize();
        return 0;
    }
    /* 先切「真身」到 trampoline，再 Enable —— 否则 Enable 之后到切换之间会自递归 */
    g_callW = g_trampW;
    g_callA = g_trampA;
    if (MH_EnableHook((LPVOID)(void*)g_realW) != MH_OK) {
        g_callW = g_realW; g_callA = g_realA;
        MH_RemoveHook((LPVOID)(void*)g_realW);
        MH_RemoveHook((LPVOID)(void*)g_realA);
        MH_Uninitialize();
        rd_logf("REDIRECT 注意 inline: EnableHook 失败（IAT 层不受影响）");
        return 0;
    }
    MH_EnableHook((LPVOID)(void*)g_realA);
    rd_logf("REDIRECT inline 已装（MinHook；覆盖不走 IAT 的调用）");
    return 1;
}
#endif

/* ---------- 时序自检：装钩时刻 = 进程启动后多少毫秒 ---------- */
static ULONGLONG rd_ms_since_process_start(void)
{
    FILETIME ct, et, kt, ut, now;
    ULARGE_INTEGER a, b;
    if (!GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt, &ut)) return 0;
    GetSystemTimeAsFileTime(&now);
    a.LowPart = ct.dwLowDateTime;   a.HighPart = ct.dwHighDateTime;
    b.LowPart = now.dwLowDateTime;  b.HighPart = now.dwHighDateTime;
    if (b.QuadPart <= a.QuadPart) return 0;
    return (b.QuadPart - a.QuadPart) / 10000ULL;
}

/* ---------- 初始化 ---------- */
int rd_init(void* hModuleSelf)
{
    wchar_t exePath[RD_MAX_PATH];
    wchar_t dllPath[RD_MAX_PATH];
    wchar_t dllDir[RD_MAX_PATH];
    wchar_t modsDir[RD_MAX_PATH];
    int wantRedirect = 1, wantInline = 0, strict = 1, wantCf2 = 1;
    int have = 0, i;
    int presentMask = 0, missingMask = 0, gate;
    int slots = 0, modsTouched = 0;

    InitializeCriticalSection(&g_logLock);
    InitializeCriticalSection(&g_decideLock);
    g_locksReady = 1;
    g_t0 = GetTickCount64();

    /* 1) 真身指针（先拿，后面日志才能用） */
    {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        if (!k32) k32 = LoadLibraryW(L"kernel32.dll");
        if (k32) {
            g_realW = (PFN_CreateFileW)(void*)GetProcAddress(k32, "CreateFileW");
            g_realA = (PFN_CreateFileA)(void*)GetProcAddress(k32, "CreateFileA");
            g_real2 = (PFN_CreateFile2)(void*)GetProcAddress(k32, "CreateFile2");
        }
        if (!g_realW || !g_realA) return 0;          /* 拿不到真身 → 一个字节都别改 */
        g_callW = g_realW;
        g_callA = g_realA;
        g_call2 = g_real2;
    }

    /* 2) 目录推导：dll 目录 / 游戏根 / 自己的包目录 */
    if (!GetModuleFileNameW((HMODULE)hModuleSelf, dllPath, RD_MAX_PATH)) return 0;
    if (!GetModuleFileNameW(NULL, exePath, RD_MAX_PATH)) return 0;
    rd_dir_of(dllPath, dllDir, RD_MAX_PATH);
    rd_dir_of(exePath, g_gameRoot, RD_MAX_PATH);

    rd_read_config(dllDir, &wantRedirect, &wantInline, &strict, &wantCf2);   /* 可能改 g_pack */
    rd_log_init(dllDir);

    rd_logf("==== E4q-R1 归档重定向层 ====");
    rd_logf("包名=%s 模式=%s strict=%d", g_pack, wantInline ? "both" : "iat", strict);

    /* CreateFile2 兜底的三种状态，日志必须能一眼分开 */
    g_cf2 = wantCf2;
    if (!wantCf2) {
        g_cf2 = 0;
        rd_logf("REDIRECT CreateFile2 兜底=off（配置 cf2=0，只挂 W/A 两个入口）");
    } else if (!g_real2) {
        g_cf2 = 0;
        rd_logf("REDIRECT CreateFile2 不可用，跳过（kernel32 无此导出或 GetProcAddress 失败；W/A 不受影响）");
    } else {
        rd_logf("REDIRECT CreateFile2 兜底=on（缺省；日志区分来源 [W]/[A]/[2]）");
    }

    /* 3) 总开关：redirect=0 → 连 hook 都不装（零副作用） */
    if (!wantRedirect) {
        rd_logf("REDIRECT 未装 reason=config redirect=0（本进程=原版行为）");
        return 0;
    }

    {
        char buf[512];
        rd_w2u8(g_gameRoot, buf, sizeof(buf));
        rd_logf("游戏根=%s", buf);
        rd_w2u8(dllDir, buf, sizeof(buf));
        rd_logf("模块目录=%s", buf);
    }

    /* 4) 组装自己的 archive 目录 <根>\mods\<包>\archive */
    rd_join(modsDir, RD_MAX_PATH, g_gameRoot, L"mods");
    {
        wchar_t pn[128];
        size_t k = 0;
        while (g_pack[k] && k < 127) { pn[k] = (wchar_t)g_pack[k]; k++; }
        pn[k] = 0;
        rd_join(g_selfRoot, RD_MAX_PATH, modsDir, pn);
        rd_join(g_modsArchive, RD_MAX_PATH, g_selfRoot, L"archive");
    }

    /* 5) 数据完整性闸门（初始化期）：**3/3 才装，否则一个槽都不写**
     * 判定本体是纯函数 rd_gate（离线可打 0/1/2/3 四种组合）。 */
    for (i = 0; i < RD_TARGET_COUNT; i++) {
        wchar_t p[RD_MAX_PATH];
        if (rd_target_path(g_modsArchive, i, p, RD_MAX_PATH) != RD_HIT) continue;
        if (rd_file_exists(p)) presentMask |= (1 << i);
    }
    gate = rd_gate(presentMask, &have, &missingMask);
    if (gate != RD_GATE_OK) {
        char tb[1024];
        rd_w2u8(g_modsArchive, tb, sizeof(tb));
        if (gate == RD_GATE_NONE) {
            rd_logf("REDIRECT 未装 reason=数据缺失 0/%d 目标目录=%s（本进程=原版行为）",
                    RD_TARGET_COUNT, tb);
        } else {
            char nb[256] = { 0 };
            int k;
            for (k = 0; k < RD_TARGET_COUNT; k++) {
                if (missingMask & (1 << k)) {
                    char one[64];
                    rd_w2u8(RD_NAMES[k], one, sizeof(one));
                    if (nb[0]) strcat_s(nb, sizeof(nb), ",");
                    strcat_s(nb, sizeof(nb), one);
                }
            }
            rd_logf("REDIRECT 未装 reason=数据缺失 %d/%d 缺=%s 目标目录=%s"
                    "（拒绝半套：三件缺任何一件整套不装，本进程=原版行为）",
                    have, RD_TARGET_COUNT, nb, tb);
        }
        return 0;                                   /* ★ 这里返回 = 一个槽都没写 */
    }

    /* 6) IAT 打补丁（全模块；事务式，失败全回滚） */
    if (rd_patch_all_modules((HMODULE)hModuleSelf, &slots, &modsTouched) != 0) {
        int rolled = g_slotN;
        rd_rollback_slots();
        rd_logf("REDIRECT 未装 reason=IAT 打补丁失败（已回滚 %d 槽，本进程=原版行为）", rolled);
        g_slotN = 0;
        return 0;
    }
    if (slots == 0) {
        rd_logf("REDIRECT 未装 reason=没有找到可接管的 CreateFile 导入槽（本进程=原版行为）");
        return 0;
    }

#ifdef RD_WITH_MINHOOK
    /* 7) 可选的 inline 层（MinHook）。注意：必须晚于 DllMain —— 默认关闭，发布版不支持 */
    if (wantInline && rd_install_inline()) {
        g_modeInline = 1;
    }
#else
    if (wantInline) rd_logf("REDIRECT 注意 mode=both 但本产物未编 inline 段（RD_WITH_MINHOOK 未定义）");
#endif

    g_enabled = 1;
    {
        ULONGLONG ms = rd_ms_since_process_start();
        char tb[1024];
        rd_w2u8(g_modsArchive, tb, sizeof(tb));
        rd_logf("REDIRECT 已装 槽=%d 模块=%d CreateFile2=%s 目标=%s 装钩时刻=进程启动后 %llu ms",
                slots, modsTouched, g_cf2 ? "开" : "关", tb, (unsigned long long)ms);
        rd_logf("REDIRECT 待验证：已装 ≠ 已生效，等第一条 REDIRECT <文件名> 命中才算数");
        if (ms > 20000ULL) {
            rd_logf("REDIRECT 注意：装钩时刻晚于 20 秒，若日志里始终没有 REDIRECT 命中，基本可判定装晚了");
        }
    }
    return 1;
}

static void rd_shutdown(int terminating)
{
    /* Process exit can leave the log lock orphaned and old import slots
     * unmapped or repurposed. Stop redirecting, try one summary, then leave
     * hooks and handles to process teardown. Explicit unload still restores. */
    if (terminating) {
        if (!g_enabled) return;
        if (g_hLog == INVALID_HANDLE_VALUE || !TryEnterCriticalSection(&g_logLock)) {
            g_enabled = 0;
            return;
        }
    }
    if (g_enabled) {
        int i, done = 0;
        for (i = 0; i < RD_TARGET_COUNT; i++) if (g_hit[i] > 0) done++;
        if (done == 0) {
            /* 这就是「该不该转代理」的那条判据 —— 只有这种情况才值得转。 */
            rd_logf("REDIRECT 自检 失败：已装好但零命中 → 装晚了或本进程从未读档（症状=读原版记录、出不了新招、不崩）");
            rd_logf("REDIRECT 判据：「已装」但三件一个都没改道 ⇒ 说明 ASI 装晚了；只有这时才转 dinput8 代理，别提前转");
        } else if (done < RD_TARGET_COUNT) {
            rd_logf("REDIRECT 自检 可疑：只改道 %d/%d 件（可能有别的打开路径绕过 IAT —— 例如 ntdll 直调）", done, RD_TARGET_COUNT);
        } else {
            rd_logf("REDIRECT 自检 通过：三件全部改道（重定向确实在本进程生效）");
        }
        rd_logf("REDIRECT 汇总 命中=%ld/%ld/%ld 来源 W=%ld A=%ld 2=%ld 未命中=%ld 放行=%ld 耗时=%llu ms",
                (long)g_hit[0], (long)g_hit[1], (long)g_hit[2],
                (long)g_hitSrc[RD_SRC_W], (long)g_hitSrc[RD_SRC_A], (long)g_hitSrc[RD_SRC_2],
                (long)g_miss, (long)g_pass,
                (unsigned long long)(GetTickCount64() - g_t0));
    }
    if (terminating) {
        g_enabled = 0;
        LeaveCriticalSection(&g_logLock);
        return;
    }
#ifdef RD_WITH_MINHOOK
    if (g_modeInline) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        g_modeInline = 0;
    }
#endif
    rd_rollback_slots();
    g_enabled = 0;
    if (g_hLog != INVALID_HANDLE_VALUE) { CloseHandle(g_hLog); g_hLog = INVALID_HANDLE_VALUE; }
}

/* The supported default is the import-table path. The optional inline
   mode is untested and must stay disabled under loader lock. */
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved)
{
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        rd_init((void*)hModule);
        break;
    case DLL_PROCESS_DETACH:
        rd_shutdown(reserved != NULL);
        break;
    default:
        break;
    }
    return TRUE;
}

#endif /* RD_PURE_ONLY */
