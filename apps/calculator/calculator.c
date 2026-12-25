/* NebulaOS Calculator: fixed point, 4 decimals, no FPU and no libgcc. */
#include "calculator.h"
#include "../../include/framebuffer.h"
#include "../../include/fs.h"

#define SCALE 10000u
#define LIMIT 10000000000000000ull        /* 10^12 units */
#define WIN_W 600u
#define WIN_H 440u
#define SIDE_W 150u
#define KW 102u
#define KH 40u
#define KX 162u
#define KY 188u
#define FY 140u             /* mode keys */
#define STEP_X 108u
#define STEP_Y 44u
#define HIST 4u

#define RGB(r, g, b) framebuffer_rgb(r##u, g##u, b##u)

typedef long long num_t;

/* 'B' backspace, 'N' +/- */
static const char KEYS[5][4] = {
    { 'C', 'B', '%', '/' },
    { '7', '8', '9', '*' },
    { '4', '5', '6', '-' },
    { '1', '2', '3', '+' },
    { 'N', '0', '.', '=' }
};

static int g_open, g_new, g_error;
static int g_mode;
static const char *const MODE_NAME[4] = {
    "STANDARD", "SCIENTIFIC", "PROGRAMMER", "CONVERTER"
};
static const char *const FN_NAME[4][4] = {
    { "SQR", "SQRT", "1/X", "CE" },
    { "SIN", "COS", "POW", "FACT" },
    { "AND", "OR", "XOR", "SHL" },
    { "KM-MI", "KG-LB", "C-F", "M-FT" }
};
static uint32_t g_x, g_y;
static int g_frac;                 /* -1: no dot typed, else decimals typed */
static int g_neg;                  /* sign of the number being typed */
static num_t g_value, g_acc;
static char g_op;
static char g_expr[64];
static char g_hist[HIST][96];
static uint32_t g_nhist;
static void history_save(void);

/* 64-bit division without libgcc */
static unsigned long long udiv(unsigned long long n, unsigned long long d,
                               unsigned long long *rem)
{
    unsigned long long q = 0u, r = 0u;
    int i;
    for (i = 63; i >= 0; --i) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) {
            r -= d;
            q |= 1ull << i;
        }
    }
    if (rem)
        *rem = r;
    return q;
}

static unsigned long long mag(num_t v)
{
    return v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v;
}

static char *put(char *out, char *end, const char *s)
{
    while (*s && out < end)
        *out++ = *s++;
    *out = '\0';
    return out;
}

/* 12,345.5 ; `frac` >= 0 keeps that many decimals while typing */
static void format(num_t v, int neg, int frac, char *out)
{
    char tmp[40];
    unsigned long long whole, part, digit;
    uint32_t n = 0u, i = 0u, j = 0u;
    char dec[4];
    int k, len;

    whole = udiv(mag(v), SCALE, &part);
    for (k = 3; k >= 0; --k) {
        part = udiv(part, 10u, &digit);
        dec[k] = (char)('0' + digit);
    }
    len = frac;
    if (len < 0) {
        len = 4;
        while (len && dec[len - 1] == '0')
            --len;
    }
    do {
        if (i && i % 3u == 0u)
            tmp[n++] = ',';
        whole = udiv(whole, 10u, &digit);
        tmp[n++] = (char)('0' + digit);
        ++i;
    } while (whole);
    if (neg)
        out[j++] = '-';
    while (n)
        out[j++] = tmp[--n];
    if (len || frac == 0)
        out[j++] = '.';
    for (k = 0; k < len; ++k)
        out[j++] = dec[k];
    out[j] = '\0';
}

/* the font lacks = , and *, so draw those here */
static uint32_t text_w(const char *s, uint32_t sc)
{
    uint32_t n = 0u;
    while (s[n])
        ++n;
    return n * 6u * sc;
}

static void text(uint32_t x, uint32_t y, const char *s, uint32_t sc, uint32_t c)
{
    char one[2] = { 0, 0 };
    uint32_t i;

    for (; *s; ++s, x += 6u * sc) {
        if (*s == '=') {
            framebuffer_fill_rect(x, y + 2u * sc, 5u * sc, sc, c);
            framebuffer_fill_rect(x, y + 4u * sc, 5u * sc, sc, c);
        } else if (*s == ',') {
            framebuffer_fill_rect(x + 2u * sc, y + 5u * sc, sc, 2u * sc, c);
        } else if (*s == '*') {
            for (i = 0u; i < 5u; ++i) {
                framebuffer_fill_rect(x + i * sc, y + (i + 1u) * sc, sc, sc, c);
                framebuffer_fill_rect(x + (4u - i) * sc, y + (i + 1u) * sc, sc, sc, c);
            }
        } else {
            one[0] = *s;
            framebuffer_draw_text(x, y, one, sc, c);
        }
    }
}

