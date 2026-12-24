/* NebulaOS Docs: plain .txt documents in /home/Documents.
 * "# " starts a heading, "- " a bullet, **text** is bold, __text__ underlined, ~~text~~ italic,
 * "+ " numbered, "^ " centred, "> " right aligned. Click the file name to rename. */
#include "docs.h"
#include "../../include/framebuffer.h"
#include "../../include/fs.h"
#include "../../include/string.h"
#include "../../include/ui_font.h"

#define DIR_HOME "/home"
#define DIR_DOCS "/home/Documents"

#define WIN_W 700u
#define WIN_H 460u
#define SIDE_W 160u
#define TEXT_MAX 8192u
#define UNDO_N 12u
#define FILES_MAX 6u
#define LINE_H 22u
#define PAGE_X (SIDE_W + 14u)
#define PAGE_Y 128u
#define PAGE_W (WIN_W - PAGE_X - 14u)
#define PAGE_H 294u
#define TXT_W (PAGE_W - 40u)
#define ROWS ((PAGE_H - 24u) / LINE_H)

#define RGB(r, g, b) framebuffer_rgb(r##u, g##u, b##u)

typedef struct { uint32_t len, cur; char data[TEXT_MAX]; } snap_t;

static int g_open, g_dirty, g_locked;
static uint32_t g_x, g_y;
static char g_text[TEXT_MAX];
static uint32_t g_len, g_cur, g_scroll;
static char g_name[FS_NAME_MAX];
static char g_files[FILES_MAX][FS_NAME_MAX];
static uint32_t g_nfiles;
static const char *g_status = "";

static uint16_t g_start[TEXT_MAX + 2u];
static uint8_t g_bold_at[TEXT_MAX + 2u];   /* bold state where a row starts */
static uint32_t g_rows;

static snap_t g_undo[UNDO_N], g_redo[UNDO_N];
static uint32_t g_nundo, g_nredo;
static int g_burst;                        /* typing run already has a snapshot */
static int g_goal = -1;                    /* column kept by Up / Down */
static int g_renaming;
static char g_newname[32];

/* ---- drawing helpers ---------------------------------------------- */
static void shade(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                  uint32_t color, uint32_t alpha)
{
    uint32_t tx, ty, tw, th, i, j, s;

    if (!framebuffer_target_rect(&tx, &ty, &tw, &th))
        return;
    for (j = y > ty ? y : ty; j < y + h && j < ty + th; ++j)
        for (i = x > tx ? x : tx; i < x + w && i < tx + tw; ++i) {
            uint32_t under = framebuffer_get_pixel(i, j), out = 0u;
            for (s = 0u; s < 24u; s += 8u)
                out |= ((((color >> s) & 0xFFu) * alpha +
                         ((under >> s) & 0xFFu) * (255u - alpha)) / 255u) << s;
            framebuffer_put_pixel(i, j, out);
        }
}

static uint32_t glyph(char c)
{
    return (c >= 32 && c <= 126) ? (uint32_t)(c - 32) : (uint32_t)('?' - 32);
}

static uint32_t cw(char c, int bold)
{
    return (bold ? ui_bold_width : ui_regular_width)[glyph(c)];
}

static int g_slant;

static void put_char(uint32_t x, uint32_t y, char c, int bold, uint32_t color)
{
    uint32_t g = glyph(c), w = cw(c, bold), i, j;
    const uint8_t *a = bold ? ui_bold_alpha + ui_bold_offset[g]
                            : ui_regular_alpha + ui_regular_offset[g];

    for (j = 0u; j < UI_FONT_HEIGHT; ++j)
        for (i = 0u; i < w; ++i)
            if (a[j * w + i])
                shade(x + i + (g_slant ? (UI_FONT_HEIGHT - j) / 5u : 0u), y + j,
                      1u, 1u, color, a[j * w + i]);
}

static void label(uint32_t x, uint32_t y, const char *s, int bold,
                  uint32_t color, uint32_t max)
{
    uint32_t used = 0u;
    for (; *s && used + cw(*s, bold) <= max; ++s) {
        put_char(x + used, y, *s, bold, color);
        used += cw(*s, bold);
    }
}

/* ---- text layout --------------------------------------------------- */
static int stars(uint32_t i)
{
    return i + 1u < g_len && g_text[i] == '*' && g_text[i + 1u] == '*';
}

