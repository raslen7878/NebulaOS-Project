/* NebulaOS interactive shell: serial and keyboard console. */

#include "../include/shell.h"
#include "../include/vgacon.h"
#include "../include/keyboard.h"
#include "../include/serial.h"
#include "../include/string.h"
#include "../include/fs.h"
#include "../include/user.h"
#include "../include/stdio.h"
#include "../include/network.h"
#include "../include/disk_fs.h"
#include "../include/pit.h"
#include "../include/sched/scheduler_test.h"
#include "../include/desktop.h"

static char g_current_dir[256] = "/";

#define SHELL_DIR_CHUNK 16      /* directory entries per page: small stack */
#define SHELL_RM_DEPTH  16
#define SHELL_CAT_MAX   16384u  /* cat stops after this many bytes */

const char *shell_get_current_dir(void)
{
    return g_current_dir;
}

int shell_set_current_dir(const char *path)
{
    fs_stat_t stat;
    if (!path || path[0] != '/' || strlen(path) >= sizeof(g_current_dir) ||
        fs_stat(path, &stat) < 0 || !(stat.st_mode & S_IFDIR))
        return -1;
    strcpy(g_current_dir, path);
    session_set_current_dir(g_current_dir);
    return 0;
}

/* output capture, implemented in drivers/vgacon.c */
extern void vgacon_capture_begin(char *buf, int size);
extern int vgacon_capture_end(void);

static int shell_read_char(char *ch)
{
    if (kbd_getchar_nonblock(ch)) {
        return 1;
    }
    return serial_getchar_nonblock(ch);
}

static void shell_append(char *destination, int destination_size, const char *source)
{
    int destination_length = strlen(destination);
    int source_index = 0;

    while (source[source_index] && destination_length < destination_size - 1) {
        destination[destination_length++] = source[source_index++];
    }
    destination[destination_length] = '\0';
}

static void shell_path(const char *input, char *output, int output_size)
{
    int length;

    if (!input || !output || output_size <= 0) {
        return;
    }

    if (input[0] == '/') {
        strncpy(output, input, output_size - 1);
        output[output_size - 1] = '\0';
        return;
    }

    strncpy(output, g_current_dir, output_size - 1);
    output[output_size - 1] = '\0';
    length = strlen(output);
    if (length > 1 && output[length - 1] != '/') {
        output[length++] = '/';
        output[length] = '\0';
    }
    strncpy(output + length, input, output_size - length - 1);
    output[output_size - 1] = '\0';
}

static int shell_remove_tree(const char *path, int depth)
{
    fs_stat_t stat;
    fs_dirent_t entries[SHELL_DIR_CHUNK];
    int count;
    int index;
    int more;

    if (fs_stat(path, &stat) < 0) {
        return -1;
    }
    if (!(stat.st_mode & S_IFDIR)) {
        return fs_delete(path);
    }
    if (depth >= SHELL_RM_DEPTH) {
        return -1;
    }

    /* empty the folder page by page; always page 0, the rest shifts up */
    for (;;) {
        more = 0;
        count = fs_readdir_from(path, 0u, entries, SHELL_DIR_CHUNK, &more);
        if (count < 0) {
            return -1;
        }
        if (count == 0) {
            break;
        }
        for (index = 0; index < count; index++) {
            char child[256];
            if (strcmp(entries[index].name, ".") == 0 || strcmp(entries[index].name, "..") == 0) {
                continue;
            }
            if (strcmp(path, "/") == 0) {
                snprintf(child, sizeof(child), "/%s", entries[index].name);
            } else {
                snprintf(child, sizeof(child), "%s/%s", path, entries[index].name);
            }
            if (shell_remove_tree(child, depth + 1) < 0) {
                return -1;      /* stop: a stuck entry would loop forever */
            }
        }
    }
    return fs_delete(path);
}

void shell_prompt(void)
{
    session_t session;
    user_t user;

    vgacon_print("nebula");
    if (session_get_current(&session) == 0 && user_get_info(session.uid, &user) == 0) {
        vgacon_print("(");
        vgacon_print(user.username);
        vgacon_print(")");
    }
    vgacon_print(":");
    vgacon_print(g_current_dir);
    vgacon_print("$ ");
}

int shell_init(void)
{
    session_t session;

    if (session_get_current(&session) == 0) {
        strncpy(g_current_dir, session.current_dir, sizeof(g_current_dir) - 1);
        g_current_dir[sizeof(g_current_dir) - 1] = '\0';
    }
    vgacon_clear();
    vgacon_print("NebulaOS Shell v1.0\n");
    vgacon_print("Type 'help' for available commands\n\n");
    return 0;
}

#define SHELL_ALIAS_MAX    8    /* slots; the loop guard mask below needs <= 32 */
#define SHELL_ALIAS_NAME   16
#define SHELL_ALIAS_VALUE  64

static struct {
    char name[SHELL_ALIAS_NAME];        /* name[0] == 0: slot is free */
    char value[SHELL_ALIAS_VALUE];
} g_alias[SHELL_ALIAS_MAX];