/* blend over what the compositor already painted */
static void shade(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                  uint32_t color, uint32_t alpha)
{
    uint32_t tx, ty, tw, th, i, j, shift;

    if (!framebuffer_target_rect(&tx, &ty, &tw, &th))
        return;
    for (j = y > ty ? y : ty; j < y + h && j < ty + th; ++j)
        for (i = x > tx ? x : tx; i < x + w && i < tx + tw; ++i) {
            uint32_t under = framebuffer_get_pixel(i, j), out = 0u;
            for (shift = 0u; shift < 24u; shift += 8u)
                out |= ((((color >> shift) & 0xFFu) * alpha +
                         ((under >> shift) & 0xFFu) * (255u - alpha)) / 255u) << shift;
            framebuffer_put_pixel(i, j, out);
        }
}

/* translucent box with a 1 px border and cut corners */
static void box(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                uint32_t fill, uint32_t edge, uint32_t alpha)
{
    framebuffer_fill_rect(x + 3u, y, w - 6u, 1u, edge);
    framebuffer_fill_rect(x + 3u, y + h - 1u, w - 6u, 1u, edge);
    framebuffer_fill_rect(x, y + 3u, 1u, h - 6u, edge);
    framebuffer_fill_rect(x + w - 1u, y + 3u, 1u, h - 6u, edge);
    framebuffer_fill_rect(x + 1u, y + 1u, 2u, 2u, edge);
    framebuffer_fill_rect(x + w - 3u, y + 1u, 2u, 2u, edge);
    framebuffer_fill_rect(x + 1u, y + h - 3u, 2u, 2u, edge);
    framebuffer_fill_rect(x + w - 3u, y + h - 3u, 2u, 2u, edge);
    shade(x + 3u, y + 1u, w - 6u, h - 2u, fill, alpha);
    shade(x + 1u, y + 3u, 2u, h - 6u, fill, alpha);
    shade(x + w - 3u, y + 3u, 2u, h - 6u, fill, alpha);
}

static void origin(uint32_t *x, uint32_t *y)
{
    *x = g_x;
    *y = g_y;
}

static void draw_display(void)
{
    uint32_t x, y, w, sc;
    char num[48];

    origin(&x, &y);
    box(x + KX, y + 52u, 426u, 76u, RGB(30, 18, 62), RGB(86, 66, 140), 120u);
    if (g_mode == 2 && !g_error) {
        /* integer part in hex and binary (low 32 / 16 bits) */
        uint32_t v = (uint32_t)(long long)udiv(mag(g_value), SCALE, 0), i;
        char hex[16] = "HEX ", bin[24] = "BIN ";
        if (g_value < 0)
            v = 0u - v;
        for (i = 0u; i < 8u; ++i)
            hex[4u + i] = "0123456789ABCDEF"[(v >> (28u - 4u * i)) & 15u];
        for (i = 0u; i < 16u; ++i)
            bin[4u + i] = (char)('0' + ((v >> (15u - i)) & 1u));
        hex[12] = bin[20] = '\0';
        text(x + KX + 10u, y + 62u, hex, 1u, RGB(196, 150, 255));
        text(x + KX + 10u, y + 76u, bin, 1u, RGB(196, 150, 255));
    }
    w = text_w(g_expr, 1u);
    text(x + KX + 414u - w, y + 62u, g_expr, 1u, RGB(170, 160, 200));
    if (g_error)
        put(num, num + 47, "ERROR");
    else if (g_new || g_frac < 0)
        format(g_value, g_value < 0, -1, num);
    else
        format(g_value, g_neg, g_frac, num);
    sc = text_w(num, 4u) <= 400u ? 4u : 3u;
    text(x + KX + 414u - text_w(num, sc), y + 88u, num, sc, RGB(255, 255, 255));
}

