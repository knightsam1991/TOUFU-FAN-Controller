/* SPDX-License-Identifier: MIT */
#include <tusb.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>

#include "msc_disk.h"
#include "msc_files.h"       /* 构建时生成：虚拟盘静态文件 + 根目录模板 */
#include "fan_profile.h"     /* g_dev_hostname / g_dev_ip（fan_profile_init 之后有效） */

/* ---- 几何 ---- */
#define MSC_BLOCK_SIZE           512u
#define MSC_SECTORS_PER_CLUSTER  8u
#define MSC_CLUSTER_SIZE         (MSC_BLOCK_SIZE * MSC_SECTORS_PER_CLUSTER)  /* 4096 */
#define MSC_TOTAL_SECTORS        262144u            /* 128 MiB */
#define MSC_RESERVED_SECTORS     1u
#define MSC_NUM_FATS             2u
#define MSC_FAT_SECTORS          128u               /* 32768 项 × 2 B / 512 */
#define MSC_ROOT_ENTRIES         512u
#define MSC_ROOT_SECTORS         32u                /* 512 × 32 / 512 */
#define MSC_FAT1_LBA             MSC_RESERVED_SECTORS
#define MSC_FAT2_LBA             (MSC_FAT1_LBA + MSC_FAT_SECTORS)
#define MSC_ROOT_LBA             (MSC_FAT2_LBA + MSC_FAT_SECTORS)
#define MSC_DATA_LBA             (MSC_ROOT_LBA + MSC_ROOT_SECTORS)
#define MSC_FIRST_CLUSTER        2u

#define MSC_LAYOUT_VER           8u

/* 根目录下的两个文件夹（控制页与说明直接放在根目录） */
#define MSC_DIR_WIN              0                   /* Windows插件 */
#define MSC_DIR_LINUX            1                   /* Linux驱动 */
#define MSC_DIR_COUNT            2u

/* 现场生成的文件：根目录的控制页与说明（中 / 英） */
#define MSC_DYN_FILES            4u
#define MSC_MAX_ENTRIES          (MSC_PACK_COUNT + MSC_DYN_FILES + MSC_DIR_COUNT + 4u)

#define MSC_ATTR_FILE            0x20u
#define MSC_ATTR_DIR             0x10u

typedef struct {
    const uint16_t *name16;                 /* UTF-16 长文件名 */
    uint8_t         name_len;
    char            sfn[11];                /* 8.3 短名，空格补齐 */
    uint8_t         attr;                   /* 文件 0x20 / 目录 0x10 */
    int16_t         parent;                 /* 所属目录，-1 = 根目录 */
    const uint8_t  *flash;                  /* Flash 内容 */
    uint8_t        *ram;                    /* RAM 内容（现场生成的文本） */
    uint32_t        size;                   /* 文件字节数；目录恒为 0 */
    uint16_t        start;                  /* 起始簇 */
    uint16_t        clusters;
} disk_entry_t;

static disk_entry_t s_entries[MSC_MAX_ENTRIES];
static uint16_t     s_entry_count;
static uint32_t     s_end_cluster = MSC_FIRST_CLUSTER;   /* 最后一个用到的簇 + 1 */
static uint8_t      s_boot[MSC_BLOCK_SIZE];
static uint8_t      s_ram_html[MSC_CLUSTER_SIZE];
static uint8_t      s_ram_html_en[3072];
static uint8_t      s_ram_txt[MSC_CLUSTER_SIZE];
static uint8_t      s_ram_txt_en[3072];
static bool         s_ready;

static inline void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static inline void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* LFN 校验和：对短名 11 字节做旋转累加 */
static uint8_t lfn_sum(const char s[11])
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + (uint8_t)s[i]);
    return sum;
}

/* LFN 的 13 个字符槽分布：0-4 → +1，5-10 → +14，11-12 → +28 */
static void lfn_slot(uint8_t *e, int slot, uint16_t c)
{
    int off = (slot < 5) ? (1 + slot * 2)
            : (slot < 11 ? (14 + (slot - 5) * 2) : (28 + (slot - 11) * 2));
    e[off] = (uint8_t)c;
    e[off + 1] = (uint8_t)(c >> 8);
}