static int unders(uint32_t i)
{
    return i + 1u < g_len && g_text[i] == '_' && g_text[i + 1u] == '_';
}

static int tildes(uint32_t i)
{
    return i + 1u < g_len && g_text[i] == '~' && g_text[i + 1u] == '~';
}

static void layout(void)
{
    uint32_t i = 0u, row = 0u, w = 0u, space = 0u;
    int bold = 0, head = 0, under = 0, ital = 0;

    g_start[0] = 0u;
    g_bold_at[0] = 0u;
    while (i < g_len) {
        if (i == 0u || g_text[i - 1u] == '\n') {
            head = g_text[i] == '#' && g_text[i + 1u] == ' ';
            bold = under = ital = 0;
        }
        if (g_text[i] == '\n') {
            g_start[++row] = (uint16_t)(i + 1u);
            g_bold_at[row] = 0u;
            w = space = 0u;
            ++i;
            continue;
        }
        if (stars(i) && (i == 0u || g_text[i - 1u] != '*'))
            bold ^= 1;
        if (unders(i) && (i == 0u || g_text[i - 1u] != '_'))
            under ^= 1;
        if (tildes(i) && (i == 0u || g_text[i - 1u] != '~'))
            ital ^= 1;
        w += cw(g_text[i], bold || head);
        if (g_text[i] == ' ')
            space = i + 1u;
        if (w > TXT_W && i > g_start[row]) {
            uint32_t cut = space > g_start[row] && space <= i ? space : i;
            uint32_t k;
            g_start[++row] = (uint16_t)cut;
            g_bold_at[row] = (uint8_t)(bold | (under << 1) | (ital << 2));
            w = 0u;
            for (k = cut; k <= i; ++k)
                w += cw(g_text[k], bold || head);
            space = 0u;
        }
        ++i;
    }
    g_rows = row + 1u;
}

static uint32_t row_of(uint32_t pos)
{
    uint32_t r = g_rows - 1u;
    while (r && g_start[r] > pos)
        --r;
    return r;
}

static void follow_cursor(void)
{
    uint32_t r = row_of(g_cur);
    if (r < g_scroll)
        g_scroll = r;
    if (r >= g_scroll + ROWS)
        g_scroll = r - ROWS + 1u;
}

static int heading_row(uint32_t r)
{
    uint32_t i = g_start[r];
    while (i && g_text[i - 1u] != '\n')
        --i;
    return g_text[i] == '#' && g_text[i + 1u] == ' ';
}

/* how many "+ " lines run up to the one starting at i */
static uint32_t list_number(uint32_t i)
{
    uint32_t n = 1u;
    while (i >= 2u) {
        uint32_t j = i - 1u;
        while (j && g_text[j - 1u] != '\n')
            --j;
        if (g_text[j] != '+' || g_text[j + 1u] != ' ')
            break;
        ++n;
        i = j;
    }
    return n;
}

/* "12." ending where the '+' would */
static void put_number(uint32_t x, uint32_t y, uint32_t n)
{
    char t[6];
    uint32_t i = 5u, w = 0u, k;

    t[i] = '\0';
    t[--i] = '.';
    do {
        t[--i] = (char)('0' + n % 10u);
        n /= 10u;
    } while (n && i);
    for (k = i; t[k]; ++k)
        w += cw(t[k], 0);
    x = x + 9u > w ? x + 9u - w : 0u;
    for (k = i; t[k]; ++k) {
        put_char(x, y, t[k], 0, RGB(196, 150, 255));
        x += cw(t[k], 0);
    }
}