static void draw_history(void)
{
    uint32_t x, y, i;

    origin(&x, &y);
    for (i = 0u; i < 4u; ++i) {
        if ((int)i == g_mode)
            shade(x + 8u, y + 54u + i * 30u, SIDE_W - 16u, 26u, RGB(132, 60, 235), 200u);
        text(x + 16u, y + 64u + i * 30u, MODE_NAME[i], 1u, RGB(232, 225, 255));
    }
    text(x + 16u, y + 190u, "HISTORY", 1u, RGB(150, 140, 185));
    for (i = 0u; i < g_nhist; ++i) {
        char line[96];
        char *split = line;
        uint32_t ly = y + 208u + i * 40u;
        put(line, line + 95, g_hist[i]);
        while (*split && *split != '=')
            ++split;
        text(x + 10u, ly + 14u, split, 1u, RGB(232, 225, 255));
        *split = '\0';
        line[23] = '\0';
        text(x + 10u, ly, line, 1u, RGB(150, 140, 185));
    }
}

void calculator_draw(void)
{
    uint32_t x, y, r, c;

    if (!g_open || !framebuffer_is_available())
        return;
    origin(&x, &y);
    box(x, y, WIN_W, WIN_H, RGB(22, 13, 48), RGB(150, 90, 255), 175u);
    text(x + 16u, y + 16u, "NEBULAOS", 2u, RGB(232, 225, 255));
    text(x + 200u, y + 16u, "CALCULATOR", 2u, RGB(196, 180, 235));
    text(x + WIN_W - 26u, y + 13u, "X", 2u, RGB(255, 255, 255));
    framebuffer_fill_rect(x + WIN_W - 64u, y + 22u, 12u, 2u, RGB(255, 255, 255));
    framebuffer_fill_rect(x + 2u, y + 44u, WIN_W - 4u, 1u, RGB(86, 66, 140));
    framebuffer_fill_rect(x + SIDE_W, y + 45u, 1u, WIN_H - 78u, RGB(86, 66, 140));
    framebuffer_fill_rect(x + 2u, y + WIN_H - 34u, WIN_W - 4u, 1u, RGB(86, 66, 140));
    text(x + 16u, y + WIN_H - 20u, MODE_NAME[g_mode], 1u, RGB(170, 160, 200));
    for (c = 0u; c < 4u; ++c) {
        const char *n = FN_NAME[g_mode][c];
        uint32_t bx = x + KX + c * STEP_X;
        box(bx, y + FY, KW, KH, RGB(60, 40, 110), RGB(130, 100, 200), 150u);
        text(bx + (KW - text_w(n, 2u)) / 2u + 1u, y + FY + 13u, n, 2u,
             RGB(255, 255, 255));
    }
    draw_history();
    draw_display();
    for (r = 0u; r < 5u; ++r)
        for (c = 0u; c < 4u; ++c) {
            uint32_t bx = x + KX + c * STEP_X, by = y + KY + r * STEP_Y;
            uint32_t fill = RGB(42, 28, 80), edge = RGB(92, 72, 148);
            char k = KEYS[r][c];
            char label[4] = { k, 0, 0, 0 };

            if (c == 3u) {
                fill = RGB(52, 30, 104);
                edge = RGB(160, 105, 255);
            }
            if (k == '=')
                fill = RGB(132, 60, 235);
            box(bx, by, KW, KH, fill, edge, k == '=' ? 230u : 140u);
            if (k == 'B')
                put(label, label + 3, "DEL");
            else if (k == 'N')
                put(label, label + 3, "+/-");
            if (k == '/') {               /* division sign */
                framebuffer_fill_rect(bx + 42u, by + 19u, 18u, 3u, RGB(255, 255, 255));
                framebuffer_fill_rect(bx + 49u, by + 11u, 4u, 4u, RGB(255, 255, 255));
                framebuffer_fill_rect(bx + 49u, by + 26u, 4u, 4u, RGB(255, 255, 255));
                continue;
            }
            text(bx + (KW - text_w(label, 3u)) / 2u + 1u, by + 10u, label, 3u,
                 c == 3u || r ? RGB(255, 255, 255) : RGB(196, 150, 255));
        }
}

static void reset(void)
{
    g_value = g_acc = 0;
    g_op = 0;
    g_new = 0;
    g_error = 0;
    g_neg = 0;
    g_frac = -1;
    g_expr[0] = '\0';
}

static void op_text(char k, char *out)
{
    const char *s = k == '^' ? " POW " : k == '&' ? " AND " :
                    k == '|' ? " OR " : k == 'x' ? " XOR " : 0;
    char one[4] = { ' ', k, ' ', 0 };
    put(out, out + 5, s ? s : one);
}