/* 一个 LFN 项装 13 个字符，物理顺序与逻辑顺序相反 */
static void emit_lfn_chunk(uint8_t *e, const uint16_t *name, int n, int num, int i,
                           uint8_t sum, uint8_t type)
{
    int chunk = num - 1 - i;
    memset(e, 0xFF, 32);
    e[0]  = (uint8_t)((chunk + 1) | (i == 0 ? 0x40 : 0));
    e[11] = 0x0F;                            /* ATTR_LONG_NAME */
    e[12] = type;
    e[13] = sum;
    e[26] = 0; e[27] = 0;
    for (int j = 0; j < 13; j++) {
        int k = chunk * 13 + j;
        uint16_t c = (k < n) ? name[k] : (k == n ? 0x0000u : 0xFFFFu);
        lfn_slot(e, j, c);
    }
}

static void make_sfn_entry(uint8_t *e, const char name[11], uint8_t attr,
                           uint16_t cluster, uint32_t size)
{
    memset(e, 0, 32);
    memcpy(e, name, 11);
    e[11] = attr;
    put16(e + 14, 0x0000);                   /* 创建时间 00:00:00 */
    put16(e + 16, 0x5C21);                   /* 创建日期 2026-01-01 */
    put16(e + 18, 0x5C21);                   /* 最后访问日期 */
    put16(e + 20, 0x0000);                   /* 首簇高 16 位（FAT16 = 0） */
    put16(e + 22, 0x0000);                   /* 写入时间 */
    put16(e + 24, 0x5C21);                   /* 写入日期 */
    put16(e + 26, cluster);
    put32(e + 28, size);
}

/* "." 和 ".."：短名直接用点号，不需要 LFN */
static void make_dot_entry(uint8_t *e, const char *dot, uint16_t cluster)
{
    char sfn[11];
    memset(sfn, ' ', sizeof(sfn));
    memcpy(sfn, dot, strlen(dot));
    make_sfn_entry(e, sfn, MSC_ATTR_DIR, cluster, 0);
}

static void make_volume_label(uint8_t out[11])
{
    memset(out, ' ', 11);
    const char *s = g_dev_hostname;          /* 恒为 "TFC-XXXX" */
    int n = 0;
    while (s && *s && n < 11) {
        char c = *s++;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if ((unsigned char)c < 0x20u || c == '.') continue;
        out[n++] = (uint8_t)c;
    }
    if (n == 0) memcpy(out, "TOUFU FAN  ", 11);
}

/* 8.3 短名允许的字符，转大写；不合法返回 0 */
static char sfn_upper(uint16_t c)
{
    if (c >= 'a' && c <= 'z') c = (uint16_t)(c - 'a' + 'A');
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return (char)c;
    switch (c) {
    case '$': case '%': case '\'': case '-': case '_': case '@': case '~':
    case '`': case '!': case '(': case ')': case '{': case '}': case '^':
    case '#': case '&':
        return (char)c;
    default:
        return 0;
    }
}

/* 由长名推 8.3 短名；suffix 非 0 时强制加 ~N 后缀用于去重 */
static void build_sfn(const uint16_t *name, int n, unsigned suffix, char out[11])
{
    char buf[11];
    char ext[3] = { ' ', ' ', ' ' };
    char tail[4];
    int  tail_len = 0;
    int  dot = -1;
    int  total = 0;
    int  bn = 0;

    for (int i = n - 1; i >= 0; i--) {
        if (name[i] == '.') { dot = i; break; }
    }
    int base_end = (dot >= 0) ? dot : n;

    for (int i = 0; i < base_end; i++) {
        if (sfn_upper(name[i])) total++;
    }

    if (suffix) tail_len = snprintf(tail, sizeof(tail), "~%u", suffix);
    if (tail_len < 0) tail_len = 0;

    int keep = (suffix || total > 8) ? (8 - tail_len) : total;
    if (keep < 1) keep = 1;

    memset(buf, ' ', sizeof(buf));
    for (int i = 0; i < base_end && bn < keep; i++) {
        char c = sfn_upper(name[i]);
        if (c) buf[bn++] = c;
    }
    if (suffix || total > 8) {
        for (int i = 0; i < tail_len && bn < 8; i++) buf[bn++] = tail[i];
    }

    if (dot >= 0) {
        int en = 0;
        for (int i = dot + 1; i < n && en < 3; i++) {
            char c = sfn_upper(name[i]);
            if (c) ext[en++] = c;
        }
    }
    memcpy(buf + 8, ext, 3);
    memcpy(out, buf, 11);
}