static int shell_alias_find(const char *name)
{
    int i;

    for (i = 0; i < SHELL_ALIAS_MAX; ++i) {
        if (g_alias[i].name[0] && strcmp(g_alias[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* Replace a leading alias by its words, in place in cmd. A slot is used at
 * most once per command (bit mask), so loops end after <= SHELL_ALIAS_MAX
 * steps and `alias ls=ls -l` works. Nothing is changed if the result would
 * not fit in SHELL_MAX_ARGS words. */
static void shell_alias_expand(shell_cmd_t *cmd)
{
    unsigned int used = 0u;
    const char *p;
    int slot, words, i, n;

    for (;;) {
        slot = shell_alias_find(cmd->args[0]);
        if (slot < 0 || (used & (1u << slot))) {
            return;
        }
        words = 0;
        for (p = g_alias[slot].value; *p;) {
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            if (!*p) {
                break;
            }
            words++;
            while (*p && *p != ' ' && *p != '\t') {
                p++;
            }
        }
        if (words == 0 || cmd->argc - 1 + words >= SHELL_MAX_ARGS) {
            return;
        }
        used |= 1u << slot;
        if (words > 1) {
            for (i = cmd->argc - 1; i >= 1; --i) {
                strcpy(cmd->arg_storage[i + words - 1], cmd->arg_storage[i]);
            }
        }
        p = g_alias[slot].value;
        for (i = 0; i < words; ++i) {
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            n = 0;
            while (*p && *p != ' ' && *p != '\t' && n < SHELL_MAX_CMD_LEN - 1) {
                cmd->arg_storage[i][n++] = *p++;
            }
            cmd->arg_storage[i][n] = '\0';
        }
        cmd->argc = cmd->argc - 1 + words;
        for (i = 0; i < cmd->argc; ++i) {
            cmd->args[i] = cmd->arg_storage[i];
        }
        cmd->args[cmd->argc] = 0;
        strncpy(cmd->cmd, cmd->args[0], sizeof(cmd->cmd) - 1);
        cmd->cmd[sizeof(cmd->cmd) - 1] = '\0';
    }
}

int shell_parse(const char *input, shell_cmd_t *cmd)
{
    int input_index = 0;
    int arg_index = 0;
    int char_index;

    if (!input || !cmd) {
        return -1;
    }
    memset(cmd, 0, sizeof(*cmd));

    while (input[input_index] == ' ' || input[input_index] == '\t') {
        input_index++;
    }
    while (input[input_index] && arg_index < SHELL_MAX_ARGS - 1) {
        char_index = 0;
        while (input[input_index] && input[input_index] != ' ' && input[input_index] != '\t' &&
               char_index < SHELL_MAX_CMD_LEN - 1) {
            cmd->arg_storage[arg_index][char_index++] = input[input_index++];
        }
        cmd->arg_storage[arg_index][char_index] = '\0';
        cmd->args[arg_index] = cmd->arg_storage[arg_index];
        arg_index++;
        while (input[input_index] == ' ' || input[input_index] == '\t') {
            input_index++;
        }
    }
    if (arg_index == 0) {
        return -1;
    }
    strncpy(cmd->cmd, cmd->args[0], sizeof(cmd->cmd) - 1);
    cmd->argc = arg_index;
    cmd->args[arg_index] = 0;
    shell_alias_expand(cmd);
    return 0;
}

int cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    vgacon_print("help clear ls cd pwd cat echo mkdir touch write rm cp mv stat ping diskinfo diskls fsinfo uptime usb schedtest\n");
    vgacon_print("redirect output with:  command > file   or   command >> file\n");
    vgacon_print("text: grep [-n] pat f | file f | head [-n N] f | sed s/a/b/[g] f | wc [-l] f\n");
    vgacon_print("      tail [-n N] f\n");
    vgacon_print("      hexdump [-n N] f | uniq [-c] f | diff a b | size|sz f | find d [name]\n");
    vgacon_print("      nl f | alias [name=cmd] | unalias name\n");
    vgacon_print("      strings [-n N] f | cmp a b | basename path\n");
    vgacon_print("whoami id login logout su useradd groupadd groups\n");
    return 0;
}

int cmd_schedtest(int argc, char **argv)
{
    (void)argc;

    if (argc < 2) {
        vgacon_print("Usage: schedtest [start|stop|status]\n");
        return -1;
    }

    if (strcmp(argv[1], "start") == 0) {
        int pid = scheduler_test_start();
        if (pid < 0) {
            vgacon_print("schedtest: failed to start\n");
            return -1;
        }
        vgacon_print("schedtest: started with PID ");
        vgacon_print_int(pid);
        vgacon_print("\n");
        return 0;
    }

    if (strcmp(argv[1], "stop") == 0) {
        if (scheduler_test_stop() < 0) {
            vgacon_print("schedtest: not running\n");
            return -1;
        }
        vgacon_print("schedtest: stopped\n");
        return 0;
    }

    if (strcmp(argv[1], "status") == 0) {
        if (scheduler_test_is_running()) {
            vgacon_print("schedtest: running with ");
            vgacon_print_int((int)scheduler_test_get_ticks());
            vgacon_print(" ticks\n");
        } else {
            vgacon_print("schedtest: not running\n");
        }
        return 0;
    }

    vgacon_print("schedtest: unknown command\n");
    return -1;
}

int cmd_uptime(int argc, char **argv)
{
    uint32_t ticks = pit_get_ticks();
    uint32_t seconds = pit_get_seconds();
    (void)argc;
    (void)argv;

    vgacon_print("uptime: ");
    vgacon_print_int((int)seconds);
    vgacon_print("s (ticks=");
    vgacon_print_int((int)ticks);
    vgacon_print(")\n");
    return 0;
}

int cmd_diskinfo(int argc, char **argv)
{
    char label[32];
    char root[256];
    int length;
    (void)argc;
    (void)argv;

    vgacon_print("Disk filesystem: FAT32\n");
    if (disk_fs_get_volume_label(label, sizeof(label)) == 0) {
        vgacon_print("Volume label: ");
        vgacon_print(label);
        vgacon_print("\n");
    } else {
        vgacon_print("Volume label: unknown\n");
    }

    length = disk_fs_list_root(root, sizeof(root));
    vgacon_print("Root entries: ");
    if (length > 0) {
        vgacon_print(root);
    } else {
        vgacon_print("(empty)");
    }
    vgacon_print("\n");
    return 0;
}

int cmd_diskls(int argc, char **argv)
{
    char root[256];
    int length;
    (void)argc;
    (void)argv;

    length = disk_fs_list_root(root, sizeof(root));
    if (length < 0) {
        vgacon_print("diskls: FAT32 not ready\n");
        return -1;
    }
    vgacon_print(root);
    vgacon_print("\n");
    return 0;
}

static void shell_print_u32(uint32_t value)
{
    char digits[11];
    int index = 10;

    digits[index] = '\0';
    do {
        digits[--index] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    vgacon_print(digits + index);
}

/* where the files really live: the FAT32 disk or the RAM fallback */
static int cmd_fsinfo(int argc, char **argv)
{
    char label[32];
    (void)argc;
    (void)argv;

    vgacon_print("Storage: ");
    vgacon_print(fs_on_disk() ? "FAT32 disk" : "RAM only (lost on reboot)");
    vgacon_print("\nDisk:    ");
    vgacon_print(disk_fs_is_ready() ? "ready" : "not ready");
    if (fs_on_disk()) {
        vgacon_print("\nSaving:  ");
        vgacon_print(fs_disk_save_ok() ? "ok" : "last save failed");
    }
    if (disk_fs_get_volume_label(label, sizeof(label)) == 0) {
        vgacon_print("\nLabel:   ");
        vgacon_print(label);
    }
    vgacon_print("\n");
    return 0;
}

static int cmd_stat(int argc, char **argv)
{
    fs_stat_t st;
    char path[256];
    char mode[5];
    uint32_t type;

    if (argc < 2) {
        vgacon_print("Usage: stat <path>\n");
        return -1;
    }
    shell_path(argv[1], path, sizeof(path));
    if (fs_stat(path, &st) < 0) {
        vgacon_print("stat: not found\n");
        return -1;
    }
    type = st.st_mode & S_IFMT;
    vgacon_print("Path:  ");
    vgacon_print(path);
    vgacon_print("\nType:  ");
    vgacon_print(type == S_IFDIR ? "folder" : type == S_IFLNK ? "link" : "file");
    if (type != S_IFDIR) {
        vgacon_print("\nSize:  ");
        shell_print_u32(st.st_size);
        vgacon_print(" bytes");
    }
    mode[0] = '0';
    mode[1] = (char)('0' + ((st.st_mode >> 6) & 7u));
    mode[2] = (char)('0' + ((st.st_mode >> 3) & 7u));
    mode[3] = (char)('0' + (st.st_mode & 7u));
    mode[4] = '\0';
    vgacon_print("\nMode:  ");
    vgacon_print(mode);
    vgacon_print("\nOwner: ");
    shell_print_u32(st.st_uid);
    vgacon_print(":");
    shell_print_u32(st.st_gid);
    vgacon_print("\n");
    return 0;
}

#define SHELL_LINE_MAX  200      /* longest line the text tools keep */
#define SHELL_WC_MAX    1048576u /* wc scans at most 1 MB */

static char g_line[SHELL_LINE_MAX];

typedef int (*shell_line_fn)(char *line, uint32_t number, void *ctx);

/* plain substring search (no regex); needle length must be >= 1 */
static const char *shell_find(const char *hay, const char *pat, uint32_t plen)
{
    uint32_t i;

    for (; *hay; ++hay) {
        for (i = 0u; i < plen && hay[i] == pat[i]; ++i) {
        }
        if (i == plen) {
            return hay;
        }
    }
    return 0;
}

/* resolve a file argument; folders and missing paths are refused */
static int shell_text_target(const char *name, const char *arg, char *path)
{
    fs_stat_t st;

    shell_path(arg, path, 256);
    if (fs_stat(path, &st) < 0) {
        vgacon_print(name);
        vgacon_print(": not found\n");
        return -1;
    }
    if ((st.st_mode & S_IFMT) == S_IFDIR) {
        vgacon_print(name);
        vgacon_print(": is a folder\n");
        return -1;
    }
    return 0;
}

/* Feed each line to fn until it returns nonzero or `limit` bytes are read.
 * Chunked read, one shared line buffer (longer lines are cut), fd always
 * closed. Returns 0, or -1 if the file cannot be opened. */
static int shell_each_line(const char *path, uint32_t limit, shell_line_fn fn,
                           void *ctx, uint32_t *scanned, int *cut)
{
    char chunk[256];
    uint32_t offset = 0u, number = 0u, used = 0u;
    int fd, length, i, stop = 0;

    *cut = 0;
    fd = fs_open(path);
    if (fd < 0) {
        return -1;
    }
    while (!stop && offset < limit) {
        if (offset && fs_seek(fd, offset) < 0) {
            break;
        }
        length = fs_read(fd, chunk, (int)sizeof(chunk));
        if (length <= 0) {
            break;
        }
        for (i = 0; i < length && !stop; ++i) {
            if (chunk[i] == '\n') {
                g_line[used] = '\0';
                if (used && g_line[used - 1u] == '\r') {
                    g_line[used - 1u] = '\0';
                }
                stop = fn(g_line, ++number, ctx);
                used = 0u;
            } else if (used < SHELL_LINE_MAX - 1u) {
                g_line[used++] = chunk[i];
            }
        }
        offset += (uint32_t)length;
    }
    if (!stop && offset >= limit && fs_seek(fd, offset) == 0 &&
        fs_read(fd, chunk, 1) > 0) {
        *cut = 1;
    }
    if (!stop && !*cut && used) {
        g_line[used] = '\0';
        if (g_line[used - 1u] == '\r') {
            g_line[used - 1u] = '\0';
        }
        (void)fn(g_line, ++number, ctx);
    }
    (void)fs_close(fd);
    *scanned = offset;
    return 0;
}

typedef struct {
    const char *pat;
    uint32_t plen;
    int numbered;
} shell_grep_t;

static int shell_grep_line(char *line, uint32_t number, void *ctx)
{
    shell_grep_t *g = (shell_grep_t *)ctx;

    if (shell_find(line, g->pat, g->plen)) {
        if (g->numbered) {
            shell_print_u32(number);
            vgacon_print(":");
        }
        vgacon_print(line);
        vgacon_print("\n");
    }
    return 0;
}

/* grep [-n] <pattern> <path>: substring match, pattern has no spaces */
static int cmd_grep(int argc, char **argv)
{
    shell_grep_t g;
    char path[256];
    uint32_t scanned;
    int first = 1, cut;

    g.numbered = argc > 1 && strcmp(argv[1], "-n") == 0;
    if (g.numbered) {
        first = 2;
    }
    if (argc != first + 2) {
        vgacon_print("Usage: grep [-n] <pattern> <path>\n");
        return -1;
    }
    g.pat = argv[first];
    g.plen = (uint32_t)strlen(g.pat);
    if (shell_text_target("grep", argv[first + 1], path) < 0) {
        return -1;
    }
    if (shell_each_line(path, SHELL_CAT_MAX, shell_grep_line, &g, &scanned, &cut) < 0) {
        vgacon_print("grep: cannot open file\n");
        return -1;
    }
    if (cut) {
        vgacon_print("[scan stopped at 16 KB]\n");
    }
    return 0;
}

static int shell_head_line(char *line, uint32_t number, void *ctx)
{
    uint32_t *left = (uint32_t *)ctx;

    (void)number;
    vgacon_print(line);
    vgacon_print("\n");
    return --*left == 0u;
}

/* head [-n N] <path>: first N lines, default 10 */
static int cmd_head(int argc, char **argv)
{
    char path[256];
    const char *digits;
    uint32_t left = 10u, scanned;
    int cut;

    if (argc == 4 && strcmp(argv[1], "-n") == 0) {
        digits = argv[2];
        left = 0u;
        if (!*digits || strlen(digits) > 6u) {
            vgacon_print("head: bad line count\n");
            return -1;
        }
        for (; *digits; ++digits) {
            if (*digits < '0' || *digits > '9') {
                vgacon_print("head: bad line count\n");
                return -1;
            }
            left = left * 10u + (uint32_t)(*digits - '0');
        }
        argv[1] = argv[3];
    } else if (argc != 2) {
        vgacon_print("Usage: head [-n N] <path>\n");
        return -1;
    }
    if (shell_text_target("head", argv[1], path) < 0) {
        return -1;
    }
    if (left == 0u) {
        return 0;
    }
    if (shell_each_line(path, SHELL_CAT_MAX, shell_head_line, &left, &scanned, &cut) < 0) {
        vgacon_print("head: cannot open file\n");
        return -1;
    }
    if (cut) {
        vgacon_print("[scan stopped at 16 KB]\n");
    }
    return 0;
}

typedef struct {
    const char *old;
    uint32_t olen;
    const char *rep;
    int global;
} shell_sed_t;

static int shell_sed_line(char *line, uint32_t number, void *ctx)
{
    shell_sed_t *s = (shell_sed_t *)ctx;
    char *p = line;
    char *hit;

    (void)number;
    while ((hit = (char *)shell_find(p, s->old, s->olen)) != 0) {
        *hit = '\0';
        vgacon_print(p);
        vgacon_print(s->rep);
        p = hit + s->olen;
        if (!s->global) {
            break;
        }
    }
    vgacon_print(p);
    vgacon_print("\n");
    return 0;
}

/* sed s/old/new/[g] <path>: print only, never edits the file.
 * Any delimiter works (s|a/b|c|); no escapes, no spaces. */
static int cmd_sed(int argc, char **argv)
{
    shell_sed_t s;
    char path[256];
    char *expr, *mid, *end;
    uint32_t scanned;
    int cut;

    if (argc != 3 || argv[1][0] != 's' || !argv[1][1]) {
        vgacon_print("Usage: sed s/old/new/[g] <path>\n");
        return -1;
    }
    expr = argv[1];
    s.old = expr + 2;
    for (mid = expr + 2; *mid && *mid != expr[1]; ++mid) {
    }
    if (!*mid || mid == expr + 2) {
        vgacon_print("sed: need s/old/new/ with old not empty\n");
        return -1;
    }
    *mid = '\0';
    s.rep = mid + 1;
    for (end = mid + 1; *end && *end != expr[1]; ++end) {
    }
    if (!*end || (end[1] && !(end[1] == 'g' && !end[2]))) {
        vgacon_print("sed: need s/old/new/ or s/old/new/g\n");
        return -1;
    }
    s.global = end[1] == 'g';
    *end = '\0';
    s.olen = (uint32_t)strlen(s.old);
    if (shell_text_target("sed", argv[2], path) < 0) {
        return -1;
    }
    if (shell_each_line(path, SHELL_CAT_MAX, shell_sed_line, &s, &scanned, &cut) < 0) {
        vgacon_print("sed: cannot open file\n");
        return -1;
    }
    if (cut) {
        vgacon_print("[scan stopped at 16 KB]\n");
    }
    return 0;
}

static int shell_wc_line(char *line, uint32_t number, void *ctx)
{
    (void)line;
    *(uint32_t *)ctx = number;
    return 0;
}

/* wc [-l] <path>: lines (a last line without \n counts) and bytes */
static int cmd_wc(int argc, char **argv)
{
    char path[256];
    uint32_t lines = 0u, bytes;
    int only_lines = argc > 1 && strcmp(argv[1], "-l") == 0;
    int cut;

    if (argc != 2 + only_lines) {
        vgacon_print("Usage: wc [-l] <path>\n");
        return -1;
    }
    if (shell_text_target("wc", argv[1 + only_lines], path) < 0) {
        return -1;
    }
    if (shell_each_line(path, SHELL_WC_MAX, shell_wc_line, &lines, &bytes, &cut) < 0) {
        vgacon_print("wc: cannot open file\n");
        return -1;
    }
    shell_print_u32(lines);
    if (!only_lines) {
        vgacon_print(" lines ");
        shell_print_u32(bytes);
        vgacon_print(" bytes");
    }
    vgacon_print(cut ? "  [partial: stopped at 1 MB]\n" : "\n");
    return 0;
}

static int shell_tail_line(char *line, uint32_t number, void *ctx)
{
    if (number > *(uint32_t *)ctx) {
        vgacon_print(line);
        vgacon_print("\n");
    }
    return 0;
}

/* tail [-n N] <path>: last N lines, default 10. Two chunked passes (count,
 * then print) so no line ring is needed; only the first 1 MB is scanned. */
static int cmd_tail(int argc, char **argv)
{
    char path[256];
    const char *digits;
    uint32_t want = 10u, lines = 0u, skip, scanned;
    int cut;

    if (argc == 4 && strcmp(argv[1], "-n") == 0) {
        digits = argv[2];
        want = 0u;
        if (!*digits || strlen(digits) > 6u) {
            vgacon_print("tail: bad line count\n");
            return -1;
        }
        for (; *digits; ++digits) {
            if (*digits < '0' || *digits > '9') {
                vgacon_print("tail: bad line count\n");
                return -1;
            }
            want = want * 10u + (uint32_t)(*digits - '0');
        }
        argv[1] = argv[3];
    } else if (argc != 2) {
        vgacon_print("Usage: tail [-n N] <path>\n");
        return -1;
    }
    if (shell_text_target("tail", argv[1], path) < 0) {
        return -1;
    }
    if (want == 0u) {
        return 0;
    }
    if (shell_each_line(path, SHELL_WC_MAX, shell_wc_line, &lines, &scanned, &cut) < 0) {
        vgacon_print("tail: cannot open file\n");
        return -1;
    }
    skip = lines > want ? lines - want : 0u;
    if (shell_each_line(path, SHELL_WC_MAX, shell_tail_line, &skip, &scanned, &cut) < 0) {
        vgacon_print("tail: cannot open file\n");
        return -1;
    }
    if (cut) {
        vgacon_print("[partial: tail of the first 1 MB only]\n");
    }
    return 0;
}

#define SHELL_HEX_MAX    4096u  /* hexdump shows at most this many bytes */
#define SHELL_DIFF_MAX   20u    /* diff reports at most this many lines */
#define SHELL_WALK_DEPTH 4      /* find/size go this many folders deep */
#define SHELL_WALK_CHUNK 8      /* directory entries per page: small stack */
#define SHELL_WALK_MAX   2048u  /* find/size visit at most this many entries */

static char g_line2[SHELL_LINE_MAX];    /* second line buffer: uniq, diff */

/* "123456" -> 123456; digits only, 1..6 of them */
static int shell_parse_count(const char *text, uint32_t *value)
{
    uint32_t v = 0u;

    if (!*text || strlen(text) > 6u) {
        return -1;
    }
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') {
            return -1;
        }
        v = v * 10u + (uint32_t)(*text - '0');
    }
    *value = v;
    return 0;
}

static char shell_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

/* case-insensitive (FAT) substring test */
static int shell_name_has(const char *name, const char *pat)
{
    uint32_t i;

    for (; *name; ++name) {
        for (i = 0u; pat[i] && name[i] &&
                     shell_lower(name[i]) == shell_lower(pat[i]); ++i) {
        }
        if (!pat[i]) {
            return 1;
        }
    }
    return 0;
}

/* ---- hexdump ---- */
static void shell_hex_line(uint32_t offset, const unsigned char *bytes, int count)
{
    static const char digits[] = "0123456789abcdef";
    char line[84];
    int p = 0, i;

    for (i = 7; i >= 0; --i) {
        line[p++] = digits[(offset >> (i * 4)) & 15u];
    }
    line[p++] = ' ';
    line[p++] = ' ';
    for (i = 0; i < 16; ++i) {
        if (i == 8) {
            line[p++] = ' ';
        }
        line[p++] = i < count ? digits[bytes[i] >> 4] : ' ';
        line[p++] = i < count ? digits[bytes[i] & 15u] : ' ';
        line[p++] = ' ';
    }
    line[p++] = ' ';
    line[p++] = '|';
    for (i = 0; i < count; ++i) {
        line[p++] = (bytes[i] >= 0x20u && bytes[i] < 0x7Fu) ? (char)bytes[i] : '.';
    }
    line[p++] = '|';
    line[p++] = '\n';
    line[p] = '\0';
    vgacon_print(line);
}

/* hexdump [-n N] <path>: N bytes (default 128, max 4096), hex + ASCII */
static int cmd_hexdump(int argc, char **argv)
{
    char path[256];
    unsigned char chunk[256];
    uint32_t want = 128u, offset = 0u, left;
    int fd, length, i;

    if (argc == 4 && strcmp(argv[1], "-n") == 0) {
        if (shell_parse_count(argv[2], &want) < 0) {
            vgacon_print("hexdump: bad byte count\n");
            return -1;
        }
        argv[1] = argv[3];
    } else if (argc != 2) {
        vgacon_print("Usage: hexdump [-n N] <path>\n");
        return -1;
    }
    if (want > SHELL_HEX_MAX) {
        vgacon_print("hexdump: N is at most 4096\n");
        return -1;
    }
    if (shell_text_target("hexdump", argv[1], path) < 0) {
        return -1;
    }
    fd = fs_open(path);
    if (fd < 0) {
        vgacon_print("hexdump: cannot open file\n");
        return -1;
    }
    while (offset < want) {
        if (offset && fs_seek(fd, offset) < 0) {
            break;
        }
        left = want - offset;
        length = fs_read(fd, (char *)chunk,
                         left > sizeof(chunk) ? (int)sizeof(chunk) : (int)left);
        if (length <= 0) {
            break;
        }
        for (i = 0; i < length; i += 16) {
            shell_hex_line(offset + (uint32_t)i, chunk + i,
                           length - i > 16 ? 16 : length - i);
        }
        offset += (uint32_t)length;
    }
    (void)fs_close(fd);
    return 0;
}

/* ---- uniq ---- */
typedef struct {
    int counted;
    int have;
    uint32_t n;
} shell_uniq_t;

static void shell_uniq_flush(shell_uniq_t *u)
{
    uint32_t w;

    if (!u->have) {
        return;
    }
    if (u->counted) {
        for (w = 1000u; w > 1u && u->n < w; w /= 10u) {
            vgacon_print(" ");
        }
        shell_print_u32(u->n);
        vgacon_print(" ");
    }
    vgacon_print(g_line2);
    vgacon_print("\n");
}

static int shell_uniq_line(char *line, uint32_t number, void *ctx)
{
    shell_uniq_t *u = (shell_uniq_t *)ctx;

    (void)number;
    if (u->have && strcmp(line, g_line2) == 0) {
        u->n++;
        return 0;
    }
    shell_uniq_flush(u);
    strcpy(g_line2, line);
    u->have = 1;
    u->n = 1u;
    return 0;
}

/* uniq [-c] <path>: collapse adjacent duplicate lines (first 199 chars) */
static int cmd_uniq(int argc, char **argv)
{
    shell_uniq_t u;
    char path[256];
    uint32_t scanned;
    int cut, first = 1;

    u.counted = argc > 1 && strcmp(argv[1], "-c") == 0;
    u.have = 0;
    u.n = 0u;
    if (u.counted) {
        first = 2;
    }
    if (argc != first + 1) {
        vgacon_print("Usage: uniq [-c] <path>\n");
        return -1;
    }
    if (shell_text_target("uniq", argv[first], path) < 0) {
        return -1;
    }
    if (shell_each_line(path, SHELL_CAT_MAX, shell_uniq_line, &u, &scanned, &cut) < 0) {
        vgacon_print("uniq: cannot open file\n");
        return -1;
    }
    shell_uniq_flush(&u);
    if (cut) {
        vgacon_print("[scan stopped at 16 KB]\n");
    }
    return 0;
}

/* ---- diff: two open files read in step ---- */
typedef struct {
    int fd;
    int pos, len;
    int capped;             /* more data was left after the 16 KB cap */
    uint32_t off;           /* bytes fetched so far */
    char chunk[128];
} shell_rd_t;

/* next line of r into buf (SHELL_LINE_MAX bytes); 1 = got one, 0 = end */
static int shell_rd_line(shell_rd_t *r, char *buf)
{
    uint32_t used = 0u;
    int newline = 0;
    char c;

    for (;;) {
        if (r->pos >= r->len) {
            r->pos = r->len = 0;
            if (r->off >= SHELL_CAT_MAX) {
                if (fs_seek(r->fd, r->off) == 0 && fs_read(r->fd, &c, 1) > 0) {
                    r->capped = 1;
                }
                break;
            }
            if (r->off && fs_seek(r->fd, r->off) < 0) {
                break;
            }
            r->len = fs_read(r->fd, r->chunk, (int)sizeof(r->chunk));
            if (r->len <= 0) {
                r->len = 0;
                break;
            }
            r->off += (uint32_t)r->len;
        }
        c = r->chunk[r->pos++];
        if (c == '\n') {
            newline = 1;
            break;
        }
        if (used < SHELL_LINE_MAX - 1u) {
            buf[used++] = c;
        }
    }
    if (!newline && !used) {
        return 0;
    }
    if (used && buf[used - 1u] == '\r') {
        used--;
    }
    buf[used] = '\0';
    return 1;
}

/* diff <f1> <f2>: line N of f1 against line N of f2 (no re-alignment, so one
 * inserted line makes the rest differ); first 16 KB, at most 20 lines shown */
static int cmd_diff(int argc, char **argv)
{
    shell_rd_t r1, r2;
    char path[256];
    uint32_t n = 0u, diffs = 0u;
    int a, b;

    if (argc != 3) {
        vgacon_print("Usage: diff <file1> <file2>\n");
        return -1;
    }
    memset(&r1, 0, sizeof(r1));
    memset(&r2, 0, sizeof(r2));
    if (shell_text_target("diff", argv[1], path) < 0) {
        return -1;
    }
    r1.fd = fs_open(path);
    if (r1.fd < 0) {
        vgacon_print("diff: cannot open file\n");
        return -1;
    }
    if (shell_text_target("diff", argv[2], path) < 0) {
        (void)fs_close(r1.fd);
        return -1;
    }
    r2.fd = fs_open(path);
    if (r2.fd < 0) {
        (void)fs_close(r1.fd);
        vgacon_print("diff: cannot open second file\n");
        return -1;
    }
    for (;;) {
        a = shell_rd_line(&r1, g_line);
        b = shell_rd_line(&r2, g_line2);
        if (!a && !b) {
            break;
        }
        n++;
        if (a && b && strcmp(g_line, g_line2) == 0) {
            continue;
        }
        if (++diffs > SHELL_DIFF_MAX) {
            break;
        }
        if (a) {
            shell_print_u32(n);
            vgacon_print("< ");
            vgacon_print(g_line);
            vgacon_print("\n");
        }
        if (b) {
            shell_print_u32(n);
            vgacon_print("> ");
            vgacon_print(g_line2);
            vgacon_print("\n");
        }
    }
    (void)fs_close(r1.fd);
    (void)fs_close(r2.fd);
    if (diffs > SHELL_DIFF_MAX) {
        vgacon_print("[stopped after 20 differences]\n");
    } else if (!diffs) {
        vgacon_print("identical\n");
    }
    if (r1.capped || r2.capped) {
        vgacon_print("[compared the first 16 KB only]\n");
    }
    return 0;
}

/* ---- find / size: one iterative folder walk, no recursion ----
 * One path buffer, a skip counter per level, one page of entries: about 1 KB
 * of stack however deep the tree. Returns 0, 1 if cut at 2048 entries, or -1
 * if the start folder cannot be read. fn sees every entry; folders at the
 * depth limit are reported to it (level == SHELL_WALK_DEPTH) but not entered. */
typedef void (*shell_walk_fn)(const char *path, const fs_dirent_t *entry,
                              int level, void *ctx);

static int shell_walk(char *path, int size, shell_walk_fn fn, void *ctx)
{
    fs_dirent_t entries[SHELL_WALK_CHUNK];
    uint32_t skip[SHELL_WALK_DEPTH + 1];
    int plen[SHELL_WALK_DEPTH + 1];
    uint32_t visited = 0u;
    int level = 0, count, more, i, dive, base, nlen;

    plen[0] = (int)strlen(path);        /* callers pass a trimmed path */
    skip[0] = 0u;
    for (;;) {
        path[plen[level]] = '\0';
        more = 0;
        count = fs_readdir_from(path, skip[level], entries, SHELL_WALK_CHUNK, &more);
        if (count < 0 && level == 0) {
            return -1;
        }
        dive = 0;
        for (i = 0; i < count && !dive; ++i) {
            skip[level]++;
            if (++visited > SHELL_WALK_MAX) {
                return 1;
            }
            base = plen[level];
            nlen = (int)strlen(entries[i].name);
            if (base + 1 + nlen >= size) {
                continue;           /* path too long for the buffer: skip it */
            }
            if (path[base - 1] != '/') {
                path[base++] = '/';
            }
            strcpy(path + base, entries[i].name);
            fn(path, &entries[i], level, ctx);
            if (entries[i].type == FS_TYPE_DIR && level < SHELL_WALK_DEPTH) {
                level++;
                plen[level] = base + nlen;
                skip[level] = 0u;
                dive = 1;
            } else {
                path[plen[level]] = '\0';
            }
        }
        if (dive) {
            continue;
        }
        if (count <= 0 || !more) {
            if (level == 0) {
                break;
            }
            level--;
        }
    }
    return 0;
}

typedef struct {
    const char *pat;
    uint32_t hits;
    int deep;
} shell_find_t;

static void shell_find_entry(const char *path, const fs_dirent_t *e, int level, void *ctx)
{
    shell_find_t *f = (shell_find_t *)ctx;
    int is_dir = e->type == FS_TYPE_DIR;

    if (is_dir && level >= SHELL_WALK_DEPTH) {
        f->deep = 1;
    }
    if (!f->pat || shell_name_has(e->name, f->pat)) {
        f->hits++;
        vgacon_print(path);
        vgacon_print(is_dir ? "/\n" : "\n");
    }
}

/* "/a/b//" -> "/a/b"; the root stays "/" */
static void shell_trim_slash(char *path)
{
    int length = (int)strlen(path);

    while (length > 1 && path[length - 1] == '/') {
        path[--length] = '\0';
    }
}

/* trailing-slash-free absolute folder path, or -1 after printing why not */
static int shell_dir_target(const char *name, const char *arg, char *path)
{
    fs_stat_t st;

    shell_path(arg, path, 256);
    shell_trim_slash(path);
    if (fs_stat(path, &st) < 0) {
        vgacon_print(name);
        vgacon_print(": not found\n");
        return -1;
    }
    if ((st.st_mode & S_IFMT) != S_IFDIR) {
        vgacon_print(name);
        vgacon_print(": not a folder\n");
        return -1;
    }
    return 0;
}

/* find <dir> [name]: paths whose name contains `name` (any case); all if
 * omitted. Folders show a trailing /. 4 levels deep, 2048 entries at most. */
static int cmd_find(int argc, char **argv)
{
    shell_find_t f;
    char path[256];
    int result;

    if (argc < 2 || argc > 3) {
        vgacon_print("Usage: find <dir> [name]\n");
        return -1;
    }
    if (shell_dir_target("find", argv[1], path) < 0) {
        return -1;
    }
    f.pat = argc == 3 ? argv[2] : 0;
    f.hits = 0u;
    f.deep = 0;
    result = shell_walk(path, (int)sizeof(path), shell_find_entry, &f);
    if (result < 0) {
        vgacon_print("find: cannot read folder\n");
        return -1;
    }
    if (!f.hits) {
        vgacon_print("(no match)\n");
    }
    if (result > 0) {
        vgacon_print("[stopped after 2048 entries]\n");
    }
    if (f.deep) {
        vgacon_print("[folders deeper than 4 levels not searched]\n");
    }
    return 0;
}

typedef struct {
    uint32_t bytes;
    uint32_t files;
    uint32_t dirs;
    int sat;                /* the byte total hit 4294967295 */
    int deep;
} shell_size_t;

static void shell_size_entry(const char *path, const fs_dirent_t *e, int level, void *ctx)
{
    shell_size_t *z = (shell_size_t *)ctx;

    (void)path;
    if (e->type == FS_TYPE_DIR) {
        z->dirs++;
        if (level >= SHELL_WALK_DEPTH) {
            z->deep = 1;
        }
    } else if (e->type == FS_TYPE_FILE) {
        z->files++;
        if (e->size > 0xFFFFFFFFu - z->bytes) {
            z->bytes = 0xFFFFFFFFu;
            z->sat = 1;
        } else {
            z->bytes += e->size;
        }
    }
}

/* size <path> (also: sz): bytes of a file, or of everything under a folder
 * (4 levels deep, 2048 entries at most; links are not followed) */
static int cmd_size(int argc, char **argv)
{
    shell_size_t z;
    fs_stat_t st;
    char path[256];
    int result = 0;

    if (argc != 2) {
        vgacon_print("Usage: size <path>\n");
        return -1;
    }
    shell_path(argv[1], path, sizeof(path));
    shell_trim_slash(path);
    if (fs_stat(path, &st) < 0) {
        vgacon_print("size: not found\n");
        return -1;
    }
    memset(&z, 0, sizeof(z));
    if ((st.st_mode & S_IFMT) != S_IFDIR) {
        z.bytes = st.st_size;
    } else {
        result = shell_walk(path, (int)sizeof(path), shell_size_entry, &z);
        if (result < 0) {
            vgacon_print("size: cannot read folder\n");
            return -1;
        }
    }
    if (z.sat) {
        vgacon_print(">= ");
    }
    shell_print_u32(z.bytes);
    vgacon_print(" bytes");
    if ((st.st_mode & S_IFMT) == S_IFDIR) {
        vgacon_print(" (");
        shell_print_u32(z.files);
        vgacon_print(" files, ");
        shell_print_u32(z.dirs);
        vgacon_print(" folders)");
    }
    vgacon_print("\n");
    if (result > 0) {
        vgacon_print("[partial: stopped after 2048 entries]\n");
    }
    if (z.deep) {
        vgacon_print("[folders deeper than 4 levels not counted]\n");
    }
    return 0;
}

/* ---- nl / alias / unalias ---- */
static int shell_nl_line(char *line, uint32_t number, void *ctx)
{
    uint32_t w;

    (void)ctx;
    for (w = 100000u; w > 1u && number < w; w /= 10u) {
        vgacon_print(" ");
    }
    shell_print_u32(number);
    vgacon_print("  ");
    vgacon_print(line);
    vgacon_print("\n");
    return 0;
}

/* nl <path>: every line numbered (blank ones too); first 16 KB */
static int cmd_nl(int argc, char **argv)
{
    char path[256];
    uint32_t scanned;
    int cut;

    if (argc != 2) {
        vgacon_print("Usage: nl <path>\n");
        return -1;
    }
    if (shell_text_target("nl", argv[1], path) < 0) {
        return -1;
    }
    if (shell_each_line(path, SHELL_CAT_MAX, shell_nl_line, 0, &scanned, &cut) < 0) {
        vgacon_print("nl: cannot open file\n");
        return -1;
    }
    if (cut) {
        vgacon_print("[scan stopped at 16 KB]\n");
    }
    return 0;
}

static void shell_alias_show(int slot)
{
    vgacon_print(g_alias[slot].name);
    vgacon_print("=");
    vgacon_print(g_alias[slot].value);
    vgacon_print("\n");
}

/* alias                list all
 * alias name           show one
 * alias name=cmd args  define (quotes around the value are dropped, the
 *                      words after the first are joined with single spaces) */
static int cmd_alias(int argc, char **argv)
{
    char name[SHELL_ALIAS_NAME];
    char value[SHELL_ALIAS_VALUE];
    const char *eq, *src;
    int i, slot, n = 0, vlen = 0, k;

    if (argc == 1) {
        for (i = 0; i < SHELL_ALIAS_MAX; ++i) {
            if (g_alias[i].name[0]) {
                shell_alias_show(i);
                n++;
            }
        }
        if (!n) {
            vgacon_print("(no aliases)\n");
        }
        return 0;
    }
    for (eq = argv[1]; *eq && *eq != '='; ++eq) {
    }
    if (!*eq) {
        slot = argc == 2 ? shell_alias_find(argv[1]) : -1;
        if (argc != 2) {
            vgacon_print("Usage: alias [name=cmd [args]]\n");
            return -1;
        }
        if (slot < 0) {
            vgacon_print("alias: not found\n");
            return -1;
        }
        shell_alias_show(slot);
        return 0;
    }
    n = (int)(eq - argv[1]);
    if (n < 1 || n >= SHELL_ALIAS_NAME || argv[1][0] == '-' || argv[1][0] == '>') {
        vgacon_print("alias: bad name (1-15 characters)\n");
        return -1;
    }
    for (i = 0; i < n; ++i) {
        name[i] = argv[1][i];
    }
    name[n] = '\0';
    if (strcmp(name, "alias") == 0 || strcmp(name, "unalias") == 0) {
        vgacon_print("alias: that name is reserved\n");
        return -1;
    }
    for (k = 1; k < argc; ++k) {
        src = k == 1 ? eq + 1 : argv[k];
        if (k > 1 && vlen < SHELL_ALIAS_VALUE - 1) {
            value[vlen++] = ' ';
        }
        while (*src) {
            if (vlen >= SHELL_ALIAS_VALUE - 1) {
                vgacon_print("alias: value too long (63 characters)\n");
                return -1;
            }
            value[vlen++] = *src++;
        }
    }
    value[vlen] = '\0';
    if (vlen >= 2 && (value[0] == '\'' || value[0] == '"') && value[vlen - 1] == value[0]) {
        for (i = 1; i < vlen - 1; ++i) {
            value[i - 1] = value[i];
        }
        vlen -= 2;
        value[vlen] = '\0';
    }
    for (i = 0; value[i] == ' ' || value[i] == '\t'; ++i) {
    }
    if (!value[i]) {
        vgacon_print("alias: empty value (use unalias to remove)\n");
        return -1;
    }
    slot = shell_alias_find(name);
    if (slot < 0) {
        for (i = 0; i < SHELL_ALIAS_MAX && g_alias[i].name[0]; ++i) {
        }
        if (i == SHELL_ALIAS_MAX) {
            vgacon_print("alias: table full (8)\n");
            return -1;
        }
        slot = i;
    }
    strcpy(g_alias[slot].name, name);
    strcpy(g_alias[slot].value, value);
    return 0;
}

static int cmd_unalias(int argc, char **argv)
{
    int slot;

    if (argc != 2) {
        vgacon_print("Usage: unalias <name>\n");
        return -1;
    }
    slot = shell_alias_find(argv[1]);
    if (slot < 0) {
        vgacon_print("unalias: not found\n");
        return -1;
    }
    g_alias[slot].name[0] = '\0';
    g_alias[slot].value[0] = '\0';
    return 0;
}

#define SHELL_STR_MAX    65536u /* strings scans at most 64 KB */
#define SHELL_STR_LINES  256u   /* ... and prints at most this many strings */
#define SHELL_STR_PIECE  79     /* longer strings are printed in pieces */

/* strings [-n N] <path>: runs of printable ASCII (0x20-0x7E) that are at
 * least N long (default 4, N = 1..79) */
static int cmd_strings(int argc, char **argv)
{
    char path[256];
    char chunk[256];
    char piece[SHELL_STR_PIECE + 1];
    uint32_t minlen = 4u, offset = 0u, total = 0u, shown = 0u;
    int fd, length, i, used = 0, stop = 0, cut = 0;
    unsigned char c;

    if (argc == 4 && strcmp(argv[1], "-n") == 0) {
        if (shell_parse_count(argv[2], &minlen) < 0 ||
            minlen < 1u || minlen > SHELL_STR_PIECE) {
            vgacon_print("strings: N must be 1-79\n");
            return -1;
        }
        argv[1] = argv[3];
    } else if (argc != 2) {
        vgacon_print("Usage: strings [-n N] <path>\n");
        return -1;
    }
    if (shell_text_target("strings", argv[1], path) < 0) {
        return -1;
    }
    fd = fs_open(path);
    if (fd < 0) {
        vgacon_print("strings: cannot open file\n");
        return -1;
    }
    while (!stop && offset < SHELL_STR_MAX) {
        if (offset && fs_seek(fd, offset) < 0) {
            break;
        }
        length = fs_read(fd, chunk, (int)sizeof(chunk));
        if (length <= 0) {
            break;
        }
        for (i = 0; i < length && !stop; ++i) {
            c = (unsigned char)chunk[i];
            if (c >= 0x20u && c < 0x7Fu) {
                piece[used++] = (char)c;
                total++;
                if (used == SHELL_STR_PIECE) {
                    piece[used] = '\0';
                    vgacon_print(piece);
                    used = 0;
                }
            } else {
                if (total >= minlen) {
                    piece[used] = '\0';
                    vgacon_print(piece);
                    vgacon_print("\n");
                    stop = ++shown >= SHELL_STR_LINES;
                }
                used = 0;
                total = 0u;
            }
        }
        offset += (uint32_t)length;
    }
    if (!stop && offset >= SHELL_STR_MAX && fs_seek(fd, offset) == 0 &&
        fs_read(fd, chunk, 1) > 0) {
        cut = 1;
    }
    if (!stop && total >= minlen) {
        piece[used] = '\0';
        vgacon_print(piece);
        vgacon_print("\n");
    }
    (void)fs_close(fd);
    if (stop) {
        vgacon_print("[stopped after 256 strings]\n");
    } else if (cut) {
        vgacon_print("[scan stopped at 64 KB]\n");
    }
    return 0;
}

static void shell_print_hex8(unsigned int value)
{
    static const char digits[] = "0123456789abcdef";
    char text[5];

    text[0] = '0';
    text[1] = 'x';
    text[2] = digits[(value >> 4) & 15u];
    text[3] = digits[value & 15u];
    text[4] = '\0';
    vgacon_print(text);
}

/* cmp <f1> <f2>: first differing byte (0-based offset) or "identical";
 * compares the first 1 MB in 128-byte chunks */
static int cmd_cmp(int argc, char **argv)
{
    char path[256];
    char ca[128], cb[128];
    uint32_t offset = 0u;
    int fa, fb, la = 0, lb = 0, i, n, done = 0, differ = 0, err = 0;

    if (argc != 3) {
        vgacon_print("Usage: cmp <file1> <file2>\n");
        return -1;
    }
    if (shell_text_target("cmp", argv[1], path) < 0) {
        return -1;
    }
    fa = fs_open(path);
    if (fa < 0) {
        vgacon_print("cmp: cannot open file\n");
        return -1;
    }
    if (shell_text_target("cmp", argv[2], path) < 0) {
        (void)fs_close(fa);
        return -1;
    }
    fb = fs_open(path);
    if (fb < 0) {
        (void)fs_close(fa);
        vgacon_print("cmp: cannot open second file\n");
        return -1;
    }
    while (offset < SHELL_WC_MAX) {
        if (offset && (fs_seek(fa, offset) < 0 || fs_seek(fb, offset) < 0)) {
            err = 1;
            break;
        }
        la = fs_read(fa, ca, (int)sizeof(ca));
        lb = fs_read(fb, cb, (int)sizeof(cb));
        if (la <= 0 || lb <= 0) {
            done = 1;
            break;
        }
        n = la < lb ? la : lb;
        for (i = 0; i < n && ca[i] == cb[i]; ++i) {
        }
        if (i < n) {
            differ = 1;
            vgacon_print("differ at offset ");
            shell_print_u32(offset + (uint32_t)i);
            vgacon_print(": ");
            shell_print_hex8((unsigned char)ca[i]);
            vgacon_print(" vs ");
            shell_print_hex8((unsigned char)cb[i]);
            vgacon_print("\n");
            break;
        }
        offset += (uint32_t)n;
    }
    (void)fs_close(fa);
    (void)fs_close(fb);
    if (differ) {
        return 0;
    }
    if (err) {
        vgacon_print("cmp: seek failed\n");
        return -1;
    }
    if (done && la > 0) {
        vgacon_print("second file is shorter: ends at offset ");
        shell_print_u32(offset);
        vgacon_print("\n");
    } else if (done && lb > 0) {
        vgacon_print("first file is shorter: ends at offset ");
        shell_print_u32(offset);
        vgacon_print("\n");
    } else {
        vgacon_print("identical\n");
        if (!done) {
            vgacon_print("[compared the first 1 MB only]\n");
        }
    }
    return 0;
}

/* basename <path>: last component, trailing '/' ignored; "/" stays "/" */
static int cmd_basename(int argc, char **argv)
{
    char name[256];
    const char *path;
    int length, start, i;

    if (argc != 2) {
        vgacon_print("Usage: basename <path>\n");
        return -1;
    }
    path = argv[1];
    length = (int)strlen(path);
    while (length > 1 && path[length - 1] == '/') {
        length--;
    }
    if (length == 1 && path[0] == '/') {
        vgacon_print("/\n");
        return 0;
    }
    for (start = length; start > 0 && path[start - 1] != '/'; --start) {
    }
    for (i = 0; start + i < length && i < (int)sizeof(name) - 1; ++i) {
        name[i] = path[start + i];
    }
    name[i] = '\0';
    vgacon_print(name);
    vgacon_print("\n");
    return 0;
}

/* file <path>: folder / link / empty / ELF / PNG / ZIP / ASCII text / binary */
static int cmd_file(int argc, char **argv)
{
    fs_stat_t st;
    char path[256];
    unsigned char head[64];
    const char *kind;
    uint32_t type;
    int fd, length, i;

    if (argc != 2) {
        vgacon_print("Usage: file <path>\n");
        return -1;
    }
    shell_path(argv[1], path, sizeof(path));
    if (fs_stat(path, &st) < 0) {
        vgacon_print("file: not found\n");
        return -1;
    }
    type = st.st_mode & S_IFMT;
    if (type == S_IFDIR) {
        kind = "folder";
    } else if (type == S_IFLNK) {
        kind = "symbolic link";
    } else if (st.st_size == 0u) {
        kind = "empty";
    } else {
        fd = fs_open(path);
        length = fd < 0 ? -1 : fs_read(fd, (char *)head, (int)sizeof(head));
        if (fd >= 0) {
            (void)fs_close(fd);
        }
        if (length <= 0) {
            kind = "unreadable";
        } else if (length >= 4 && head[0] == 0x7Fu && head[1] == 'E' &&
                   head[2] == 'L' && head[3] == 'F') {
            kind = "ELF";
        } else if (length >= 4 && head[0] == 0x89u && head[1] == 'P' &&
                   head[2] == 'N' && head[3] == 'G') {
            kind = "PNG image";
        } else if (length >= 4 && head[0] == 'P' && head[1] == 'K' &&
                   head[2] == 3u && head[3] == 4u) {
            kind = "ZIP archive";
        } else {
            kind = "ASCII text";
            for (i = 0; i < length; ++i) {
                if (head[i] == 0u || head[i] >= 0x80u ||
                    (head[i] < 0x20u && head[i] != '\n' &&
                     head[i] != '\r' && head[i] != '\t')) {
                    kind = "binary data";
                    break;
                }
            }
        }
    }
    vgacon_print(path);
    vgacon_print(": ");
    vgacon_print(kind);
    vgacon_print("\n");
    return 0;
}

int cmd_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return vgacon_clear();
}

int cmd_pwd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    vgacon_print(g_current_dir);
    vgacon_print("\n");
    return 0;
}

int cmd_ls(int argc, char **argv)
{
    fs_dirent_t entries[SHELL_DIR_CHUNK];
    char path[256];
    uint32_t skip = 0u;
    int count;
    int index;
    int more = 1;
    int long_format = argc > 1 && strcmp(argv[1], "-l") == 0;
    int path_index = 1 + long_format;

    shell_path(argc > path_index ? argv[path_index] : g_current_dir, path, sizeof(path));
    while (more) {
        count = fs_readdir_from(path, skip, entries, SHELL_DIR_CHUNK, &more);
        if (count < 0) {
            vgacon_print(skip ? "ls: read error\n" : "ls: directory not found\n");
            return -1;
        }
        if (count == 0) {
            break;
        }
        for (index = 0; index < count; index++) {
            if (long_format) {
                vgacon_print(entries[index].type == FS_TYPE_DIR ? "d " : "- ");
                vgacon_print_int((int)entries[index].size);
                vgacon_print(" ");
            }
            vgacon_print(entries[index].name);
            if (entries[index].type == FS_TYPE_DIR) {
                vgacon_print("/");
            }
            vgacon_print("\n");
        }
        skip += (uint32_t)count;
    }
    return 0;
}

int cmd_cd(int argc, char **argv)
{
    char path[256];

    if (argc < 2) {
        strcpy(path, "/");
    } else {
        shell_path(argv[1], path, sizeof(path));
    }
    if (shell_set_current_dir(path) < 0) {
        vgacon_print("cd: directory not found\n");
        return -1;
    }
    return 0;
}

int cmd_cat(int argc, char **argv)
{
    char path[256];
    char content[257];
    uint32_t offset = 0u;
    char last = '\n';
    int fd;
    int length;

    if (argc < 2) {
        vgacon_print("Usage: cat <file>\n");
        return -1;
    }
    shell_path(argv[1], path, sizeof(path));
    fd = fs_open(path);
    if (fd < 0) {
        vgacon_print("cat: file not found\n");
        return -1;
    }
    while (offset < SHELL_CAT_MAX) {
        if (offset && fs_seek(fd, offset) < 0) {
            break;
        }
        length = fs_read(fd, content, (int)sizeof(content) - 1);
        if (length < 0 && offset == 0u) {
            (void)fs_close(fd);
            vgacon_print("cat: file not found\n");
            return -1;
        }
        if (length <= 0) {
            break;
        }
        content[length] = '\0';
        vgacon_print(content);
        last = content[length - 1];
        offset += (uint32_t)length;
    }
    (void)fs_close(fd);
    if (offset >= SHELL_CAT_MAX) {
        vgacon_print("\n[output truncated]");
        last = ' ';
    }
    if (offset == 0u || last != '\n') {
        vgacon_print("\n");
    }
    return 0;
}

int cmd_mkdir(int argc, char **argv)
{
    char path[256];
    if (argc < 2) return -1;
    shell_path(argv[1], path, sizeof(path));
    return fs_mkdir(path);
}

int cmd_touch(int argc, char **argv)
{
    char path[256];
    if (argc < 2) return -1;
    shell_path(argv[1], path, sizeof(path));
    return fs_create(path, "");
}

int cmd_writefile(int argc, char **argv)
{
    char path[256];
    char content[512];
    int index;

    if (argc < 3) return -1;
    content[0] = '\0';
    for (index = 2; index < argc; index++) {
        if (index > 2) shell_append(content, sizeof(content), " ");
        shell_append(content, sizeof(content), argv[index]);
    }
    shell_path(argv[1], path, sizeof(path));
    return fs_write(path, content);
}

int cmd_rm(int argc, char **argv)
{
    char path[256];
    int recursive = argc > 2 && strcmp(argv[1], "-r") == 0;
    int index = recursive ? 2 : 1;
    if (argc <= index) return -1;
    shell_path(argv[index], path, sizeof(path));
    return recursive ? shell_remove_tree(path, 0) : fs_delete(path);
}

int cmd_cp(int argc, char **argv)
{
    char source[256];
    char destination[256];
    if (argc < 3) return -1;
    shell_path(argv[1], source, sizeof(source));
    shell_path(argv[2], destination, sizeof(destination));
    if (fs_copy_file(source, destination) < 0) {
        vgacon_print("cp: copy failed\n");
        return -1;
    }
    return 0;
}

int cmd_mv(int argc, char **argv)
{
    char source[256];
    char destination[256];
    if (argc < 3) return -1;
    shell_path(argv[1], source, sizeof(source));
    shell_path(argv[2], destination, sizeof(destination));
    if (fs_rename(source, destination) < 0) {
        vgacon_print("mv: cannot move\n");
        return -1;
    }
    return 0;
}

int cmd_whoami(int argc, char **argv)
{
    session_t session;
    user_t user;
    (void)argc;
    (void)argv;
    if (session_get_current(&session) == 0 && user_get_info(session.uid, &user) == 0) {
        vgacon_print(user.username);
    } else {
        vgacon_print("unknown");
    }
    vgacon_print("\n");
    return 0;
}

int cmd_id(int argc, char **argv)
{
    session_t session;
    (void)argc;
    (void)argv;
    if (session_get_current(&session) != 0) return -1;
    vgacon_print("uid=");
    vgacon_print_int((int)session.uid);
    vgacon_print(" gid=");
    vgacon_print_int((int)session.gid);
    vgacon_print("\n");
    return 0;
}

int cmd_login(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return user_login_prompt();
}

int cmd_logout(int argc, char **argv)
{
    session_t session;
    (void)argc;
    (void)argv;
    if (session_get_current(&session) != 0) return -1;
    session_destroy(&session);
    return session_set_user(0);
}

int cmd_su(int argc, char **argv)
{
    uint32_t uid;
    if (argc < 3) return -1;
    if (user_authenticate(argv[1], argv[2], &uid) != 0) return -1;
    if (session_set_user(uid) != 0) return -1;
    return shell_init();
}

int cmd_useradd(int argc, char **argv)
{
    int gid;
    int uid;
    if (argc < 3 || check_system_permission(PERM_ADMIN) != 0) return -1;
    gid = group_create(argv[1], 0xFFFFFFFF);
    uid = gid < 0 ? -1 : user_create(argv[1], argv[2], 0xFFFFFFFF, (uint32_t)gid);
    if (uid >= 0) group_add_member((uint32_t)gid, (uint32_t)uid);
    return uid < 0 ? -1 : 0;
}

int cmd_groupadd(int argc, char **argv)
{
    if (argc < 2 || check_system_permission(PERM_ADMIN) != 0) return -1;
    return group_create(argv[1], 0xFFFFFFFF) < 0 ? -1 : 0;
}

int cmd_groups(int argc, char **argv)
{
    session_t session;
    user_t user;
    group_t groups[MAX_GROUPS];
    int count;
    int index;
    int printed = 0;
    if (argc > 1) {
        if (user_get_by_name(argv[1], &user) != 0) return -1;
    } else {
        if (session_get_current(&session) != 0 || user_get_info(session.uid, &user) != 0) return -1;
    }
    count = group_list(groups, MAX_GROUPS);
    for (index = 0; index < count; index++) {
        if (group_has_member(groups[index].gid, user.uid)) {
            if (printed) vgacon_print(",");
            vgacon_print(groups[index].name);
            printed = 1;
        }
    }
    vgacon_print("\n");
    return 0;
}

int cmd_ping(int argc, char **argv)
{
    uint32_t ip;
    if (argc < 2) {
        vgacon_print("Usage: ping <ip>\n");
        return -1;
    }
    ip = net_aton(argv[1]);
    if (icmp_send_echo(ip) == 0) {
        vgacon_print("Ping sent\n");
        return 0;
    }
    vgacon_print("Ping failed\n");
    return -1;
}

/* --- redirection support: begin --- */
static char g_capture_buf[1024];
static char g_file_buf[2048];

static int cmd_echo(int argc, char **argv)
{
    int index;

    for (index = 1; index < argc; index++) {
        if (index > 1) vgacon_print(" ");
        vgacon_print(argv[index]);
    }
    vgacon_print("\n");
    return 0;
}

static int shell_write_file(const char *path, const char *data, int append)
{
    fs_stat_t st;
    int fd;
    int old_length = 0;

    g_file_buf[0] = '\0';
    /* fs_write replaces the file: appending to a bigger one would cut it */
    if (append && fs_stat(path, &st) == 0 &&
        st.st_size > (uint32_t)(sizeof(g_file_buf) / 2 - 1))
        return -1;
    fd = fs_open(path);
    if (fd < 0) {
        if (fs_create(path, "") < 0) return -1;
    } else if (append) {
        old_length = fs_read(fd, g_file_buf, sizeof(g_file_buf) / 2 - 1);
        if (old_length < 0) old_length = 0;
        g_file_buf[old_length] = '\0';
        (void)fs_close(fd);
    } else {
        (void)fs_close(fd);
    }
    shell_append(g_file_buf, sizeof(g_file_buf), data);
    return fs_write(path, g_file_buf);
}
/* --- redirection support: end --- */

static int shell_dispatch(shell_cmd_t *cmd)
{
    if (strcmp(cmd->cmd, "echo") == 0) return cmd_echo(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "help") == 0) return cmd_help(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "clear") == 0) return cmd_clear(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "ls") == 0) return cmd_ls(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "cd") == 0) return cmd_cd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "pwd") == 0) return cmd_pwd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "cat") == 0) return cmd_cat(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "mkdir") == 0) return cmd_mkdir(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "touch") == 0) return cmd_touch(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "write") == 0) return cmd_writefile(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "rm") == 0) return cmd_rm(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "cp") == 0) return cmd_cp(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "mv") == 0) return cmd_mv(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "whoami") == 0) return cmd_whoami(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "id") == 0) return cmd_id(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "login") == 0) return cmd_login(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "logout") == 0) return cmd_logout(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "su") == 0) return cmd_su(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "useradd") == 0) return cmd_useradd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "groupadd") == 0) return cmd_groupadd(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "groups") == 0) return cmd_groups(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "ping") == 0) return cmd_ping(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "diskinfo") == 0) return cmd_diskinfo(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "diskls") == 0) return cmd_diskls(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "fsinfo") == 0) return cmd_fsinfo(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "stat") == 0) return cmd_stat(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "grep") == 0) return cmd_grep(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "file") == 0) return cmd_file(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "head") == 0) return cmd_head(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "sed") == 0) return cmd_sed(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "wc") == 0) return cmd_wc(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "tail") == 0) return cmd_tail(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "hexdump") == 0) return cmd_hexdump(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "uniq") == 0) return cmd_uniq(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "diff") == 0) return cmd_diff(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "find") == 0) return cmd_find(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "size") == 0 || strcmp(cmd->cmd, "sz") == 0) return cmd_size(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "nl") == 0) return cmd_nl(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "alias") == 0) return cmd_alias(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "unalias") == 0) return cmd_unalias(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "strings") == 0) return cmd_strings(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "cmp") == 0) return cmd_cmp(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "basename") == 0) return cmd_basename(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "uptime") == 0) return cmd_uptime(cmd->argc, cmd->args);
    if (strcmp(cmd->cmd, "usb") == 0) { extern const char *xhci_get_log(void); vgacon_print(xhci_get_log()); return 0; }
    if (strcmp(cmd->cmd, "schedtest") == 0) return cmd_schedtest(cmd->argc, cmd->args);
    vgacon_print("Command not found: ");
    vgacon_print(cmd->cmd);
    vgacon_print("\n");
    return -1;
}

