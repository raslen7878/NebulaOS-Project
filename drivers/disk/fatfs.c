/*
 *  NebulaOS FAT32 driver, v2.
 *  See include/fatfs.h. Single-threaded, no heap, two sector caches.
 */

#include "../../include/fatfs.h"
#include "../../include/disk/ata.h"
#include "../../include/string.h"
#include "../../include/fs_fat32.h"

#define EOC        0x0FFFFFF8u
#define FAT_LAST   0x0FFFFFFFu
#define ATTR_RO    0x01
#define ATTR_VOL   0x08
#define ATTR_DIR   0x10
#define ATTR_ARC   0x20
#define ATTR_LFN   0x0F

typedef struct {
    uint8_t  jump[3]; uint8_t oem[8];
    uint16_t bytes_per_sector; uint8_t sectors_per_cluster;
    uint16_t reserved_sectors; uint8_t fat_count;
    uint16_t root_entries; uint16_t total16; uint8_t media;
    uint16_t fat16; uint16_t spt; uint16_t heads; uint32_t hidden;
    uint32_t total32; uint32_t fat_size; uint16_t ext_flags; uint16_t version;
    uint32_t root_cluster; uint16_t fsinfo; uint16_t backup_boot;
    uint8_t  reserved[12]; uint8_t drive; uint8_t nt; uint8_t sig;
    uint32_t volid; uint8_t label[11]; uint8_t type[8];
} __attribute__((packed)) bpb_t;

static int      g_ok;
static uint32_t g_vol;              /* first sector of the volume */
static uint32_t g_spc, g_fat_start, g_fat_size, g_fat_count;
static uint32_t g_data_start, g_root, g_max_cluster;
static uint32_t g_hint = 2;

/* write-through caches */
static uint8_t  g_fat[512];  static uint32_t g_fat_lba = 0xFFFFFFFFu;
static int      g_fat_dirty;      /* g_fat changed, not on disk yet */
static int fat_sync(void);
#define CACHE_SLOTS 1024u      /* 512 KB of directory/metadata sectors */
static uint8_t  g_cache[CACHE_SLOTS][512];
static uint32_t g_tag[CACHE_SLOTS];
static uint8_t *g_buf = g_cache[0];       /* the sector buf_load() last gave */
static uint32_t g_buf_lba = 0xFFFFFFFFu;
static const uint8_t g_zero[512];

/* ---------- sectors ---------- */
/* No disk? A small FAT32 lives in memory instead, same code path. */
#define RAM_SECTORS 8192u
static uint8_t  g_ram[RAM_SECTORS * 512u];
static int      g_use_ram;
static uint32_t g_total;            /* sectors in the volume (read-ahead limit) */

static int raw_read(uint32_t lba, uint8_t *b)
{
    if (g_use_ram) {
        if (lba >= RAM_SECTORS)
            return -1;
        memcpy(b, g_ram + lba * 512u, 512);
        return 0;
    }
    return ata_read_sector(0, g_vol + lba, b);
}
static int raw_write(uint32_t lba, const uint8_t *b)
{
    if (g_use_ram) {
        if (lba >= RAM_SECTORS)
            return -1;
        memcpy(g_ram + lba * 512u, b, 512);
        return 0;
    }
    if (!fat32_is_writable())
        return -1;
    return ata_write_sector(0, g_vol + lba, b);
}
/* many sectors in one disk command (at most 128) */
static int raw_read_n(uint32_t lba, uint32_t n, uint8_t *b)
{
    if (g_use_ram) {
        if (lba + n > RAM_SECTORS)
            return -1;
        memcpy(b, g_ram + lba * 512u, n * 512u);
        return 0;
    }
    return ata_read_sectors(0, g_vol + lba, n, b);
}
static int raw_write_n(uint32_t lba, uint32_t n, const uint8_t *b)
{
    if (g_use_ram) {
        if (lba + n > RAM_SECTORS)
            return -1;
        memcpy(g_ram + lba * 512u, b, n * 512u);
        return 0;
    }
    if (!fat32_is_writable())
        return -1;
    return ata_write_sectors(0, g_vol + lba, n, b);
}

#define RA_SECS 8u              /* read-ahead window: 4 KB, aligned */
static uint8_t g_ra[RA_SECS * 512u];

static int buf_load(uint32_t lba)
{
    uint32_t slot = lba % CACHE_SLOTS;
    uint8_t *prev = g_buf;
    g_buf = g_cache[slot];
    g_buf_lba = lba;
    if (g_tag[slot] == lba)
        return 0;
    g_tag[slot] = 0xFFFFFFFFu;
    {
        uint32_t base = lba & ~(RA_SECS - 1u), n = RA_SECS, k;
        if (base + n > g_total)
            n = g_total > base ? g_total - base : 0u;
        if (n > 1u && lba - base < n && raw_read_n(base, n, g_ra) == 0) {
            for (k = 0; k < n; ++k) {
                uint32_t l = base + k, sl = l % CACHE_SLOTS;
                if (l != lba && (g_tag[sl] == l || g_cache[sl] == prev))
                    continue;       /* cached already, or still in use */
                memcpy(g_cache[sl], g_ra + k * 512u, 512);
                g_tag[sl] = l;
            }
            return 0;
        }
    }
    if (raw_read(lba, g_buf) < 0) {
        g_buf_lba = 0xFFFFFFFFu;
        return -1;
    }
    g_tag[slot] = lba;
    return 0;
}
static int buf_store(void)
{
    if (fat_sync() < 0)         /* allocations reach the disk before entries */
        return -1;
    return raw_write(g_buf_lba, g_buf);
}
/* write a whole sector without going stale in the cache */
static int sec_write(uint32_t lba, const uint8_t *b)
{
    uint32_t slot = lba % CACHE_SLOTS;
    if (g_tag[slot] == lba)
        memcpy(g_cache[slot], b, 512);
    return raw_write(lba, b);
}
/* whole sector for the caller: from the cache when it is there */
static int sec_read(uint32_t lba, uint8_t *dst)
{
    uint32_t slot = lba % CACHE_SLOTS;
    if (g_tag[slot] == lba) {
        memcpy(dst, g_cache[slot], 512);
        return 0;
    }
    return raw_read(lba, dst);
}

/* ---------- FAT ---------- */
static uint32_t cl_lba(uint32_t c)
{
    return g_data_start + (c - 2u) * g_spc;
}

static int fat_load(uint32_t lba)
{
    if (g_fat_lba == lba)
        return 0;
    if (fat_sync() < 0)
        return -1;
    g_fat_lba = 0xFFFFFFFFu;
    if (raw_read(lba, g_fat) < 0)
        return -1;
    g_fat_lba = lba;
    return 0;
}