/* ---------------- 条目表 ---------------- */

static int add_entry(const uint16_t *name16, uint8_t name_len, const char *sfn,
                     uint8_t attr, int16_t parent,
                     const uint8_t *flash, uint8_t *ram, uint32_t size)
{
    if (s_entry_count >= MSC_MAX_ENTRIES) return -1;
    int idx = (int)s_entry_count++;
    disk_entry_t *f = &s_entries[idx];
    memset(f, 0, sizeof(*f));
    f->name16   = name16;
    f->name_len = name_len;
    f->attr     = attr;
    f->parent   = parent;
    f->flash    = flash;
    f->ram      = ram;
    f->size     = size;
    if (sfn) {                               /* 非 ASCII 名字必须给定短名 */
        memset(f->sfn, ' ', 11);
        for (int k = 0; k < 11 && sfn[k]; k++) f->sfn[k] = sfn[k];
    }
    return idx;
}

static bool sfn_taken(const char sfn[11], int16_t parent, uint16_t upto)
{
    for (uint16_t i = 0; i < upto; i++) {
        if (s_entries[i].parent != parent) continue;
        if (memcmp(s_entries[i].sfn, sfn, 11) == 0) return true;
    }
    return false;
}

/* 给还没短名的条目分配 8.3 短名，同目录内重名就换 ~2、~3…… */
static void assign_short_names(void)
{
    for (uint16_t i = 0; i < s_entry_count; i++) {
        if (s_entries[i].sfn[0] != '\0') continue;
        bool ok = false;
        for (unsigned suffix = 0; suffix < 100 && !ok; suffix++) {
            char sfn[11];
            build_sfn(s_entries[i].name16, s_entries[i].name_len, suffix, sfn);
            if (sfn[0] == ' ') continue;             /* 纯非 ASCII 名字推不出短名 */
            if (sfn_taken(sfn, s_entries[i].parent, i)) continue;
            memcpy(s_entries[i].sfn, sfn, 11);
            ok = true;
        }
        if (!ok) {                                   /* 兜底：FILE~N */
            char tail[9];
            memset(s_entries[i].sfn, ' ', 11);
            snprintf(tail, sizeof(tail), "FILE~%u", (unsigned)(i + 1));
            memcpy(s_entries[i].sfn, tail, strlen(tail));
        }
    }
}

/* ---------------- 目录内容 ---------------- */

/* 一个容器里的 32 字节目录项总数：根目录含卷标，子目录含 . 和 .. */
static uint32_t container_count(int d)
{
    uint32_t n = (d < 0) ? 1u : 2u;
    for (uint16_t i = 0; i < s_entry_count; i++) {
        if (s_entries[i].parent != d) continue;
        n += (uint32_t)(s_entries[i].name_len / 13 + 1) + 1u;
    }
    return n;
}

static bool container_entry(int d, uint32_t idx, uint8_t *e)
{
    if (d < 0) {
        if (idx == 0) {
            uint8_t label[11];
            make_volume_label(label);
            make_sfn_entry(e, (const char *)label, 0x08, 0, 0);
            return true;
        }
    } else if (idx == 0) {
        make_dot_entry(e, ".", s_entries[d].start);
        return true;
    } else if (idx == 1) {
        int p = s_entries[d].parent;
        make_dot_entry(e, "..", (p < 0) ? 0 : s_entries[p].start);
        return true;
    }

    uint32_t base = (d < 0) ? 1u : 2u;
    for (uint16_t i = 0; i < s_entry_count; i++) {
        const disk_entry_t *f = &s_entries[i];
        if (f->parent != d) continue;
        int nlfn = f->name_len / 13 + 1;
        if (idx < base + (uint32_t)nlfn) {
            emit_lfn_chunk(e, f->name16, f->name_len, nlfn, (int)(idx - base),
                           lfn_sum(f->sfn), 0);
            return true;
        }
        if (idx == base + (uint32_t)nlfn) {
            make_sfn_entry(e, f->sfn, f->attr, f->start, f->size);
            return true;
        }
        base += (uint32_t)nlfn + 1u;
    }
    return false;
}