/* x offset of `pos` inside row r; also draws the row when `draw` */
static uint32_t walk_row(uint32_t r, uint32_t pos, int draw, uint32_t px,
                         uint32_t py)
{
    uint32_t i = g_start[r], end = r + 1u < g_rows ? g_start[r + 1u] : g_len;
    uint32_t w = 0u, at = 0u;
    int bold = g_bold_at[r] & 1, under = (g_bold_at[r] >> 1) & 1,
        ital = g_bold_at[r] >> 2, head = heading_row(r);
    int first = i == 0u || g_text[i - 1u] == '\n';
    int bullet = first && g_text[i] == '-' && g_text[i + 1u] == ' ';

    for (; i < end && g_text[i] != '\n'; ++i) {
        int mark;
        if (stars(i) && (i == 0u || g_text[i - 1u] != '*'))
            bold ^= 1;
        if (unders(i) && (i == 0u || g_text[i - 1u] != '_'))
            under ^= 1;
        if (tildes(i) && (i == 0u || g_text[i - 1u] != '~'))
            ital ^= 1;
        mark = (g_text[i] == '~' && (tildes(i) || (i && tildes(i - 1u)))) ||
               (first && i == g_start[r] && g_text[i + 1u] == ' ' &&
                (g_text[i] == '^' || g_text[i] == '>')) ||
               g_text[i] == '*' || (g_text[i] == '_' && (unders(i) ||
               (i && unders(i - 1u)))) || (first && head && i == g_start[r]);
        if (i == pos)
            at = w;
        if (draw) {
            if (bullet && i == g_start[r])
                shade(px + w + 1u, py + 7u, 5u, 5u, RGB(196, 150, 255), 255u);
            else if (first && i == g_start[r] && g_text[i] == '+' &&
                     g_text[i + 1u] == ' ')
                put_number(px + w, py, list_number(i));
            else {
                g_slant = ital && !mark;
                put_char(px + w, py, g_text[i], bold || head,
                         mark ? RGB(120, 105, 165) :
                         head ? RGB(214, 180, 255) : RGB(236, 232, 250));
                g_slant = 0;
            }
            if (under && !mark)
                shade(px + w, py + UI_FONT_HEIGHT, cw(g_text[i], bold || head),
                      1u, RGB(236, 232, 250), 255u);
        }
        w += cw(g_text[i], bold || head);
    }
    return pos >= i ? w : at;
}

/* left margin of a row in a centred or right aligned line */
static uint32_t row_shift(uint32_t r)
{
    uint32_t i = g_start[r], w;
    while (i && g_text[i - 1u] != '\n')
        --i;
    if ((g_text[i] != '^' && g_text[i] != '>') || g_text[i + 1u] != ' ')
        return 0u;
    w = walk_row(r, g_len + 1u, 0, 0u, 0u);
    if (w >= TXT_W)
        return 0u;
    return g_text[i] == '^' ? (TXT_W - w) / 2u : TXT_W - w;
}

/* ---- files --------------------------------------------------------- */
static void make_path(const char *name, char *out)
{
    strcpy(out, DIR_DOCS "/");
    strncpy(out + strlen(out), name, FS_NAME_MAX - 1u);
}

static int is_txt(const char *n)
{
    uint32_t l = (uint32_t)strlen(n);
    return l > 4u && strcmp(n + l - 4u, ".txt") == 0;
}

static void scan(void)
{
    static fs_dirent_t e[64];
    int n = fs_readdir(DIR_DOCS, e, 64), i;

    g_nfiles = 0u;
    for (i = 0; i < n && g_nfiles < FILES_MAX; ++i)
        if (e[i].type != FS_TYPE_DIR && is_txt(e[i].name)) {
            strncpy(g_files[g_nfiles], e[i].name, FS_NAME_MAX - 1u);
            g_files[g_nfiles++][FS_NAME_MAX - 1u] = '\0';
        }
}

static void unique_name(void)
{
    uint32_t n;
    char path[160];
    fs_stat_t st;

    for (n = 1u; n < 1000u; ++n) {
        char *p = g_name + 9;
        strcpy(g_name, "Document-");
        if (n >= 100u)
            *p++ = (char)('0' + n / 100u);
        if (n >= 10u)
            *p++ = (char)('0' + n / 10u % 10u);
        *p++ = (char)('0' + n % 10u);
        strcpy(p, ".txt");
        memset(path, 0, sizeof(path));
        make_path(g_name, path);
        if (fs_stat(path, &st) < 0)
            return;
    }
}

static int save(void)
{
    char path[160] = { 0 };

    if (!g_dirty || g_locked)
        return 0;
    make_path(g_name, path);
    if (fs_write_data(path, g_text, (int)g_len) < 0) {
        g_status = "SAVE FAILED";
        return -1;
    }
    g_dirty = 0;
    g_status = "Saved";
    scan();
    return 0;
}

static void clear_doc(void)
{
    g_len = g_cur = g_scroll = 0u;
    g_text[0] = '\0';
    g_nundo = g_nredo = 0u;
    g_dirty = g_locked = g_burst = g_renaming = 0;
    g_goal = -1;
    g_status = "";
}