/* a * b / SCALE */
static int mul(num_t a, num_t b, num_t *out)
{
    unsigned long long ua = mag(a), ub = mag(b), whole, part, hi, lo;

    whole = udiv(ua, SCALE, &part);
    if (__builtin_mul_overflow(whole, ub, &hi) ||
        __builtin_mul_overflow(part, ub, &lo))
        return -1;
    lo = udiv(lo, SCALE, 0);
    if (hi >= LIMIT || lo >= LIMIT || hi + lo >= LIMIT)
        return -1;
    *out = (a < 0) != (b < 0) ? -(num_t)(hi + lo) : (num_t)(hi + lo);
    return 0;
}

/* a * SCALE / b, by long division */
static int divide(num_t a, num_t b, num_t *out)
{
    unsigned long long ub = mag(b), q, r;
    int i;

    if (!ub)
        return -1;
    q = udiv(mag(a), ub, &r);
    for (i = 0; i < 4; ++i) {
        unsigned long long d;
        if (q >= LIMIT)
            return -1;
        d = udiv(r * 10u, ub, &r);
        q = q * 10u + d;
    }
    if (q >= LIMIT)
        return -1;
    *out = (a < 0) != (b < 0) ? -(num_t)q : (num_t)q;
    return 0;
}

static void press(char k);

static unsigned long long isqrt(unsigned long long n)
{
    unsigned long long root = 0u, bit = 1ull << 62;
    while (bit > n)
        bit >>= 2;
    while (bit) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}

/* sine of an angle in degrees, both fixed point */
static num_t sine(num_t deg, unsigned shift)
{
    unsigned long long a, x, term, sum, m;
    int neg = deg < 0, i;

    (void)udiv(mag(deg), 360u * SCALE, &a);
    if (neg && a)
        a = 360u * SCALE - a;
    (void)udiv(a + shift * SCALE, 360u * SCALE, &a);
    neg = a >= 180u * SCALE;
    if (neg)
        a -= 180u * SCALE;
    if (a > 90u * SCALE)
        a = 180u * SCALE - a;
    x = udiv(a * 17453293ull, SCALE, 0);          /* radians * 1e9 */
    term = sum = x;
    for (i = 2; i < 14; i += 2) {
        term = udiv(term * x, 1000000000u, 0);
        term = udiv(term * x, 1000000000u, 0);
        term = udiv(term, (unsigned)(i * (i + 1)), 0);
        if (i & 2)
            sum -= term;
        else
            sum += term;
    }
    m = udiv(sum + 50000u, 100000u, 0);
    return neg ? -(num_t)m : (num_t)m;
}

/* v * n / d */
static num_t ratio(num_t v, unsigned n, unsigned d)
{
    unsigned long long rem, q = udiv(mag(v), d, &rem);
    q = q * n + udiv(rem * n, d, 0);
    return v < 0 ? -(num_t)q : (num_t)q;
}

/* a whole power, |exponent| <= 64 */
static int power(num_t a, num_t b, num_t *out)
{
    unsigned long long rem, n = udiv(mag(b), SCALE, &rem);
    num_t p = SCALE;

    if (rem || n > 64u)
        return -1;
    while (n--)
        if (mul(p, a, &p))
            return -1;
    if (b < 0)
        return divide(SCALE, p, out);
    *out = p;
    return 0;
}

/* the one-value keys */
static void unary(const char *name)
{
    num_t v = g_value, out = 0;
    unsigned long long rem, n;
    char num[48];
    char *p, *end = g_expr + sizeof(g_expr) - 1;
    int bad = 0;

    format(v, v < 0, -1, num);
    if (name == FN_NAME[0][0]) {
        bad = mul(v, v, &out);
    } else if (name == FN_NAME[0][1]) {
        bad = v < 0;
        if (!bad)
            out = (num_t)((unsigned long long)v < 1000000000000000ull
                          ? isqrt((unsigned long long)v * SCALE)
                          : isqrt((unsigned long long)v) * 100u);
    } else if (name == FN_NAME[0][2]) {
        bad = divide(SCALE, v, &out);
    } else if (name == FN_NAME[1][0]) {
        out = sine(v, 0u);
    } else if (name == FN_NAME[1][1]) {
        out = sine(v, 90u);
    } else if (name == FN_NAME[1][3]) {
        n = udiv(mag(v), SCALE, &rem);
        bad = v < 0 || rem || n > 14u;
        if (!bad)
            for (out = SCALE; n > 1u; --n)
                out *= (num_t)n;
    } else if (name == FN_NAME[2][3]) {
        out = v * 2;
    } else if (name == FN_NAME[3][0]) {
        out = ratio(v, 621371u, 1000000u);
    } else if (name == FN_NAME[3][1]) {
        out = ratio(v, 220462u, 100000u);
    } else if (name == FN_NAME[3][2]) {
        out = ratio(v, 9u, 5u) + 32 * (num_t)SCALE;
    } else {
        out = ratio(v, 328084u, 100000u);
    }
    if (bad || mag(out) >= LIMIT) {
        g_error = 1;
        return;
    }
    p = put(g_expr, end, name);
    p = put(p, end, " ");
    p = put(p, end, num);
    g_value = out;
    g_new = 1;
    g_frac = -1;
}