/* 按容器内扇区序号拼一个目录扇区；d = -1 表示根目录 */
static void fill_dir_sector(int d, uint32_t sec_idx, uint8_t *buf)
{
    uint32_t total = container_count(d);
    uint32_t first = sec_idx * (MSC_BLOCK_SIZE / 32u);

    memset(buf, 0, MSC_BLOCK_SIZE);
    for (uint32_t j = 0; j < MSC_BLOCK_SIZE / 32u; j++) {
        uint32_t idx = first + j;
        if (idx >= total) break;
        if (!container_entry(d, idx, buf + j * 32u)) break;
    }
}

/* 目录占用的簇数（目录内容按需生成，不占存储） */
static uint32_t dir_clusters(int d)
{
    uint32_t bytes = container_count(d) * 32u;
    uint32_t n = (bytes + MSC_CLUSTER_SIZE - 1u) / MSC_CLUSTER_SIZE;
    return n ? n : 1u;
}

/* ---------------- 簇分配 ---------------- */

static bool assign_clusters(void)
{
    const uint32_t max_clusters =
        (MSC_TOTAL_SECTORS - MSC_DATA_LBA) / MSC_SECTORS_PER_CLUSTER;
    uint32_t cluster = MSC_FIRST_CLUSTER;

    for (uint16_t i = 0; i < s_entry_count; i++) {
        disk_entry_t *f = &s_entries[i];
        uint32_t n = (f->attr & MSC_ATTR_DIR) ? dir_clusters((int)i)
                   : (f->size + MSC_CLUSTER_SIZE - 1u) / MSC_CLUSTER_SIZE;
        if (n == 0) n = 1;                   /* 空文件也占一个簇，避免簇 0 */
        if (cluster + n > max_clusters + MSC_FIRST_CLUSTER) return false;
        if (cluster + n > 0xFFF0u) return false;
        f->start    = (uint16_t)cluster;
        f->clusters = (uint16_t)n;
        cluster += n;
    }
    s_end_cluster = cluster;
    return true;
}

/* ---------------- FAT ---------------- */

static uint16_t fat_value(uint32_t cluster)
{
    if (cluster == 0) return 0xFFF8u;
    if (cluster == 1) return 0xFFFFu;
    for (uint16_t i = 0; i < s_entry_count; i++) {
        const disk_entry_t *f = &s_entries[i];
        uint32_t last = (uint32_t)f->start + f->clusters - 1u;
        if (cluster >= f->start && cluster <= last)
            return (cluster == last) ? 0xFFFFu : (uint16_t)(cluster + 1u);
    }
    return 0;
}

static void fill_fat_sector(uint32_t k, uint8_t *buf)
{
    memset(buf, 0, MSC_BLOCK_SIZE);
    uint32_t base = k * (MSC_BLOCK_SIZE / 2u);
    if (base >= s_end_cluster) return;       /* 这一片全是空闲簇，不必逐项算 */
    if (base > 0xFFFFu) return;
    for (uint32_t j = 0; j < MSC_BLOCK_SIZE / 2u; j++) {
        uint32_t c = base + j;
        if (c > 0xFFFFu) break;
        put16(buf + j * 2u, fat_value(c));
    }
}

/* ---------------- 扇区组装 ---------------- */

static const uint8_t *file_data(const disk_entry_t *f)
{
    return f->flash ? f->flash : f->ram;
}