/* write the changed FAT sector to every FAT copy (fat_set only marks it) */
static int fat_sync(void)
{
    uint32_t i;
    if (!g_fat_dirty)
        return 0;
    g_fat_dirty = 0;
    for (i = 0; i < g_fat_count; ++i)
        if (raw_write(g_fat_lba + i * g_fat_size, g_fat) < 0)
            return -1;
    return 0;
}

static uint32_t fat_get(uint32_t c)
{
    uint32_t v;
    if (c < 2 || c > g_max_cluster)
        return FAT_LAST;
    if (fat_load(g_fat_start + c / 128u) < 0)
        return FAT_LAST;
    memcpy(&v, g_fat + (c % 128u) * 4u, 4);
    return v & 0x0FFFFFFFu;
}

static int fat_set(uint32_t c, uint32_t value)
{
    uint32_t v;
    if (c < 2 || c > g_max_cluster || fat_load(g_fat_start + c / 128u) < 0)
        return -1;
    memcpy(&v, g_fat + (c % 128u) * 4u, 4);
    v = (v & 0xF0000000u) | (value & 0x0FFFFFFFu);
    memcpy(g_fat + (c % 128u) * 4u, &v, 4);
    g_fat_dirty = 1;
    return 0;
}

static int is_eoc(uint32_t v)
{
    return v >= EOC || v < 2;
}

/* take a free cluster, mark it end-of-chain, link it after `prev` */
static uint32_t cl_alloc(uint32_t prev)
{
    uint32_t n = g_max_cluster - 1u, c = g_hint, i;
    if (c < 2 || c > g_max_cluster)
        c = 2;
    for (i = 0; i < n; ++i, ++c) {
        if (c > g_max_cluster)
            c = 2;
        if (fat_get(c) == 0) {
            if (fat_set(c, FAT_LAST) < 0)
                return 0;
            if (prev >= 2 && fat_set(prev, c) < 0) {
                fat_set(c, 0);
                return 0;
            }
            g_hint = c + 1u;
            return c;
        }
    }
    return 0;
}

static void chain_free(uint32_t c)
{
    uint32_t guard = g_max_cluster;
    while (!is_eoc(c) && guard--) {
        uint32_t next = fat_get(c);
        fat_set(c, 0);
        if (c < g_hint)
            g_hint = c;
        c = next;
    }
}

static int cl_zero(uint32_t c)
{
    uint32_t i;
    for (i = 0; i < g_spc; ++i)
        if (sec_write(cl_lba(c) + i, g_zero) < 0)
            return -1;
    return 0;
}

/* ---------- init ---------- */
int fatfs_ready(void) { return g_ok; }

int fatfs_init(void)
{
    uint8_t raw[512];
    bpb_t b;
    uint32_t total;

    uint32_t t;
    g_ok = 0; g_use_ram = 0; g_vol = 0; g_fat_lba = g_buf_lba = 0xFFFFFFFFu;
    g_fat_dirty = 0;
    g_hint = 2;
    for (t = 0; t < CACHE_SLOTS; ++t)
        g_tag[t] = 0xFFFFFFFFu;
    /* the same volume fat32_init() chose, never "the first FAT32 partition" */
    g_vol = fat32_volume_start();
    if (ata_read_sector(0, g_vol, raw) < 0)
        return FATFS_EIO;
    memcpy(&b, raw, sizeof(b));
    if (b.bytes_per_sector != 512 || !b.sectors_per_cluster ||
        b.sectors_per_cluster > 128 || !b.fat_count || b.fat_count > 2 ||
        !b.fat_size || !b.total32 || b.reserved_sectors >= b.total32 ||
        !(b.type[3] == '3' || b.type[4] == '3'))
        return FATFS_EINVAL;
    g_total = b.total32;
    g_spc = b.sectors_per_cluster;
    g_fat_start = b.reserved_sectors;
    g_fat_size = b.fat_size;
    g_fat_count = b.fat_count;
    g_data_start = g_fat_start + g_fat_size * g_fat_count;
    if (g_data_start >= b.total32)
        return FATFS_EINVAL;
    total = (b.total32 - g_data_start) / g_spc;
    g_max_cluster = total + 1u;
    if (g_max_cluster > 0x0FFFFFF0u)
        g_max_cluster = 0x0FFFFFF0u;
    if (g_max_cluster > g_fat_size * 128u - 1u)
        g_max_cluster = g_fat_size * 128u - 1u;
    g_root = b.root_cluster;
    if (g_root < 2 || g_root > g_max_cluster)
        return FATFS_EINVAL;
    g_ok = 1;

    /* the free-cluster count in FSInfo would go stale: mark it "unknown" */
    if (b.fsinfo && b.fsinfo < g_fat_start &&
        raw_read(b.fsinfo, raw) == 0) {
        uint32_t lead, free_count;
        memcpy(&lead, raw, 4);
        memcpy(&free_count, raw + 488, 4);
        if (lead == 0x41615252u && free_count != 0xFFFFFFFFu) {
            memset(raw + 488, 0xFF, 4);
            raw_write(b.fsinfo, raw);
        }
    }
    return FATFS_OK;
}

int fatfs_on_ram(void) { return g_use_ram; }

/* build an empty FAT32 in memory (spc 1, one FAT) */
int fatfs_init_ram(void)
{
    uint32_t t, clusters, v;
    g_total = RAM_SECTORS;
    g_ok = 0; g_use_ram = 1; g_vol = 0; g_fat_lba = g_buf_lba = 0xFFFFFFFFu;
    g_fat_dirty = 0;
    g_hint = 2;
    for (t = 0; t < CACHE_SLOTS; ++t)
        g_tag[t] = 0xFFFFFFFFu;
    memset(g_ram, 0, sizeof(g_ram));
    g_spc = 1; g_fat_start = 32; g_fat_count = 1;
    g_fat_size = ((RAM_SECTORS - 32u) / 128u) + 2u;
    g_data_start = g_fat_start + g_fat_size;
    clusters = RAM_SECTORS - g_data_start;
    g_max_cluster = clusters + 1u;
    g_root = 2;
    v = 0x0FFFFFF8u; memcpy(g_ram + g_fat_start * 512u, &v, 4);
    v = 0x0FFFFFFFu; memcpy(g_ram + g_fat_start * 512u + 4, &v, 4);
    memcpy(g_ram + g_fat_start * 512u + 8, &v, 4);      /* root = end of chain */
    g_ok = 1;
    return FATFS_OK;
}