int shell_execute(shell_cmd_t *cmd)
{
    int index;
    int append = 0;
    int result;
    const char *target = 0;
    char path[256];

    for (index = 1; index < cmd->argc; index++) {
        if (strcmp(cmd->args[index], ">") == 0 || strcmp(cmd->args[index], ">>") == 0) {
            append = cmd->args[index][1] == '>';
            if (index + 1 >= cmd->argc) {
                vgacon_print("syntax error: missing file name after redirection\n");
                return -1;
            }
            target = cmd->args[index + 1];
            cmd->argc = index;
            cmd->args[index] = 0;
            break;
        }
    }
    if (!target) return shell_dispatch(cmd);

    shell_path(target, path, sizeof(path));
    vgacon_capture_begin(g_capture_buf, sizeof(g_capture_buf));
    result = shell_dispatch(cmd);
    vgacon_capture_end();

    if (result < 0) {
        /* the command failed: show its message and leave the file untouched */
        vgacon_print(g_capture_buf);
        return result;
    }
    if (shell_write_file(path, g_capture_buf, append) < 0) {
        vgacon_print("redirect: cannot write file\n");
        return -1;
    }
    return result;
}

void shell_run(void)
{
    char input[SHELL_MAX_CMD_LEN];
    char ch;
    int input_length;
    shell_cmd_t cmd;

    while (1) {
        shell_prompt();
        input_length = 0;
        input[0] = '\0';
        while (1) {
            desktop_gui_poll();
            if (desktop_gui_wants_keyboard()) {
                if (kbd_getchar_nonblock(&ch)) {
                    desktop_gui_handle_key(ch);
                } else {
                    __asm__ volatile("hlt");
                }
                continue;
            }
            if (!shell_read_char(&ch)) {
                __asm__ volatile("hlt");
                continue;
            }
            if ((ch == 't' || ch == 'T') && input_length == 0) {
                extern int desktop_gui_open_terminal(void);
                if (desktop_gui_open_terminal())   /* T وحدها تفتح الترمنال */
                    continue;
            }
            if (ch == '\r' || ch == '\n') {
                vgacon_putchar('\n');
                break;
            }
            if (ch == '\b' || ch == 0x7F) {
                if (input_length > 0) {
                    input[--input_length] = '\0';
                    vgacon_putchar('\b');
                    vgacon_putchar(' ');
                    vgacon_putchar('\b');
                }
                continue;
            }
            if (ch >= 0x20 && ch < 0x7F && input_length < SHELL_MAX_CMD_LEN - 1) {
                input[input_length++] = ch;
                input[input_length] = '\0';
                vgacon_putchar(ch);
            }
        }
        if (shell_parse(input, &cmd) == 0) {
            shell_execute(&cmd);
        }
    }
}