static void make_sector(uint32_t lba, uint8_t buf[MSC_BLOCK_SIZE])
{
    if (lba == 0) {
        memcpy(buf, s_boot, MSC_BLOCK_SIZE);
        return;
    }

    if (lba >= MSC_FAT1_LBA && lba < MSC_FAT1_LBA + MSC_FAT_SECTORS) {
        fill_fat_sector(lba - MSC_FAT1_LBA, buf);
        return;
    }
    if (lba >= MSC_FAT2_LBA && lba < MSC_FAT2_LBA + MSC_FAT_SECTORS) {
        fill_fat_sector(lba - MSC_FAT2_LBA, buf);
        return;
    }

    if (lba >= MSC_ROOT_LBA && lba < MSC_ROOT_LBA + MSC_ROOT_SECTORS) {
        fill_dir_sector(-1, lba - MSC_ROOT_LBA, buf);
        return;
    }

    if (lba >= MSC_DATA_LBA) {
        uint32_t off     = lba - MSC_DATA_LBA;
        uint32_t cluster = MSC_FIRST_CLUSTER + off / MSC_SECTORS_PER_CLUSTER;
        uint32_t sec     = off % MSC_SECTORS_PER_CLUSTER;

        for (uint16_t i = 0; i < s_entry_count; i++) {
            const disk_entry_t *f = &s_entries[i];
            if (cluster < f->start ||
                cluster >= (uint32_t)f->start + f->clusters) continue;

            uint32_t in_cluster = (cluster - f->start) * MSC_SECTORS_PER_CLUSTER + sec;
            if (f->attr & MSC_ATTR_DIR) {
                fill_dir_sector((int)i, in_cluster, buf);
                return;
            }

            uint32_t fo = in_cluster * MSC_BLOCK_SIZE;
            if (fo >= f->size) {
                memset(buf, 0, MSC_BLOCK_SIZE);
                return;
            }
            uint32_t n = f->size - fo;
            if (n > MSC_BLOCK_SIZE) n = MSC_BLOCK_SIZE;
            memcpy(buf, file_data(f) + fo, n);
            if (n < MSC_BLOCK_SIZE) memset(buf + n, 0, MSC_BLOCK_SIZE - n);
            return;
        }
    }

    memset(buf, 0, MSC_BLOCK_SIZE);
}

/* ---------------- 现场生成的文件 ---------------- */

/* 控制页和说明的正文来自 usb-dist/root/*.in，只有 {{IP}} / {{HOST}} 是变量。
 * 这里把占位符换成设备当前地址，写进 RAM 缓冲；模板本身留在 Flash。 */
_Static_assert(MSC_TPL_PAGE_ZH_MAX < sizeof(s_ram_html), "page-zh template too large");
_Static_assert(MSC_TPL_PAGE_EN_MAX < sizeof(s_ram_html_en), "page-en template too large");
_Static_assert(MSC_TPL_README_ZH_MAX < sizeof(s_ram_txt), "readme-zh template too large");
_Static_assert(MSC_TPL_README_EN_MAX < sizeof(s_ram_txt_en), "readme-en template too large");

static uint32_t tpl_put(uint8_t *dst, uint32_t cap, uint32_t out, const char *s)
{
    while (*s && out + 1u < cap) dst[out++] = (uint8_t)*s++;
    return out;
}

static uint32_t render_tpl(uint8_t *dst, uint32_t cap, const uint8_t *tpl,
                           uint32_t tlen, const char *ip, const char *host)
{
    uint32_t i = 0, out = 0;

    while (i < tlen) {
        if (i + 6u <= tlen && memcmp(tpl + i, "{{IP}}", 6) == 0) {
            out = tpl_put(dst, cap, out, ip);
            i += 6u;
        } else if (i + 8u <= tlen && memcmp(tpl + i, "{{HOST}}", 8) == 0) {
            out = tpl_put(dst, cap, out, host);
            i += 8u;
        } else {
            if (out + 1u < cap) dst[out++] = tpl[i];
            i++;
        }
    }
    if (cap) dst[out] = '\0';
    return out;
}

/* 两个文件夹的长名（中文没有合法 8.3 短名，短名在 init 里显式给） */
static const uint16_t name_dir_win[]   = {
    'W', 'i', 'n', 'd', 'o', 'w', 's', 0x63D2, 0x4EF6
};
static const uint16_t name_dir_linux[] = { 'L', 'i', 'n', 'u', 'x', 0x9A71, 0x52A8 };