static void new_doc(void)
{
    if (save() < 0)
        return;                     /* keep the unsaved text on screen */
    clear_doc();
    unique_name();
}

static void load_doc(const char *name)
{
    char path[160] = { 0 };
    fs_stat_t st;
    int fd, n;

    if (save() < 0)
        return;
    make_path(name, path);
    if (fs_stat(path, &st) < 0 || (fd = fs_open(path)) < 0) {
        g_status = "CANNOT OPEN";
        return;
    }
    clear_doc();
    strncpy(g_name, name, FS_NAME_MAX - 1u);
    while (g_len < TEXT_MAX - 1u &&
           (n = fs_read(fd, g_text + g_len, (int)(TEXT_MAX - 1u - g_len))) > 0)
        g_len += (uint32_t)n;
    (void)fs_close(fd);
    g_text[g_len] = '\0';
    /* never write back a file we could not read completely */
    if (g_len != st.st_size) {
        g_locked = 1;
        g_status = "Read only";
    }
}

/* ---- editing ------------------------------------------------------- */
static void snapshot(snap_t *stack, uint32_t *n)
{
    if (*n == UNDO_N) {
        memmove(stack, stack + 1, (UNDO_N - 1u) * sizeof(*stack));
        --*n;
    }
    stack[*n].len = g_len;
    stack[*n].cur = g_cur;
    memmove(stack[*n].data, g_text, g_len + 1u);
    ++*n;
}

static void restore(const snap_t *s)
{
    g_len = s->len;
    g_cur = s->cur;
    memmove(g_text, s->data, g_len + 1u);
    g_dirty = 1;
    g_status = "";
}

static void undo(int redo)
{
    if (redo && g_nredo) {
        snapshot(g_undo, &g_nundo);
        restore(&g_redo[--g_nredo]);
    } else if (!redo && g_nundo) {
        snapshot(g_redo, &g_nredo);
        restore(&g_undo[--g_nundo]);
    }
    g_burst = 0;
}

static void change(int typing)
{
    if (!typing || !g_burst)
        snapshot(g_undo, &g_nundo);
    g_burst = typing;
    g_nredo = 0u;
    g_dirty = 1;
    g_status = "";
}

static void insert(uint32_t pos, const char *s)
{
    uint32_t n = (uint32_t)strlen(s);
    if (g_len + n >= TEXT_MAX)
        return;
    memmove(g_text + pos + n, g_text + pos, g_len - pos + 1u);
    memmove(g_text + pos, s, n);
    g_len += n;
    if (g_cur >= pos)
        g_cur += n;
}

static void erase(uint32_t pos, uint32_t n)
{
    memmove(g_text + pos, g_text + pos + n, g_len - pos - n + 1u);
    g_len -= n;
    if (g_cur > pos)
        g_cur = g_cur >= pos + n ? g_cur - n : pos;
}

static int strchr_of(const char *set, char c)
{
    while (*set)
        if (*set++ == c)
            return 1;
    return 0;
}

/* add, remove or swap the "# " / "- " prefix of the cursor's line */
static void toggle_prefix(const char *p)
{
    uint32_t i = g_cur;
    int had = 0, same;

    while (i && g_text[i - 1u] != '\n')
        --i;
    if (g_text[i] && strchr_of("#-+^>", g_text[i]) && g_text[i + 1u] == ' ')
        had = 1;
    same = had && g_text[i] == p[0];
    change(0);
    if (had)
        erase(i, 2u);
    if (!same)
        insert(i, p);
}

/* position in row r closest to pixel column dx */
static uint32_t pos_at(uint32_t r, uint32_t dx)
{
    uint32_t k, end = r + 1u < g_rows ? g_start[r + 1u] - 1u : g_len;
    uint32_t shift = row_shift(r);
    dx = dx > shift ? dx - shift : 0u;
    for (k = g_start[r]; k < end; ++k)
        if (walk_row(r, k + 1u, 0, 0u, 0u) > dx)
            break;
    return k;
}