/* ---------- directory iteration ---------- */
typedef struct {
    uint32_t cluster;       /* current cluster, 0 when the chain ended */
    uint32_t last;          /* last cluster seen */
    uint32_t sec, ent;
    uint32_t lba;           /* sector of the entry just returned */
    uint32_t off;           /* byte offset of it */
} diter_t;

static void it_open(diter_t *it, uint32_t cluster)
{
    it->cluster = cluster; it->last = cluster;
    it->sec = 0; it->ent = 0; it->lba = 0; it->off = 0;
}

/* 1 = entry copied to r, 0 = end of the chain, <0 = io error */
static int it_next(diter_t *it, uint8_t *r)
{
    if (!it->cluster)
        return 0;
    it->lba = cl_lba(it->cluster) + it->sec;
    it->off = it->ent * 32u;
    if (buf_load(it->lba) < 0)
        return -1;
    memcpy(r, g_buf + it->off, 32);
    if (++it->ent == 16) {
        it->ent = 0;
        if (++it->sec == g_spc) {
            uint32_t next = fat_get(it->cluster);
            it->sec = 0;
            it->cluster = is_eoc(next) ? 0 : next;
            if (it->cluster)
                it->last = it->cluster;
        }
    }
    return 1;
}

typedef struct {
    char     name[FATFS_NAME_MAX + 1];
    uint8_t  attr;
    uint32_t cluster, size;
    uint32_t lba[22];
    uint16_t off[22];
    int      n;             /* entries used (LFN + short), short one is last */
} ent_t;

static uint8_t short_sum(const uint8_t *n11)
{
    uint8_t s = 0;
    int i;
    for (i = 0; i < 11; ++i)
        s = (uint8_t)(((s & 1) ? 0x80 : 0) + (s >> 1) + n11[i]);
    return s;
}

static void copy_name(char *dst, const char *src)
{
    int i = 0;
    while (src[i] && i < FATFS_NAME_MAX) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

static int prefix_of(const char *prefix, const char *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; ++i)
        if (prefix[i] != s[i])
            return 0;
    return 1;
}

static int in_set(const char *set, char c)
{
    while (*set)
        if (*set++ == c)
            return 1;
    return 0;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int name_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (lower(*a) != lower(*b))
            return 0;
        ++a; ++b;
    }
    return *a == *b;
}

/* next real file or folder; 1 found, 0 end, <0 error */
static int scan_next(diter_t *it, ent_t *e, uint8_t *raw_out)
{
    uint8_t r[32], csum = 0;
    char lfn[FATFS_NAME_MAX + 1];
    int have = 0, n = 0;

    for (;;) {
        int rc = it_next(it, r);
        if (rc <= 0)
            return rc;
        if (r[0] == 0x00)
            return 0;
        if (r[0] == 0xE5) {
            have = 0; n = 0;
            continue;
        }
        if (r[11] == ATTR_LFN) {
            int seq = r[0] & 0x3F, k, base;
            if (r[0] & 0x40) {
                have = 1; n = 0; csum = r[13];
                memset(lfn, 0, sizeof(lfn));
            }
            if (!have || r[13] != csum || seq < 1 || seq > 20) {
                have = 0; n = 0;
                continue;
            }
            base = (seq - 1) * 13;
            for (k = 0; k < 13; ++k) {
                static const uint8_t pos[13] =
                    {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
                uint16_t ch = (uint16_t)(r[pos[k]] | (r[pos[k] + 1] << 8));
                if (base + k >= FATFS_NAME_MAX)
                    break;
                if (ch == 0xFFFF)
                    continue;
                lfn[base + k] = ch == 0 ? 0 : (ch < 0x80 ? (char)ch : '?');
            }
            if (n < 21) {
                e->lba[n] = it->lba;
                e->off[n] = (uint16_t)it->off;
                ++n;
            }
            continue;
        }
        if (r[11] & ATTR_VOL) {
            have = 0; n = 0;
            continue;
        }
        if (r[0] == '.' && (r[1] == ' ' || (r[1] == '.' && r[2] == ' '))) {
            have = 0; n = 0;
            continue;
        }
        /* a short entry */
        if (have && short_sum(r) == csum && lfn[0]) {
            copy_name(e->name, lfn);
        } else {
            int i, o = 0;
            n = 0;
            for (i = 0; i < 8 && r[i] != ' '; ++i) {
                char c = (char)r[i];
                if (i == 0 && r[0] == 0x05)
                    c = (char)0xE5;
                e->name[o++] = (r[12] & 0x08) ? lower(c) : c;
            }
            if (r[8] != ' ') {
                e->name[o++] = '.';
                for (i = 8; i < 11 && r[i] != ' '; ++i)
                    e->name[o++] = (r[12] & 0x10) ? lower((char)r[i])
                                                  : (char)r[i];
            }
            e->name[o] = 0;
        }
        e->lba[n] = it->lba;
        e->off[n] = (uint16_t)it->off;
        e->n = n + 1;
        e->attr = r[11];
        e->cluster = (uint32_t)(r[26] | (r[27] << 8)) |
                     ((uint32_t)(r[20] | (r[21] << 8)) << 16);
        e->size = (uint32_t)r[28] | ((uint32_t)r[29] << 8) |
                  ((uint32_t)r[30] << 16) | ((uint32_t)r[31] << 24);
        if (raw_out)
            memcpy(raw_out, r, 32);
        return 1;
    }
}

static int dir_find(uint32_t dir, const char *name, ent_t *e)
{
    diter_t it;
    int rc;
    it_open(&it, dir);
    while ((rc = scan_next(&it, e, 0)) > 0)
        if (name_eq(e->name, name))
            return 0;
    return rc < 0 ? FATFS_EIO : FATFS_ENOENT;
}

/* ".." of a folder (0 in the entry means the root) */
static uint32_t dir_parent(uint32_t dir)
{
    uint8_t *p;
    uint32_t c;
    if (dir == g_root || buf_load(cl_lba(dir)) < 0)
        return g_root;
    p = g_buf + 32 + 26;
    c = (uint32_t)(p[0] | (p[1] << 8)) |
        ((uint32_t)(g_buf[32 + 20] | (g_buf[32 + 21] << 8)) << 16);
    return c < 2 ? g_root : c;
}

/* ---------- paths ---------- */
typedef struct {
    uint32_t cluster;           /* the target (root: g_root) */
    uint8_t  attr, is_root;
    uint32_t size;
    ent_t    ent;               /* valid unless is_root */
} node_t;

static int path_next(const char **p, char *comp)
{
    int n = 0;
    while (**p == '/')
        ++*p;
    if (!**p)
        return 0;
    while (**p && **p != '/') {
        if (n >= FATFS_NAME_MAX)
            return -1;
        comp[n++] = *(*p)++;
    }
    comp[n] = 0;
    return 1;
}

/* walk `path`; stop_before_last: resolve only the parent folder */
static int walk(const char *path, int stop_before_last, node_t *out,
                char *leaf)
{
    char comp[FATFS_NAME_MAX + 1], next[FATFS_NAME_MAX + 1];
    uint32_t dir = g_root;
    const char *p = path;
    int rc, more;

    if (!g_ok || !path)
        return FATFS_EIO;
    memset(out, 0, sizeof(*out));
    out->is_root = 1; out->cluster = g_root; out->attr = ATTR_DIR;
    rc = path_next(&p, comp);
    if (rc < 0)
        return FATFS_EINVAL;
    while (rc > 0) {
        more = path_next(&p, next);
        if (more < 0)
            return FATFS_EINVAL;
        if (stop_before_last && more == 0) {
            if (leaf) {
                copy_name(leaf, comp);
            }
            return FATFS_OK;
        }
        if (strcmp(comp, ".") == 0) {
            /* stay */
        } else if (strcmp(comp, "..") == 0) {
            dir = dir_parent(dir);
            out->cluster = dir; out->is_root = (dir == g_root);
            out->attr = ATTR_DIR; out->size = 0;
        } else {
            if (!(out->attr & ATTR_DIR))
                return FATFS_ENOTDIR;
            rc = dir_find(dir, comp, &out->ent);
            if (rc < 0)
                return rc;
            out->is_root = 0;
            out->attr = out->ent.attr;
            out->size = out->ent.size;
            out->cluster = out->ent.cluster;
            if (out->attr & ATTR_DIR) {
                if (out->cluster < 2)
                    return FATFS_EIO;
                dir = out->cluster;
            }
        }
        strcpy(comp, next);
        rc = more;
    }
    if (stop_before_last)
        return FATFS_EINVAL;            /* no leaf name */
    return FATFS_OK;
}

/* ---------- directory entries: write / create / delete ---------- */
static int entry_patch(uint32_t lba, uint32_t off, const uint8_t *r32)
{
    if (buf_load(lba) < 0)
        return -1;
    memcpy(g_buf + off, r32, 32);
    return buf_store();
}

static int name_ok(const char *n)
{
    size_t len = strlen(n);
    size_t i;
    if (len == 0 || len > FATFS_NAME_MAX || strcmp(n, ".") == 0 ||
        strcmp(n, "..") == 0 || n[len - 1] == ' ' || n[len - 1] == '.')
        return 0;
    for (i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)n[i];
        if (c < 0x20 || c == '\\' || c == '/' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            return 0;
    }
    return 1;
}

static int sfn_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           in_set("$%'-_@~`!(){}^#&", c);
}