static void function_key(int i)
{
    const char *name = FN_NAME[g_mode][i];
    char op = 0;

    if (g_error)
        return;
    if (g_mode == 0 && i == 3) {             /* CE: clear the entry only */
        g_value = 0;
        g_frac = -1;
        g_neg = 0;
        g_new = 0;
    } else if (g_mode == 1 && i == 2) {
        op = '^';
    } else if (g_mode == 2 && i < 3) {
        op = i == 0 ? '&' : (i == 1 ? '|' : 'x');
    } else {
        unary(name);
    }
    if (op)
        press(op);
}

static void equals(void)
{
    num_t out = 0;
    char left[48], right[48], op[6] = { ' ', g_op, ' ', 0 };
    char *p = g_expr, *end = g_expr + sizeof(g_expr) - 1;
    int bad = 0;
    uint32_t i;

    op_text(g_op, op);
    format(g_acc, g_acc < 0, -1, left);
    format(g_value, g_value < 0, -1, right);
    if (g_op == '+')
        out = g_acc + g_value;
    else if (g_op == '-')
        out = g_acc - g_value;
    else if (g_op == '*')
        bad = mul(g_acc, g_value, &out);
    else if (g_op == '/')
        bad = divide(g_acc, g_value, &out);
    else if (g_op == '^')
        bad = power(g_acc, g_value, &out);
    else {
        long long a = (long long)udiv(mag(g_acc), SCALE, 0);
        long long b = (long long)udiv(mag(g_value), SCALE, 0);
        long long v;
        if (g_acc < 0)
            a = -a;
        if (g_value < 0)
            b = -b;
        v = g_op == '&' ? (a & b) : (g_op == '|' ? (a | b) : (a ^ b));
        out = v * (long long)SCALE;
    }
    if (bad || mag(out) >= LIMIT) {
        g_error = 1;
        return;
    }
    p = put(p, end, left);
    p = put(p, end, op);
    p = put(p, end, right);
    put(p, end, " =");

    for (i = HIST - 1u; i > 0u; --i)
        put(g_hist[i], g_hist[i] + 95, g_hist[i - 1u]);
    format(out, out < 0, -1, left);
    p = put(g_hist[0], g_hist[0] + 95, g_expr);
    p[-1] = '=';
    put(p, g_hist[0] + 95, left);
    if (g_nhist < HIST)
        ++g_nhist;
    history_save();
    g_value = out;
}

static void press(char k)
{
    if (k == 'C') {
        reset();
    } else if (g_error) {
        return;
    } else if ((k >= '0' && k <= '9') || k == '.') {
        unsigned long long v, step = SCALE;
        int i;
        if (g_new) {
            g_value = 0;
            g_frac = -1;
            g_neg = 0;
            g_new = 0;
            if (!g_op)
                g_expr[0] = '\0';
        }
        if (k == '.') {
            if (g_frac < 0)
                g_frac = 0;
        } else {
            v = mag(g_value);
            if (g_frac < 0) {
                v = v * 10u + (unsigned)(k - '0') * SCALE;
            } else if (g_frac < 4) {
                for (i = 0; i <= g_frac; ++i)
                    step = udiv(step, 10u, 0);
                v += (unsigned)(k - '0') * step;
                if (v < LIMIT)
                    ++g_frac;
            }
            if (v < LIMIT)
                g_value = g_neg ? -(num_t)v : (num_t)v;
        }
    } else if (k == 'N') {
        g_value = -g_value;
        g_neg = !g_neg;
    } else if (k == 'B') {
        if (!g_new) {
            unsigned long long v = mag(g_value), unit = SCALE;
            int i;
            if (g_frac < 0) {
                v = udiv(v, 10u * SCALE, 0) * SCALE;
            } else if (g_frac == 0) {
                g_frac = -1;
            } else {
                --g_frac;
                for (i = 0; i < g_frac; ++i)
                    unit = udiv(unit, 10u, 0);
                v = udiv(v, unit, 0) * unit;
            }
            g_value = g_neg ? -(num_t)v : (num_t)v;
        }
    } else if (k == '%') {
        num_t pct = 0;
        /* 200 + 10% means 10% of 200 */
        if (g_op == '+' || g_op == '-') {
            if (mul(g_acc, g_value, &pct)) {
                g_error = 1;
            }
        } else {
            pct = g_value;
        }
        g_neg = pct < 0;
        g_value = (num_t)udiv(mag(pct), 100u, 0);
        if (g_neg)
            g_value = -g_value;
        g_frac = -1;
        g_new = 0;
    } else if (k == '+' || k == '-' || k == '*' || k == '/' ||
               k == '^' || k == '&' || k == '|' || k == 'x') {
        char op[6];
        op_text(k, op);
        if (g_op && !g_new)
            equals();
        g_acc = g_value;
        g_op = k;
        g_new = 1;
        format(g_acc, g_acc < 0, -1, g_expr);
        put(g_expr + text_w(g_expr, 1u) / 6u, g_expr + sizeof(g_expr) - 1, op);
    } else if (k == '=') {
        if (g_op) {
            equals();
        }
        g_op = 0;
        g_new = 1;
    }
}