static int move_cursor(char key)
{
    uint32_t r = row_of(g_cur);

    if (key == 0x02) {                                  /* Left */
        if (g_cur)
            --g_cur;
    } else if (key == 0x06) {                           /* Right */
        if (g_cur < g_len)
            ++g_cur;
    } else if (key == 0x10 || key == 0x0E) {            /* Up / Down */
        if (g_goal < 0)
            g_goal = (int)walk_row(r, g_cur, 0, 0u, 0u);
        if (key == 0x10 && r)
            g_cur = pos_at(r - 1u, (uint32_t)g_goal);
        else if (key == 0x0E && r + 1u < g_rows)
            g_cur = pos_at(r + 1u, (uint32_t)g_goal);
        g_burst = 0;
        return 1;
    } else if (key == 0x01) {                           /* Home */
        g_cur = g_start[r];
    } else if (key == 0x05) {                           /* End */
        g_cur = r + 1u < g_rows ? g_start[r + 1u] - 1u : g_len;
    } else {
        return 0;
    }
    g_goal = -1;
    g_burst = 0;
    return 1;
}

static void start_rename(void)
{
    uint32_t n = (uint32_t)strlen(g_name);
    if (g_locked)
        return;
    if (n > 4u)
        n -= 4u;                                        /* hide ".txt" */
    if (n >= sizeof(g_newname))
        n = sizeof(g_newname) - 1u;
    memmove(g_newname, g_name, n);
    g_newname[n] = '\0';
    g_renaming = 1;
}

static void finish_rename(void)
{
    char name[FS_NAME_MAX] = { 0 }, from[160] = { 0 }, to[160] = { 0 };
    fs_stat_t st;

    g_renaming = 0;
    if (!g_newname[0])
        return;
    strcpy(name, g_newname);
    strcpy(name + strlen(name), ".txt");
    if (strcmp(name, g_name) == 0)
        return;
    make_path(name, to);
    make_path(g_name, from);
    if (fs_stat(to, &st) == 0) {
        g_status = "Name is taken";
        return;
    }
    if (fs_stat(from, &st) == 0 && fs_rename(from, to) < 0) {
        g_status = "RENAME FAILED";
        return;
    }
    strcpy(g_name, name);
    g_status = "Renamed";
    scan();
}

static void rename_key(char key)
{
    uint32_t n = (uint32_t)strlen(g_newname);

    if (key == '\n' || key == '\r') {
        finish_rename();
    } else if ((key == '\b' || key == 0x7F) && n) {
        g_newname[n - 1u] = '\0';
    } else if (n + 1u < sizeof(g_newname) && key > 0x20 && key <= 0x7E &&
               key != '/' && key != '\\' && key != '.') {
        g_newname[n] = key;
        g_newname[n + 1u] = '\0';
    }
}

static void use_template(int report)
{
    new_doc();
    if (g_dirty || g_len)
        return;                                 /* the old one did not save */
    strcpy(g_text, report
        ? "^ **Report Title**\n\n# Summary\n\n\n# Details\n- \n- \n\n# Next steps\n+ \n+ \n"
        : "> Date: \n\nDear ,\n\n\n\nBest regards,\n");
    g_len = (uint32_t)strlen(g_text);
    g_dirty = 1;
}

static char g_html[TEXT_MAX * 6u];

static void html(uint32_t *n, const char *t)
{
    while (*t && *n + 1u < sizeof(g_html))
        g_html[(*n)++] = *t++;
}

/* writes <name>.html next to the document */
static void export_html(void)
{
    char name[FS_NAME_MAX] = { 0 }, path[160] = { 0 }, one[2] = { 0, 0 };
    uint32_t i = 0u, n = 0u, l = (uint32_t)strlen(g_name);
    int bold, ital, under;

    html(&n, "<!doctype html>\n<meta charset=\"utf-8\">\n");
    while (i < g_len) {
        const char *open = "<p>", *close = "</p>\n";
        if (g_text[i] && strchr_of("#-+^>", g_text[i]) && g_text[i + 1u] == ' ') {
            if (g_text[i] == '#') {
                open = "<h2>";
                close = "</h2>\n";
            } else if (g_text[i] == '-') {
                open = "<ul><li>";
                close = "</li></ul>\n";
            } else if (g_text[i] == '^') {
                open = "<p style=\"text-align:center\">";
            } else if (g_text[i] == '>') {
                open = "<p style=\"text-align:right\">";
            } else {
                static char ol[32];
                uint32_t v = list_number(i), k = 3u;
                char d[4] = { 0 };
                do {
                    d[--k] = (char)('0' + v % 10u);
                    v /= 10u;
                } while (v && k);
                strcpy(ol, "<ol start=\"");
                strcpy(ol + strlen(ol), d + k);
                strcpy(ol + strlen(ol), "\"><li>");
                open = ol;
                close = "</li></ol>\n";
            }
            i += 2u;
        }
        html(&n, open);
        bold = ital = under = 0;
        while (i < g_len && g_text[i] != '\n') {
            if (stars(i)) {
                bold ^= 1;
                html(&n, bold ? "<b>" : "</b>");
                i += 2u;
            } else if (tildes(i)) {
                ital ^= 1;
                html(&n, ital ? "<i>" : "</i>");
                i += 2u;
            } else if (unders(i)) {
                under ^= 1;
                html(&n, under ? "<u>" : "</u>");
                i += 2u;
            } else {
                one[0] = g_text[i++];
                html(&n, one[0] == '<' ? "&lt;" : one[0] == '>' ? "&gt;" :
                         one[0] == '&' ? "&amp;" : one);
            }
        }
        html(&n, close);
        ++i;
    }
    if (l > 4u)
        l -= 4u;
    if (l > FS_NAME_MAX - 6u)
        l = FS_NAME_MAX - 6u;
    memmove(name, g_name, l);
    strcpy(name + l, ".html");
    make_path(name, path);
    g_status = fs_write_data(path, g_html, (int)n) < 0 ? "EXPORT FAILED"
                                                       : "Exported HTML";
}