/* returns 1 when the name needs long-name entries */
static int make_short(const char *name, uint8_t *s11, uint32_t tail)
{
    size_t len = strlen(name), i, dot = len, b = 0, x = 0;
    int lfn = 0;

    memset(s11, ' ', 11);
    for (i = 0; i < len; ++i)
        if (name[i] == '.')
            dot = i;
    /* exactly an 8.3 name in capitals: store it as it is */
    {
        size_t base = dot == len ? len : dot, ext = dot == len ? 0 : len - dot - 1;
        int exact = base >= 1 && base <= 8 && ext <= 3;
        for (i = 0; exact && i < len; ++i)
            if (i != dot && !sfn_char(name[i]))
                exact = 0;
        if (exact)
            for (i = 0; i < len; ++i)
                if (name[i] == '.' && i != dot)
                    exact = 0;
        if (exact && !tail) {
            for (i = 0; i < base; ++i)
                s11[i] = (uint8_t)name[i];
            for (i = 0; i < ext; ++i)
                s11[8 + i] = (uint8_t)name[dot + 1 + i];
            return 0;
        }
    }
    lfn = 1;
    for (i = 0; i < dot && b < 6; ++i) {
        char c = name[i];
        if (c == ' ' || c == '.')
            continue;
        if (c >= 'a' && c <= 'z')
            c -= 32;
        s11[b++] = (uint8_t)(sfn_char(c) ? c : '_');
    }
    if (b == 0)
        s11[b++] = 'F';
    if (dot < len)
        for (i = dot + 1; i < len && x < 3; ++i) {
            char c = name[i];
            if (c == ' ')
                continue;
            if (c >= 'a' && c <= 'z')
                c -= 32;
            s11[8 + x++] = (uint8_t)(sfn_char(c) ? c : '_');
        }
    if (!tail)
        tail = 1;
    {   /* "~N" tail, N grows until the short name is unique */
        char digits[12];
        int nd = 0, k;
        uint32_t t = tail;
        while (t) { digits[nd++] = (char)('0' + t % 10); t /= 10; }
        if (b > (size_t)(7 - nd))
            b = (size_t)(7 - nd);
        s11[b++] = '~';
        for (k = nd - 1; k >= 0; --k)
            s11[b++] = (uint8_t)digits[k];
    }
    return lfn;
}

/* smallest unused "~N" for this basis, found in one pass over the folder */
static uint32_t pick_tail(uint32_t dir, const uint8_t *s11, size_t blen)
{
    static uint8_t used[512];
    uint32_t maxseen = 0, t;
    diter_t it;
    uint8_t r[32];

    memset(used, 0, sizeof(used));
    it_open(&it, dir);
    while (it_next(&it, r) > 0) {
        int i, j, nd = 0;
        uint32_t v = 0;
        size_t want;
        if (r[0] == 0x00)
            break;
        if (r[0] == 0xE5 || r[11] == ATTR_LFN || memcmp(r + 8, s11 + 8, 3))
            continue;
        for (i = 0; i < 8 && r[i] != '~' && r[i] != ' '; ++i)
            ;
        if (i == 0 || i >= 8 || r[i] != '~')
            continue;
        for (j = i + 1; j < 8 && r[j] >= '0' && r[j] <= '9'; ++j) {
            v = v * 10u + (uint32_t)(r[j] - '0');
            ++nd;
        }
        if (!nd || (j < 8 && r[j] != ' '))
            continue;
        want = blen < (size_t)(7 - nd) ? blen : (size_t)(7 - nd);
        if ((size_t)i != want || memcmp(r, s11, (size_t)i))
            continue;
        if (v < 4096u)
            used[v >> 3] |= (uint8_t)(1u << (v & 7u));
        if (v > maxseen)
            maxseen = v;
    }
    for (t = 1; t < 4096u; ++t)
        if (!(used[t >> 3] & (1u << (t & 7u))))
            return t;
    return maxseen + 1u;
}