#define HIST_FILE "/etc/nebula/calc.hist"

/* one result per line, newest first */
static void history_save(void)
{
    static char buf[HIST * 97u];
    uint32_t i, n = 0u;
    const char *p;

    for (i = 0u; i < g_nhist; ++i) {
        for (p = g_hist[i]; *p; ++p)
            buf[n++] = *p;
        buf[n++] = '\n';
    }
    (void)fs_mkdir("/etc");
    (void)fs_mkdir("/etc/nebula");
    (void)fs_write_data(HIST_FILE, buf, (int)n);
}

static void history_load(void)
{
    static char buf[HIST * 97u];
    static int loaded;
    uint32_t len = 0u;
    int fd, n, i;

    if (loaded)
        return;
    loaded = 1;
    fd = fs_open(HIST_FILE);
    if (fd < 0)
        return;
    n = fs_read(fd, buf, (int)sizeof(buf));
    (void)fs_close(fd);
    for (i = 0; i < n && g_nhist < HIST; ++i) {
        if (buf[i] == '\n') {
            if (len) {
                g_hist[g_nhist++][len] = '\0';
                len = 0u;
            }
        } else if (len < 95u) {
            g_hist[g_nhist][len++] = buf[i];
        }
    }
}

int calculator_open(void)
{
    if (!framebuffer_is_available() || framebuffer_get_width() < WIN_W ||
        framebuffer_get_height() < WIN_H)
        return -1;
    history_load();
    if (!g_open) {
        reset();
        g_x = (framebuffer_get_width() - WIN_W) / 2u;
        g_y = (framebuffer_get_height() - WIN_H) / 2u;
    }
    g_open = 1;
    return 0;
}

int calculator_is_open(void) { return g_open; }

void calculator_close(void) { g_open = 0; }

void calculator_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    *x = g_x;
    *y = g_y;
    *w = WIN_W;
    *h = WIN_H;
}

void calculator_set_pos(uint32_t x, uint32_t y)
{
    g_x = x;
    g_y = y;
}

void calculator_handle_key(char key)
{
    if (key == '\n' || key == '\r')
        press('=');
    else if (key == '\b')
        press('B');
    else if (key == 'c')
        press('C');
    else if ((key >= '0' && key <= '9') || key == '+' || key == '-' ||
             key == '*' || key == '/' || key == '=' || key == '.' || key == '%')
        press(key);
}

void calculator_handle_click(uint32_t px, uint32_t py)
{
    uint32_t x, y, r, c;

    origin(&x, &y);
    for (r = 0u; r < 4u; ++r)
        if (px >= x + 8u && px < x + SIDE_W - 8u &&
            py >= y + 54u + r * 30u && py < y + 80u + r * 30u) {
            g_mode = (int)r;
            return;
        }
    for (r = 0u; r < 5u; ++r)
        for (c = 0u; c < 4u; ++c) {
            uint32_t bx = x + KX + c * STEP_X, by = y + KY + r * STEP_Y;
            if (r == 0u && px >= bx && px < bx + KW &&
                py >= y + FY && py < y + FY + KH) {
                function_key((int)c);
                return;
            }
            if (px >= bx && px < bx + KW && py >= by && py < by + KH) {
                press(KEYS[r][c]);
                return;
            }
        }
}