/* ---- window -------------------------------------------------------- */
static const char *const TOOL[7] = { "Undo", "Redo", "B", "Heading", "List", "Save", "U" };
static const uint32_t TOOL_X[7] = { 0u, 62u, 124u, 166u, 250u, 320u, 382u };
static const uint32_t TOOL_W[7] = { 58u, 58u, 36u, 80u, 58u, 58u, 36u };

static const char *const TOOL2[4] = { "Italic", "Center", "Right", "1. List" };

void docs_draw(void)
{
    uint32_t x = g_x, y = g_y, i, r, words = 0u, n;
    char count[24] = "Words: ", *p = count + 7;
    char digits[8];
    int in = 0;

    if (!g_open || !framebuffer_is_available())
        return;
    layout();

    shade(x, y, WIN_W, WIN_H, RGB(22, 13, 48), 185u);
    framebuffer_fill_rect(x, y, WIN_W, 1u, RGB(150, 90, 255));
    framebuffer_fill_rect(x, y + WIN_H - 1u, WIN_W, 1u, RGB(150, 90, 255));
    framebuffer_fill_rect(x, y, 1u, WIN_H, RGB(150, 90, 255));
    framebuffer_fill_rect(x + WIN_W - 1u, y, 1u, WIN_H, RGB(150, 90, 255));
    framebuffer_fill_rect(x + 1u, y + 40u, WIN_W - 2u, 1u, RGB(86, 66, 140));
    framebuffer_fill_rect(x + SIDE_W, y + 41u, 1u, WIN_H - 74u, RGB(86, 66, 140));
    framebuffer_fill_rect(x + 1u, y + WIN_H - 33u, WIN_W - 2u, 1u, RGB(86, 66, 140));

    label(x + 16u, y + 12u, "NebulaOS", 1, RGB(232, 225, 255), 100u);
    label(x + 270u, y + 12u, "NEBULA / DOCS", 1, RGB(196, 180, 235), 200u);
    framebuffer_fill_rect(x + WIN_W - 64u, y + 21u, 12u, 2u, RGB(255, 255, 255));
    label(x + WIN_W - 24u, y + 12u, "X", 1, RGB(255, 255, 255), 16u);

    shade(x + 10u, y + 52u, SIDE_W - 20u, 30u, RGB(120, 50, 220), 210u);
    label(x + 22u, y + 59u, "+ New Doc", 1, RGB(255, 255, 255), 120u);
    label(x + 16u, y + 96u, "DOCUMENTS", 0, RGB(150, 140, 185), 130u);
    for (i = 0u; i < g_nfiles; ++i) {
        if (strcmp(g_files[i], g_name) == 0)
            shade(x + 10u, y + 118u + i * 28u, SIDE_W - 20u, 26u,
                  RGB(92, 62, 160), 180u);
        label(x + 18u, y + 123u + i * 28u, g_files[i], 0,
              RGB(232, 225, 255), SIDE_W - 32u);
    }

    for (i = 0u; i < 7u; ++i) {
        uint32_t bx = x + PAGE_X + TOOL_X[i];
        shade(bx, y + 52u, TOOL_W[i], 30u, RGB(60, 40, 110), 170u);
        label(bx + 9u, y + 59u, TOOL[i], i == 2u, RGB(255, 255, 255), TOOL_W[i] - 10u);
    }

    for (i = 0u; i < 4u; ++i) {
        uint32_t bx = x + PAGE_X + i * 80u;
        shade(bx, y + 88u, 74u, 30u, RGB(60, 40, 110), 170u);
        label(bx + 10u, y + 95u, TOOL2[i], 0, RGB(255, 255, 255), 62u);
    }

    label(x + 16u, y + 292u, "TEMPLATES", 0, RGB(150, 140, 185), 130u);
    for (i = 0u; i < 3u; ++i) {
        static const char *const SIDE[3] = { "Letter", "Report", "Export HTML" };
        uint32_t by = y + (i == 2u ? 384u : 312u + i * 32u);
        shade(x + 10u, by, SIDE_W - 20u, 28u, RGB(60, 40, 110), 170u);
        label(x + 20u, by + 6u, SIDE[i], 0, RGB(232, 225, 255), 120u);
    }

    shade(x + PAGE_X, y + PAGE_Y, PAGE_W, PAGE_H, RGB(40, 30, 70), 120u);
    for (r = g_scroll; r < g_rows && r < g_scroll + ROWS; ++r)
        (void)walk_row(r, 0u, 1, x + PAGE_X + 20u + row_shift(r),
                       y + PAGE_Y + 12u + (r - g_scroll) * LINE_H);
    r = row_of(g_cur);
    if (!g_locked && r >= g_scroll && r < g_scroll + ROWS)
        framebuffer_fill_rect(x + PAGE_X + 20u + row_shift(r) + walk_row(r, g_cur, 0, 0u, 0u),
                              y + PAGE_Y + 12u + (r - g_scroll) * LINE_H,
                              2u, UI_FONT_HEIGHT, RGB(190, 130, 255));

    for (i = 0u; i < g_len; ++i) {
        int word = g_text[i] != ' ' && g_text[i] != '\n' && g_text[i] != '#' &&
                   g_text[i] != '-' && g_text[i] != '*' &&
                   !strchr_of("+^>~_", g_text[i]);
        if (word && !in) {
            ++words;
            in = 1;
        } else if (g_text[i] == ' ' || g_text[i] == '\n') {
            in = 0;
        }
    }
    n = 0u;
    do {
        digits[n++] = (char)('0' + words % 10u);
        words /= 10u;
    } while (words);
    while (n)
        *p++ = digits[--n];
    *p = '\0';
    label(x + 16u, y + WIN_H - 25u, count, 0, RGB(170, 160, 200), 130u);
    if (g_renaming) {
        shade(x + PAGE_X - 4u, y + WIN_H - 29u, 248u, 24u, RGB(92, 62, 160), 220u);
        label(x + PAGE_X, y + WIN_H - 25u, g_newname, 0, RGB(255, 255, 255), 230u);
        label(x + PAGE_X + 260u, y + WIN_H - 25u, "Enter to rename", 0,
              RGB(196, 150, 255), 200u);
    } else {
        label(x + PAGE_X, y + WIN_H - 25u, g_name, 0, RGB(170, 160, 200), 240u);
    }
    if (!g_renaming)
    label(x + PAGE_X + 260u, y + WIN_H - 25u,
          g_dirty && !*g_status ? "Not saved" : g_status, 0,
          RGB(196, 150, 255), 200u);
}