static int short_taken(uint32_t dir, const uint8_t *s11)
{
    diter_t it;
    uint8_t r[32];
    int rc;
    it_open(&it, dir);
    while ((rc = it_next(&it, r)) > 0) {
        if (r[0] == 0x00)
            return 0;
        if (r[0] != 0xE5 && r[11] != ATTR_LFN && memcmp(r, s11, 11) == 0)
            return 1;
    }
    return 0;
}

#define FAT_DATE ((uint16_t)(((2026 - 1980) << 9) | (1 << 5) | 1))

static void make_entry(uint8_t *r, const uint8_t *s11, uint8_t attr,
                       uint32_t cluster, uint32_t size)
{
    memset(r, 0, 32);
    memcpy(r, s11, 11);
    r[11] = attr;
    r[16] = (uint8_t)FAT_DATE; r[17] = (uint8_t)(FAT_DATE >> 8);   /* created */
    r[18] = (uint8_t)FAT_DATE; r[19] = (uint8_t)(FAT_DATE >> 8);   /* accessed */
    r[24] = (uint8_t)FAT_DATE; r[25] = (uint8_t)(FAT_DATE >> 8);   /* written */
    r[20] = (uint8_t)(cluster >> 16); r[21] = (uint8_t)(cluster >> 24);
    r[26] = (uint8_t)cluster;         r[27] = (uint8_t)(cluster >> 8);
    r[28] = (uint8_t)size;            r[29] = (uint8_t)(size >> 8);
    r[30] = (uint8_t)(size >> 16);    r[31] = (uint8_t)(size >> 24);
}

/* add an entry to `dir`; returns where the short entry went */
static int dir_add(uint32_t dir, const char *name, uint8_t attr,
                   uint32_t cluster, uint32_t size, uint32_t *lba_out,
                   uint32_t *off_out, int check_dup)
{
    uint8_t s11[11], r[32];
    uint32_t slot_lba[22], slot_off[22], tail = 0, len = (uint32_t)strlen(name);
    int lfn_n, need, have = 0, lfn, i, k, rc;
    diter_t it;
    ent_t *tmp = 0;
    (void)tmp;

    if (!name_ok(name))
        return FATFS_EINVAL;
    if (check_dup) {
        ent_t e;
        rc = dir_find(dir, name, &e);
        if (rc == 0)
            return FATFS_EEXIST;
        if (rc != FATFS_ENOENT)
            return rc;
    }
    lfn = make_short(name, s11, 1);
    if (lfn) {
        size_t blen = 0;
        while (blen < 8 && s11[blen] != '~')
            ++blen;
        tail = pick_tail(dir, s11, blen);
        if (tail > 999999u)
            return FATFS_ENOSPC;
        make_short(name, s11, tail);
    } else if (short_taken(dir, s11)) {
        return FATFS_EEXIST;
    }
    lfn_n = lfn ? (int)((len + 12u) / 13u) : 0;
    need = lfn_n + 1;

    /* find `need` free slots in a row (an end marker frees everything after) */
    it_open(&it, dir);
    for (;;) {
        int end = 0;
        rc = it_next(&it, r);
        if (rc < 0)
            return FATFS_EIO;
        if (rc == 0)
            break;
        if (r[0] == 0x00 || r[0] == 0xE5) {
            slot_lba[have] = it.lba; slot_off[have] = it.off;
            if (++have == need)
                goto place;
            end = r[0] == 0x00;
            if (end) {
                /* everything up to the end of the chain is free */
                for (;;) {
                    rc = it_next(&it, r);
                    if (rc < 0)
                        return FATFS_EIO;
                    if (rc == 0)
                        break;
                    slot_lba[have] = it.lba; slot_off[have] = it.off;
                    if (++have == need)
                        goto place;
                }
                break;
            }
        } else {
            have = 0;
        }
    }
    /* out of room: grow the folder by one zeroed cluster at a time */
    while (have < need) {
        uint32_t c = cl_alloc(it.last);
        uint32_t base;
        if (!c)
            return FATFS_ENOSPC;
        if (cl_zero(c) < 0)
            return FATFS_EIO;
        base = cl_lba(c);
        for (i = 0; i < (int)g_spc * 16 && have < need; ++i) {
            slot_lba[have] = base + (uint32_t)i / 16u;
            slot_off[have] = ((uint32_t)i % 16u) * 32u;
            ++have;
        }
        it.last = c;
    }
place:
    for (i = 0; i < lfn_n; ++i) {
        int seq = lfn_n - i;
        static const uint8_t pos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
        memset(r, 0, 32);
        r[0] = (uint8_t)(seq | (i == 0 ? 0x40 : 0));
        r[11] = ATTR_LFN;
        r[13] = short_sum(s11);
        for (k = 0; k < 13; ++k) {
            uint32_t idx = (uint32_t)(seq - 1) * 13u + (uint32_t)k;
            uint16_t ch = idx < len ? (uint8_t)name[idx]
                                    : (idx == len ? 0 : 0xFFFF);
            r[pos[k]] = (uint8_t)ch;
            r[pos[k] + 1] = (uint8_t)(ch >> 8);
        }
        if (entry_patch(slot_lba[i], slot_off[i], r) < 0)
            return FATFS_EIO;
    }
    make_entry(r, s11, attr, cluster, size);
    if (entry_patch(slot_lba[lfn_n], slot_off[lfn_n], r) < 0)
        return FATFS_EIO;
    if (lba_out) *lba_out = slot_lba[lfn_n];
    if (off_out) *off_out = slot_off[lfn_n];
    return FATFS_OK;
}

static int ent_delete(const ent_t *e)
{
    int i;
    for (i = 0; i < e->n; ++i) {
        if (buf_load(e->lba[i]) < 0)
            return FATFS_EIO;
        g_buf[e->off[i]] = 0xE5;
        if (buf_store() < 0)
            return FATFS_EIO;
    }
    return FATFS_OK;
}

static int ent_update(uint32_t lba, uint32_t off, uint32_t cluster,
                      uint32_t size)
{
    uint8_t *r;
    if (!lba)
        return FATFS_OK;
    if (buf_load(lba) < 0)
        return FATFS_EIO;
    r = g_buf + off;
    r[20] = (uint8_t)(cluster >> 16); r[21] = (uint8_t)(cluster >> 24);
    r[26] = (uint8_t)cluster;         r[27] = (uint8_t)(cluster >> 8);
    r[28] = (uint8_t)size;            r[29] = (uint8_t)(size >> 8);
    r[30] = (uint8_t)(size >> 16);    r[31] = (uint8_t)(size >> 24);
    return buf_store() < 0 ? FATFS_EIO : FATFS_OK;
}