static const uint16_t name_html[] = {
    0x6253, 0x5F00, 0x63A7, 0x5236, 0x9875, 0x002E,
    0x0068, 0x0074, 0x006D
};
static const uint16_t name_html_en[] = {
    'O', 'p', 'e', 'n', '-', 'C', 'o', 'n', 't', 'r', 'o', 'l',
    '-', 'P', 'a', 'g', 'e', '.', 'h', 't', 'm', 'l'
};
static const uint16_t name_readme[] = {
    0x4F7F, 0x7528, 0x8BF4, 0x660E, 0x002E, 0x0074, 0x0078, 0x0074
};
static const uint16_t name_readme_en[] = {
    'R', 'E', 'A', 'D', 'M', 'E', '-', 'E', 'N', 0x002E, 't', 'x', 't'
};

void msc_disk_init(void)
{
    memset(s_boot, 0, sizeof(s_boot));
    memset(s_ram_html, 0, sizeof(s_ram_html));
    memset(s_ram_html_en, 0, sizeof(s_ram_html_en));
    memset(s_ram_txt, 0, sizeof(s_ram_txt));
    memset(s_ram_txt_en, 0, sizeof(s_ram_txt_en));
    memset(s_entries, 0, sizeof(s_entries));
    s_entry_count = 0;
    s_ready = false;

    /* ---- 扇区 0：boot + FAT16 BPB ---- */
    uint8_t *boot = s_boot;
    boot[0] = 0xEB; boot[1] = 0x3C; boot[2] = 0x90;
    memcpy(boot + 3, "MSDOS5.0", 8);
    put16(boot + 11, MSC_BLOCK_SIZE);              /* 字节/扇区 */
    boot[13] = MSC_SECTORS_PER_CLUSTER;            /* 扇区/簇 = 8 */
    put16(boot + 14, MSC_RESERVED_SECTORS);        /* 保留扇区 = 1 */
    boot[16] = MSC_NUM_FATS;                       /* FAT 份数 = 2 */
    put16(boot + 17, MSC_ROOT_ENTRIES);            /* 根目录条目数 = 512 */
    put16(boot + 19, 0);                           /* 总扇区 16 位（用 32 位字段） */
    boot[21] = 0xF8;                               /* 介质描述符 */
    put16(boot + 22, MSC_FAT_SECTORS);             /* 每 FAT 扇区数 = 128 */
    put16(boot + 24, 63);                          /* 每道扇区 */
    put16(boot + 26, 255);                         /* 磁头数 */
    put32(boot + 28, 0);                           /* 隐藏扇区 */
    put32(boot + 32, MSC_TOTAL_SECTORS);           /* 总扇区 32 位 = 262144 */
    boot[36] = 0x80;                               /* 驱动器号 */
    boot[38] = 0x29;                               /* 扩展引导标志 */
    put32(boot + 39, 0x20260000u | MSC_LAYOUT_VER);  /* 卷序列号（带布局版本） */
    make_volume_label(boot + 43);                  /* 卷标 = TFC-XXXX（纯 ASCII） */
    memcpy(boot + 54, "FAT16   ", 8);              /* 文件系统类型 */
    boot[510] = 0x55; boot[511] = 0xAA;

    /* ---- 两个文件夹 ---- */
    add_entry(name_dir_win, (uint8_t)(sizeof(name_dir_win) / sizeof(name_dir_win[0])),
              "WINDOWS    ", MSC_ATTR_DIR, -1, NULL, NULL, 0);
    add_entry(name_dir_linux, (uint8_t)(sizeof(name_dir_linux) / sizeof(name_dir_linux[0])),
              "LINUX      ", MSC_ATTR_DIR, -1, NULL, NULL, 0);

    /* ---- 1) 根目录：控制页与说明（模板见 usb-dist/root/，这里只替换 IP 与主机名） ---- */
    uint32_t n1  = render_tpl(s_ram_html, sizeof(s_ram_html),
                              MSC_TPL_PAGE_ZH, MSC_TPL_PAGE_ZH_LEN,
                              g_dev_ip, g_dev_hostname);
    uint32_t n1e = render_tpl(s_ram_html_en, sizeof(s_ram_html_en),
                              MSC_TPL_PAGE_EN, MSC_TPL_PAGE_EN_LEN,
                              g_dev_ip, g_dev_hostname);
    uint32_t n2  = render_tpl(s_ram_txt, sizeof(s_ram_txt),
                              MSC_TPL_README_ZH, MSC_TPL_README_ZH_LEN,
                              g_dev_ip, g_dev_hostname);
    uint32_t n3  = render_tpl(s_ram_txt_en, sizeof(s_ram_txt_en),
                              MSC_TPL_README_EN, MSC_TPL_README_EN_LEN,
                              g_dev_ip, g_dev_hostname);

    /* ---- 2) 根目录文件：控制页入口（中 / 英）+ 说明（中 / 英） ---- */
    add_entry(name_html, (uint8_t)(sizeof(name_html) / sizeof(name_html[0])),
              "OPENPA~1HTM", MSC_ATTR_FILE, -1, NULL, s_ram_html, n1);
    add_entry(name_html_en, (uint8_t)(sizeof(name_html_en) / sizeof(name_html_en[0])),
              "OPENCT~1HTM", MSC_ATTR_FILE, -1, NULL, s_ram_html_en, n1e);
    add_entry(name_readme, (uint8_t)(sizeof(name_readme) / sizeof(name_readme[0])),
              "SHIYON~1TXT", MSC_ATTR_FILE, -1, NULL, s_ram_txt, n2);
    add_entry(name_readme_en, (uint8_t)(sizeof(name_readme_en) / sizeof(name_readme_en[0])),
              "README~1TXT", MSC_ATTR_FILE, -1, NULL, s_ram_txt_en, n3);

    /* ---- 3) 打包进来的插件、驱动与各自的说明 ---- */
    for (uint16_t i = 0; i < MSC_PACK_COUNT; i++) {
        int16_t dir = MSC_PACK[i].dir ? MSC_DIR_LINUX : MSC_DIR_WIN;
        add_entry(MSC_PACK[i].name16, MSC_PACK[i].name_len, MSC_PACK[i].sfn,
                  MSC_ATTR_FILE, dir, MSC_PACK[i].data, NULL, MSC_PACK[i].size);
    }

    assign_short_names();
    if (!assign_clusters()) return;

    s_ready = true;
}