int docs_open(void)
{
    fs_stat_t st;

    if (g_open)
        return 0;
    if (!framebuffer_is_available() || framebuffer_get_width() < WIN_W ||
        framebuffer_get_height() < WIN_H)
        return -1;
    if ((fs_stat(DIR_HOME, &st) < 0 && fs_mkdir(DIR_HOME) < 0) ||
        (fs_stat(DIR_DOCS, &st) < 0 && fs_mkdir(DIR_DOCS) < 0))
        return -1;
    scan();
    if (!g_dirty) {                 /* keep text whose save failed */
        clear_doc();
        unique_name();
    }
    g_x = (framebuffer_get_width() - WIN_W) / 2u;
    g_y = (framebuffer_get_height() - WIN_H) / 2u;
    g_open = 1;
    layout();
    return 0;
}

int docs_is_open(void) { return g_open; }

void docs_close(void)
{
    if (!g_open)
        return;
    (void)save();
    g_open = 0;
}

void docs_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    *x = g_x;
    *y = g_y;
    *w = WIN_W;
    *h = WIN_H;
}

void docs_set_pos(uint32_t x, uint32_t y)
{
    g_x = x;
    g_y = y;
}

void docs_handle_key(char key)
{
    char one[2] = { key, 0 };

    if (!g_open)
        return;
    if (g_renaming) {
        rename_key(key);
        return;
    }
    if (move_cursor(key)) {
        follow_cursor();
        return;
    }
    g_goal = -1;
    if (key == 0x13) {                                  /* Ctrl+S */
        (void)save();
    } else if (key == 0x17) {                           /* Ctrl+W */
        new_doc();
    } else if (key == 0x15 || key == 0x04) {            /* scroll */
        if (key == 0x15 && g_scroll)
            --g_scroll;
        else if (key == 0x04 && g_scroll + ROWS < g_rows)
            ++g_scroll;
        return;
    } else if (g_locked) {
        return;
    } else if (key == 0x1A || key == 0x19) {            /* Ctrl+Z / Y */
        undo(key == 0x19);
    } else if (key == 0x14 || key == 0x12 || key == 0x0B) {            /* Ctrl+T bold, Ctrl+R line */
        change(0);
        insert(g_cur, key == 0x14 ? "****" : key == 0x12 ? "____" : "~~~~");
        if (g_cur >= 2u)
            g_cur -= 2u;
    } else if (key == 0x7F) {                           /* Delete */
        if (g_cur >= g_len)
            return;
        change(0);
        erase(g_cur, 1u);
    } else if (key == '\b') {
        if (!g_cur)
            return;
        change(1);
        erase(g_cur - 1u, 1u);
    } else if (key == '\n' || key == '\r') {
        change(0);
        insert(g_cur, "\n");
    } else if (key >= 0x20 && key <= 0x7E) {
        change(key != ' ');
        insert(g_cur, one);
    } else {
        return;
    }
    layout();
    follow_cursor();
}