/* ---------- public: stat / list ---------- */
static void fill_info(const node_t *n, fatfs_info_t *info)
{
    info->is_dir = (n->attr & ATTR_DIR) != 0;
    info->attr = n->attr;
    info->size = info->is_dir ? 0 : n->size;
    info->cluster = n->cluster;
}

int fatfs_stat(const char *path, fatfs_info_t *info)
{
    node_t n;
    int rc = walk(path, 0, &n, 0);
    if (rc < 0)
        return rc;
    fill_info(&n, info);
    return FATFS_OK;
}

int fatfs_foreach(const char *path, fatfs_dir_cb cb, void *ctx)
{
    node_t n;
    diter_t it;
    ent_t e;
    int rc, count = 0;

    rc = walk(path, 0, &n, 0);
    if (rc < 0)
        return rc;
    if (!(n.attr & ATTR_DIR))
        return FATFS_ENOTDIR;
    it_open(&it, n.cluster);
    while ((rc = scan_next(&it, &e, 0)) > 0) {
        fatfs_info_t info;
        info.is_dir = (e.attr & ATTR_DIR) != 0;
        info.attr = e.attr;
        info.size = info.is_dir ? 0 : e.size;
        info.cluster = e.cluster;
        ++count;
        if (cb(e.name, &info, ctx))
            break;
    }
    return rc < 0 ? rc : count;
}

/* ---------- files ---------- */
static void file_from_node(const node_t *n, fatfs_file_t *f)
{
    f->start = n->cluster;
    f->size = n->size;
    f->dir_lba = n->ent.lba[n->ent.n - 1];
    f->dir_off = n->ent.off[n->ent.n - 1];
    f->c_idx = 0;
    f->c_cur = n->cluster;
}

int fatfs_first_extent(const fatfs_file_t *f, uint32_t *lba, uint32_t *secs)
{
    if (!g_ok || g_use_ram || f->start < 2u || f->start > g_max_cluster ||
        !fat32_is_writable())
        return FATFS_EINVAL;
    *lba = g_vol + cl_lba(f->start);
    *secs = g_spc;
    return FATFS_OK;
}

int fatfs_open(const char *path, fatfs_file_t *f)
{
    node_t n;
    int rc = walk(path, 0, &n, 0);
    if (rc < 0)
        return rc;
    if (n.attr & ATTR_DIR)
        return FATFS_EISDIR;
    file_from_node(&n, f);
    return FATFS_OK;
}

static int fatfs_create_impl(const char *path, fatfs_file_t *f)
{
    node_t parent;
    char leaf[FATFS_NAME_MAX + 1];
    uint32_t lba, off;
    int rc = walk(path, 1, &parent, leaf);
    if (rc < 0)
        return rc;
    if (!(parent.attr & ATTR_DIR))
        return FATFS_ENOTDIR;
    rc = dir_add(parent.cluster, leaf, ATTR_ARC, 0, 0, &lba, &off, 1);
    if (rc < 0)
        return rc;
    f->start = 0; f->size = 0; f->dir_lba = lba; f->dir_off = off;
    f->c_idx = 0; f->c_cur = 0;
    return FATFS_OK;
}

/* cluster holding byte index `idx` (in clusters), 0 when the chain is shorter */
static uint32_t file_cluster(fatfs_file_t *f, uint32_t idx)
{
    uint32_t c, i;
    if (!f->start)
        return 0;
    if (f->c_cur >= 2 && idx >= f->c_idx) {
        c = f->c_cur; i = f->c_idx;
    } else {
        c = f->start; i = 0;
    }
    while (i < idx) {
        c = fat_get(c);
        if (is_eoc(c))
            return 0;
        ++i;
    }
    f->c_idx = i; f->c_cur = c;
    return c;
}

int fatfs_read(fatfs_file_t *f, uint32_t offset, void *vbuf, int count)
{
    uint8_t *buf = (uint8_t *)vbuf;
    uint32_t cb = g_spc * 512u, done = 0;

    if (count <= 0 || offset >= f->size)
        return 0;
    if ((uint32_t)count > f->size - offset)
        count = (int)(f->size - offset);
    while (done < (uint32_t)count) {
        uint32_t pos = offset + done;
        uint32_t c = file_cluster(f, pos / cb);
        uint32_t in = pos % cb, lba, so, chunk;
        if (!c)
            return done ? (int)done : FATFS_EIO;
        lba = cl_lba(c) + in / 512u;
        so = in % 512u;
        chunk = 512u - so;
        if (chunk > (uint32_t)count - done)
            chunk = (uint32_t)count - done;
        if (so == 0 && (uint32_t)count - done >= 1024u) {
            /* aligned bulk: up to 128 sectors, across contiguous clusters,
             * in one disk command (the cache is write-through, so the disk
             * is always current) */
            uint32_t want = ((uint32_t)count - done) / 512u, avail, cur = c;
            uint32_t sv_idx = f->c_idx, sv_cur = f->c_cur, ci = pos / cb, nsec;
            if (want > 128u)
                want = 128u;
            avail = g_spc - in / 512u;
            while (avail < want) {
                uint32_t nc = file_cluster(f, ci + 1u);
                if (nc != cur + 1u)
                    break;
                cur = nc;
                ++ci;
                avail += g_spc;
            }
            f->c_idx = sv_idx;
            f->c_cur = sv_cur;
            nsec = avail < want ? avail : want;
            if (raw_read_n(lba, nsec, buf + done) < 0)
                return FATFS_EIO;
            done += nsec * 512u;
            continue;
        }
        if (chunk == 512u) {
            if (sec_read(lba, buf + done) < 0)
                return FATFS_EIO;
        } else {
            if (buf_load(lba) < 0)
                return FATFS_EIO;
            memcpy(buf + done, g_buf + so, chunk);
        }
        done += chunk;
    }
    return (int)done;
}