/* ---------------- TinyUSB 回调 ---------------- */

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset,
                          void *buffer, uint32_t bufsize)
{
    (void)lun;
    if (!s_ready || offset >= MSC_BLOCK_SIZE) return -1;

    uint8_t sector[MSC_BLOCK_SIZE];
    make_sector(lba, sector);
    uint32_t avail = MSC_BLOCK_SIZE - offset;
    uint32_t n = (bufsize < avail) ? bufsize : avail;
    memcpy(buffer, sector + offset, n);
    return (int32_t)n;
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset,
                           uint8_t *buffer, uint32_t bufsize)
{
    (void)lun; (void)lba; (void)offset; (void)buffer; (void)bufsize;
    return -1;                                  /* 只读盘 */
}

bool tud_msc_is_writable_cb(uint8_t lun)
{
    (void)lun;
    return false;
}

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8],
                        uint8_t product_id[16], uint8_t product_rev[4])
{
    (void)lun;
    memset(vendor_id, ' ', 8);
    memcpy(vendor_id, "TOUFU", 5);
    memset(product_id, ' ', 16);
    memcpy(product_id, "FAN CONTROL PAGE", 16);
    memset(product_rev, ' ', 4);
    memcpy(product_rev, "1.0", 3);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun)
{
    (void)lun;
    return s_ready;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count, uint16_t *block_size)
{
    (void)lun;
    *block_count = MSC_TOTAL_SECTORS;
    *block_size  = MSC_BLOCK_SIZE;
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16],
                        void *buffer, uint16_t bufsize)
{
    (void)lun; (void)scsi_cmd; (void)buffer; (void)bufsize;
    return -1;
}