void docs_handle_click(uint32_t px, uint32_t py)
{
    uint32_t x, y, i;

    if (!g_open || px < g_x || py < g_y)
        return;
    x = px - g_x;
    y = py - g_y;
    g_goal = -1;
    if (y >= WIN_H - 32u && x >= PAGE_X && x < PAGE_X + 250u) {
        start_rename();
        return;
    }
    g_renaming = 0;
    if (x < SIDE_W) {
        if (y >= 52u && y < 82u)
            new_doc();
        else if (y >= 118u && (i = (y - 118u) / 28u) < g_nfiles)
            load_doc(g_files[i]);
        else if (y >= 312u && y < 340u)
            use_template(0);
        else if (y >= 344u && y < 372u)
            use_template(1);
        else if (y >= 384u && y < 412u)
            export_html();
    } else if (y >= 52u && y < 82u) {
        for (i = 0u; i < 7u; ++i)
            if (x >= PAGE_X + TOOL_X[i] && x < PAGE_X + TOOL_X[i] + TOOL_W[i])
                break;
        if (i == 5u)
            (void)save();
        else if (i < 7u && !g_locked) {
            if (i < 2u)
                undo((int)i);
            else if (i == 2u)
                docs_handle_key(0x14);
            else if (i == 6u)
                docs_handle_key(0x12);
            else
                toggle_prefix(i == 3u ? "# " : "- ");
        }
    } else if (y >= 88u && y < 118u) {
        if (x >= PAGE_X && (x - PAGE_X) % 80u < 74u && !g_locked) {
            i = (x - PAGE_X) / 80u;
            if (i == 0u)
                docs_handle_key(0x0B);
            else if (i < 4u)
                toggle_prefix(i == 1u ? "^ " : i == 2u ? "> " : "+ ");
        }
    } else if (y >= PAGE_Y + 12u && y < PAGE_Y + PAGE_H && x >= PAGE_X) {
        uint32_t r = g_scroll + (y - PAGE_Y - 12u) / LINE_H;
        if (r >= g_rows)
            r = g_rows - 1u;
        g_cur = pos_at(r, x > PAGE_X + 20u ? x - PAGE_X - 20u : 0u);
        g_burst = 0;
    }
    layout();
    follow_cursor();
}