static int fatfs_write_impl(fatfs_file_t *f, uint32_t offset, const void *vbuf, int count)
{
    const uint8_t *buf = (const uint8_t *)vbuf;
    uint32_t cb = g_spc * 512u, done = 0, old_start = f->start;

    if (count < 0 || offset > f->size)
        return FATFS_EINVAL;
    if ((uint64_t)offset + (uint32_t)count > 0xFFFFFFFFull)
        return FATFS_ENOSPC;
    while (done < (uint32_t)count) {
        uint32_t pos = offset + done, idx = pos / cb;
        uint32_t c = file_cluster(f, idx);
        uint32_t in = pos % cb, lba, so, chunk;
        if (!c) {
            if (idx == 0) {
                c = cl_alloc(0);
                if (!c) { count = (int)done; break; }
                f->start = c; f->c_idx = 0; f->c_cur = c;
            } else {
                uint32_t prev = file_cluster(f, idx - 1);
                if (!prev)
                    return FATFS_EIO;
                c = cl_alloc(prev);
                if (!c) { count = (int)done; break; }
                f->c_idx = idx; f->c_cur = c;
            }
        }
        lba = cl_lba(c) + in / 512u;
        so = in % 512u;
        chunk = 512u - so;
        if (chunk > (uint32_t)count - done)
            chunk = (uint32_t)count - done;
        if (so == 0 && (uint32_t)count - done >= 1024u) {
            /* aligned bulk write; grows the file by contiguous clusters */
            uint32_t want = ((uint32_t)count - done) / 512u, avail, cur = c;
            uint32_t sv_idx = f->c_idx, sv_cur = f->c_cur, ci = idx, nsec, k;
            if (want > 128u)
                want = 128u;
            avail = g_spc - in / 512u;
            while (avail < want) {
                uint32_t nc = file_cluster(f, ci + 1u);
                if (!nc)
                    nc = cl_alloc(cur);
                if (nc != cur + 1u)
                    break;
                cur = nc;
                ++ci;
                avail += g_spc;
            }
            f->c_idx = sv_idx;
            f->c_cur = sv_cur;
            nsec = avail < want ? avail : want;
            if (raw_write_n(lba, nsec, buf + done) < 0)
                return FATFS_EIO;
            for (k = 0; k < nsec; ++k) {
                uint32_t sl = (lba + k) % CACHE_SLOTS;
                if (g_tag[sl] == lba + k)
                    memcpy(g_cache[sl], buf + done + k * 512u, 512);
            }
            done += nsec * 512u;
            continue;
        }
        if (chunk == 512u) {
            if (sec_write(lba, buf + done) < 0)
                return FATFS_EIO;
        } else {
            if (buf_load(lba) < 0)
                return FATFS_EIO;
            memcpy(g_buf + so, buf + done, chunk);
            if (buf_store() < 0)
                return FATFS_EIO;
        }
        done += chunk;
    }
    if (offset + done > f->size)
        f->size = offset + done;
    if (done || f->start != old_start)
        if (ent_update(f->dir_lba, f->dir_off, f->start, f->size) < 0)
            return FATFS_EIO;
    if (done == 0 && count > 0)
        return FATFS_ENOSPC;
    return (int)done;
}

static int fatfs_truncate_impl(fatfs_file_t *f, uint32_t new_size)
{
    uint32_t cb = g_spc * 512u, keep, rest = 0, last;
    if (new_size > f->size)
        return FATFS_EINVAL;
    if (new_size == f->size)
        return FATFS_OK;
    keep = (new_size + cb - 1u) / cb;
    if (keep == 0) {
        rest = f->start;
        f->start = 0;
    } else {
        last = file_cluster(f, keep - 1u);
        if (!last)
            return FATFS_EIO;
        rest = fat_get(last);
        if (is_eoc(rest))
            rest = 0;
        else if (fat_set(last, FAT_LAST) < 0)
            return FATFS_EIO;
    }
    f->size = new_size;
    f->c_idx = 0; f->c_cur = f->start;
    if (ent_update(f->dir_lba, f->dir_off, f->start, f->size) < 0)
        return FATFS_EIO;
    if (rest)
        chain_free(rest);               /* entry first: a power cut only leaks */
    return FATFS_OK;
}

static int fatfs_put_impl(const char *path, const void *data, int count)
{
    node_t n, parent;
    fatfs_file_t tmp;
    char leaf[FATFS_NAME_MAX + 1];
    int rc, exists;

    if (count < 0)
        return FATFS_EINVAL;
    exists = walk(path, 0, &n, 0);
    if (exists == 0 && (n.attr & ATTR_DIR))
        return FATFS_EISDIR;
    if (exists < 0 && exists != FATFS_ENOENT)
        return exists;
    /* new content goes into a chain of its own, no directory entry yet */
    memset(&tmp, 0, sizeof(tmp));
    if (count) {
        rc = fatfs_write(&tmp, 0, data, count);
        if (rc != count) {
            if (tmp.start)
                chain_free(tmp.start);
            return rc < 0 ? rc : FATFS_ENOSPC;
        }
    }
    if (exists == 0) {
        uint32_t old = n.cluster;
        if (n.attr & ATTR_RO) {
            if (tmp.start) chain_free(tmp.start);
            return FATFS_EINVAL;
        }
        rc = ent_update(n.ent.lba[n.ent.n - 1], n.ent.off[n.ent.n - 1],
                        tmp.start, (uint32_t)count);
        if (rc < 0) {
            if (tmp.start) chain_free(tmp.start);
            return rc;
        }
        if (old >= 2)
            chain_free(old);
        return FATFS_OK;
    }
    rc = walk(path, 1, &parent, leaf);
    if (rc == 0 && !(parent.attr & ATTR_DIR))
        rc = FATFS_ENOTDIR;
    if (rc == 0)
        rc = dir_add(parent.cluster, leaf, ATTR_ARC, tmp.start,
                     (uint32_t)count, 0, 0, 0);
    if (rc < 0 && tmp.start)
        chain_free(tmp.start);
    return rc < 0 ? rc : FATFS_OK;
}

/* ---------- folders ---------- */
static int fatfs_mkdir_impl(const char *path)
{
    node_t parent;
    char leaf[FATFS_NAME_MAX + 1];
    uint8_t r[32], s11[11];
    uint32_t c;
    int rc = walk(path, 1, &parent, leaf);
    if (rc < 0)
        return rc;
    if (!(parent.attr & ATTR_DIR))
        return FATFS_ENOTDIR;
    if (!name_ok(leaf))
        return FATFS_EINVAL;
    {
        ent_t e;
        if (dir_find(parent.cluster, leaf, &e) == 0)
            return FATFS_EEXIST;
    }
    c = cl_alloc(0);
    if (!c)
        return FATFS_ENOSPC;
    if (cl_zero(c) < 0) {
        chain_free(c);
        return FATFS_EIO;
    }
    memset(s11, ' ', 11);
    s11[0] = '.';
    make_entry(r, s11, ATTR_DIR, c, 0);
    if (entry_patch(cl_lba(c), 0, r) < 0) { chain_free(c); return FATFS_EIO; }
    s11[1] = '.';
    make_entry(r, s11, ATTR_DIR, parent.cluster == g_root ? 0 : parent.cluster, 0);
    if (entry_patch(cl_lba(c), 32, r) < 0) { chain_free(c); return FATFS_EIO; }
    rc = dir_add(parent.cluster, leaf, ATTR_DIR, c, 0, 0, 0, 0);
    if (rc < 0)
        chain_free(c);
    return rc < 0 ? rc : FATFS_OK;
}

static int dir_empty(uint32_t dir)
{
    diter_t it;
    ent_t e;
    it_open(&it, dir);
    return scan_next(&it, &e, 0) == 0;
}

static int fatfs_remove_impl(const char *path)
{
    node_t n;
    int rc = walk(path, 0, &n, 0);
    if (rc < 0)
        return rc;
    if (n.is_root)
        return FATFS_EINVAL;
    if ((n.attr & ATTR_DIR) && !dir_empty(n.cluster))
        return FATFS_ENOTEMPTY;
    rc = ent_delete(&n.ent);
    if (rc < 0)
        return rc;
    if (n.cluster >= 2)
        chain_free(n.cluster);
    return FATFS_OK;
}

static int fatfs_rename_impl(const char *from, const char *to)
{
    node_t src, dst_parent, probe;
    char leaf[FATFS_NAME_MAX + 1];
    size_t flen = strlen(from);
    uint8_t attr;
    uint32_t cluster, size;
    int rc = walk(from, 0, &src, 0);

    if (rc < 0)
        return rc;
    if (src.is_root)
        return FATFS_EINVAL;
    /* never move a folder into itself */
    if ((src.attr & ATTR_DIR) && prefix_of(from, to, flen) &&
        (to[flen] == '/' || to[flen] == 0))
        return FATFS_EINVAL;
    rc = walk(to, 1, &dst_parent, leaf);
    if (rc < 0)
        return rc;
    if (!(dst_parent.attr & ATTR_DIR))
        return FATFS_ENOTDIR;
    if (walk(to, 0, &probe, 0) == 0) {
        if (probe.cluster == src.cluster && probe.cluster >= 2)
            return FATFS_OK;            /* same thing */
        return FATFS_EEXIST;
    }
    attr = src.ent.attr; cluster = src.cluster; size = src.ent.size;
    rc = dir_add(dst_parent.cluster, leaf, attr, cluster, size, 0, 0, 0);
    if (rc < 0)
        return rc;
    rc = ent_delete(&src.ent);
    if (rc < 0)
        return rc;
    if ((attr & ATTR_DIR) && cluster >= 2) {
        uint8_t r[32], s11[11];
        memset(s11, ' ', 11);
        s11[0] = s11[1] = '.';
        make_entry(r, s11, ATTR_DIR,
                   dst_parent.cluster == g_root ? 0 : dst_parent.cluster, 0);
        if (entry_patch(cl_lba(cluster), 32, r) < 0)
            return FATFS_EIO;
    }
    return FATFS_OK;
}

int fatfs_set_readonly(const char *path, int readonly)
{
    node_t n;
    int rc = walk(path, 0, &n, 0);
    if (rc < 0)
        return rc;
    if (n.is_root)
        return FATFS_EINVAL;
    if (buf_load(n.ent.lba[n.ent.n - 1]) < 0)
        return FATFS_EIO;
    if (readonly)
        g_buf[n.ent.off[n.ent.n - 1] + 11] |= ATTR_RO;
    else
        g_buf[n.ent.off[n.ent.n - 1] + 11] &= (uint8_t)~ATTR_RO;
    return buf_store() < 0 ? FATFS_EIO : FATFS_OK;
}

/* public API: the FAT is flushed before every call returns */
int fatfs_create(const char *path, fatfs_file_t *f)
{
    int r = fatfs_create_impl(path, f);
    if (fat_sync() < 0 && r >= 0)
        r = FATFS_EIO;
    return r;
}

int fatfs_write(fatfs_file_t *f, uint32_t offset, const void *vbuf, int count)
{
    int r = fatfs_write_impl(f, offset, vbuf, count);
    if (fat_sync() < 0 && r >= 0)
        r = FATFS_EIO;
    return r;
}

int fatfs_truncate(fatfs_file_t *f, uint32_t new_size)
{
    int r = fatfs_truncate_impl(f, new_size);
    if (fat_sync() < 0 && r >= 0)
        r = FATFS_EIO;
    return r;
}

int fatfs_put(const char *path, const void *data, int count)
{
    int r = fatfs_put_impl(path, data, count);
    if (fat_sync() < 0 && r >= 0)
        r = FATFS_EIO;
    return r;
}

int fatfs_mkdir(const char *path)
{
    int r = fatfs_mkdir_impl(path);
    if (fat_sync() < 0 && r >= 0)
        r = FATFS_EIO;
    return r;
}

int fatfs_remove(const char *path)
{
    int r = fatfs_remove_impl(path);
    if (fat_sync() < 0 && r >= 0)
        r = FATFS_EIO;
    return r;
}

int fatfs_rename(const char *from, const char *to)
{
    int r = fatfs_rename_impl(from, to);
    if (fat_sync() < 0 && r >= 0)
        r = FATFS_EIO;
    return r;
}


/* Reads 64 KB of the FAT in one disk command (16384 clusters), past the
 * one-sector FAT cache, so that even a large partition is counted quickly. */
#define SCAN_SECS 128u
uint32_t fatfs_scan_used(uint32_t *next, uint32_t *used)
{
    static uint8_t fat[SCAN_SECS * 512u];
    uint32_t c = *next, sec, n, end, v;

    *next = 0u;
    if (!g_ok || c < 2u || c > g_max_cluster || fat_sync() < 0)
        return 0u;
    sec = c / 128u;
    n = g_max_cluster / 128u - sec + 1u;
    if (n > SCAN_SECS)
        n = SCAN_SECS;
    if (raw_read_n(g_fat_start + sec, n, fat) < 0)
        return 0u;
    end = (sec + n) * 128u;
    for (; c < end && c <= g_max_cluster; ++c) {
        memcpy(&v, fat + (c - sec * 128u) * 4u, 4);
        if (v & 0x0FFFFFFFu)
            ++*used;
    }
    *next = c > g_max_cluster ? 0u : c;
    return g_max_cluster - 1u;
}
