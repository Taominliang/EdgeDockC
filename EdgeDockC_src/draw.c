/* EdgeDock —— 绘制原语层
 * 纯 GDI 位图合成：圆角填充 / 描边环 / 图标 / 文本（含自动换行）
 * 与窗口、交互逻辑解耦，供 main.c 组合使用
 */
#include "edock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <shellapi.h>
#include <objbase.h>

/* ---------------- DPI ---------------- */
static double g_dpi = 1.0;

/* 顶部裁剪线：内容区滚动时不让绘制越过标题栏（0 = 不裁剪） */
static int g_clip_top = 0;

void ed_set_clip_top(int y)
{
    g_clip_top = (y > 0) ? y : 0;
}

void ed_set_dpi(double dpi)
{
    g_dpi = (dpi > 0.1) ? dpi : 1.0;
}

int ed_sc(int v)
{
    return (int)(v * g_dpi + 0.5);
}

int ed_text_font_px(int pt)
{
    int px = (int)(pt * g_dpi * 96.0 / 72.0 + 0.5);
    if (px < 9) px = 9;
    if (px > 48) px = 48;
    return px;
}

/* ---------------- 日志 ---------------- */
static void dlog(const char* fmt, ...)
{
    char path[MAX_PATH];
    if (!GetModuleFileNameA(NULL, path, MAX_PATH)) return;
    char* p = strrchr(path, '\\');
    if (!p) return;
    strcpy(p + 1, "dbg.log");
    FILE* f = fopen(path, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fprintf(f, "\n");
    fclose(f);
}

static const char* u8(const wchar_t* s)
{
    static char bufs[3][1024];
    static int idx = 0;
    char* out = bufs[idx = (idx + 1) % 3];
    out[0] = 0;
    if (!s) return out;
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out, 1024, NULL, NULL);
    return out;
}

/* ---------------- 像素合成 ---------------- */
static inline void blend_px(uint32_t* p, uint32_t color, int a)
{
    if (a <= 0) return;
    if (a > 255) a = 255;
    uint32_t d = *p;
    int sa = (int)((color >> 24) & 0xFF);
    int ea = sa * a / 255;
    if (ea <= 0) return;

    int sr = (int)((color >> 16) & 0xFF), sg = (int)((color >> 8) & 0xFF), sb = (int)(color & 0xFF);
    int dr = (int)((d >> 16) & 0xFF), dg = (int)((d >> 8) & 0xFF);
    int db = (int)(d & 0xFF), da = (int)((d >> 24) & 0xFF);
    int ia = 255 - ea;
    int oa = ea + da * ia / 255;
    if (oa <= 0) { *p = 0; return; }
    int orr = (sr * ea + dr * da * ia / 255) / oa;
    int og  = (sg * ea + dg * da * ia / 255) / oa;
    int ob  = (sb * ea + db * da * ia / 255) / oa;
    *p = ((uint32_t)oa << 24) | ((uint32_t)orr << 16) | ((uint32_t)og << 8) | (uint32_t)ob;
}

void ed_fill_round(uint32_t* px, int W, int H,
                   double x0, double y0, double x1, double y1,
                   double r, uint32_t color)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    if (x1 <= x0 || y1 <= y0) return;

    double maxr = (x1 - x0) / 2;
    if ((y1 - y0) / 2 < maxr) maxr = (y1 - y0) / 2;
    if (r > maxr) r = maxr;
    if (r < 0) r = 0;

    int yy0 = (int)floor(y0), yy1 = (int)ceil(y1);
    if (yy0 < 0) yy0 = 0;
    if (yy0 < g_clip_top) yy0 = g_clip_top;
    if (yy1 > H) yy1 = H;

    for (int y = yy0; y < yy1; y++) {
        double sy = y + 0.5;
        uint32_t* row = px + (size_t)y * W;
        int inBand = (r > 0) && (sy < y0 + r + 0.5 || sy > y1 - r - 0.5);

        if (!inBand) {
            /* 直边行：只剩左右边界的小数覆盖 */
            int xa = (int)floor(x0), xb = (int)ceil(x1);
            if (xa < 0) xa = 0;
            if (xb > W) xb = W;
            for (int x = xa; x < xb; x++) {
                double cover = fmin(x1, x + 1.0) - fmax(x0, (double)x);
                if (cover <= 0) continue;
                if (cover > 1) cover = 1;
                blend_px(row + x, color, (int)(cover * 255.0 + 0.5));
            }
            continue;
        }

        /* 圆角带：每像素 4 个纵向子采样点求平均覆盖，消除小半径圆角的阶梯 */
        double lo = 1e9, hi = -1e9;
        double slo[4], shi[4];
        for (int k = 0; k < 4; k++) {
            double syk = y + (k + 0.5) / 4.0;
            if (syk < y0 || syk > y1) { slo[k] = 1e9; shi[k] = -1e9; continue; }
            double dx = 0;
            if (syk < y0 + r) {
                double dy = (y0 + r) - syk;
                double q = r * r - dy * dy;
                if (q < 0) q = 0;
                dx = r - sqrt(q);
            } else if (syk > y1 - r) {
                double dy = syk - (y1 - r);
                double q = r * r - dy * dy;
                if (q < 0) q = 0;
                dx = r - sqrt(q);
            }
            slo[k] = x0 + dx;
            shi[k] = x1 - dx;
            if (slo[k] < lo) lo = slo[k];
            if (shi[k] > hi) hi = shi[k];
        }
        if (hi <= lo) continue;

        int xa = (int)floor(lo), xb = (int)ceil(hi);
        if (xa < 0) xa = 0;
        if (xb > W) xb = W;
        for (int x = xa; x < xb; x++) {
            double p0 = (double)x, p1 = x + 1.0;
            double sum = 0;
            for (int k = 0; k < 4; k++) {
                if (shi[k] <= slo[k]) continue;
                double c = fmin(shi[k], p1) - fmax(slo[k], p0);
                if (c > 0) { if (c > 1) c = 1; sum += c; }
            }
            double cover = sum / 4.0;
            if (cover <= 0) continue;
            blend_px(row + x, color, (int)(cover * 255.0 + 0.5));
        }
    }
}

/* 该行圆角矩形的水平跨度（无采样，取中心值） */
static void row_span(double y, double x0, double y0, double x1, double y1,
                     double r, double* lo, double* hi)
{
    double dx = 0;
    if (r > 0) {
        if (y < y0 + r) {
            double dy = (y0 + r) - y;
            double q = r * r - dy * dy;
            if (q < 0) q = 0;
            dx = r - sqrt(q);
        } else if (y > y1 - r) {
            double dy = y - (y1 - r);
            double q = r * r - dy * dy;
            if (q < 0) q = 0;
            dx = r - sqrt(q);
        }
    }
    *lo = x0 + dx;
    *hi = x1 - dx;
}

static void blend_run(uint32_t* row, int W, double a, double b, uint32_t color, double amp)
{
    if (b <= a || amp <= 0) return;
    int xa = (int)floor(a), xb = (int)ceil(b);
    if (xa < 0) xa = 0;
    if (xb > W) xb = W;
    for (int x = xa; x < xb; x++) {
        double cover = fmin(b, x + 1.0) - fmax(a, (double)x);
        if (cover <= 0) continue;
        if (cover > 1) cover = 1;
        blend_px(row + x, color, (int)(cover * amp + 0.5));
    }
}

void ed_stroke_round(uint32_t* px, int W, int H,
                     double x0, double y0, double x1, double y1,
                     double r, double width, uint32_t color, int inside)
{
    if (width <= 0) return;
    double maxr = (x1 - x0) / 2;
    if ((y1 - y0) / 2 < maxr) maxr = (y1 - y0) / 2;
    if (r > maxr) r = maxr;

    int a = (int)color >> 24 & 0xFF;
    if (a <= 0) return;

    int yy0, yy1;
    if (inside) {
        yy0 = (int)floor(y0);
        yy1 = (int)ceil(y1);
    } else {
        yy0 = (int)floor(y0 - width);
        yy1 = (int)ceil(y1 + width);
    }
    if (yy0 < 0) yy0 = 0;
    if (yy0 < g_clip_top) yy0 = g_clip_top;
    if (yy1 > H) yy1 = H;

    for (int y = yy0; y < yy1; y++) {
        double sy = y + 0.5;
        double lo = 0, hi = 0;
        if (r > 0.5) {
            /* 圆角段：纵向 3 点采样取外包络，避免描边出现阶梯 */
            lo = 1e9; hi = -1e9;
            for (int k = 0; k < 3; k++) {
                double syk = y + (k + 0.5) / 3.0;
                double clk = syk < y0 ? y0 : (syk > y1 ? y1 : syk);
                double l2 = 0, h2 = 0;
                row_span(clk, x0, y0, x1, y1, r, &l2, &h2);
                if (l2 < lo) lo = l2;
                if (h2 > hi) hi = h2;
            }
        } else {
            double cl = sy < y0 ? y0 : (sy > y1 ? y1 : sy);   /* 夹到矩形竖直范围 */
            row_span(cl, x0, y0, x1, y1, r, &lo, &hi);
        }
        if (hi <= lo) continue;

        /* 竖直方向距离衰减（仅外侧阴影需要） */
        double vd = 0;
        if (!inside) {
            if (sy < y0) vd = y0 - sy;
            else if (sy > y1) vd = sy - y1;
        }
        double amp = 255.0;
        if (!inside) {
            double k = vd / width;
            if (k > 1) k = 1;
            amp = (1.0 - k * k) * 255.0;
        }
        if (amp <= 0) continue;

        uint32_t* row = px + (size_t)y * W;
        if (inside) {
            blend_run(row, W, lo, fmin(lo + width, hi), color, amp);
            blend_run(row, W, fmax(hi - width, lo), hi, color, amp);
        } else {
            blend_run(row, W, lo - width, fmin(lo, hi), color, amp);
            blend_run(row, W, fmax(hi, lo), hi + width, color, amp);
        }
    }
}

void ed_blend_bitmap(uint32_t* dst, int W, int H,
                     const uint32_t* src, int sw, int sh,
                     int dx, int dy, int radius)
{
    for (int y = 0; y < sh; y++) {
        int ty = dy + y;
        if (ty < g_clip_top || ty >= H) continue;
        uint32_t* drow = dst + (size_t)ty * W;
        const uint32_t* srow = src + (size_t)y * sw;
        for (int x = 0; x < sw; x++) {
            int tx = dx + x;
            if (tx < 0 || tx >= W) continue;
            uint32_t s = srow[x];
            int a = (int)((s >> 24) & 0xFF);
            if (a == 0) continue;
            if (radius > 0) {
                int cx = -1, cy = -1;
                if (x < radius && y < radius) { cx = radius; cy = radius; }
                else if (x >= sw - radius && y < radius) { cx = sw - radius - 1; cy = radius; }
                else if (x < radius && y >= sh - radius) { cx = radius; cy = sh - radius - 1; }
                else if (x >= sw - radius && y >= sh - radius) { cx = sw - radius - 1; cy = sh - radius - 1; }
                if (cx >= 0) {
                    double ddx = x - cx, ddy = y - cy;
                    double d = sqrt(ddx * ddx + ddy * ddy);
                    double k = radius - d;
                    if (k <= 0) continue;
                    if (k < 1) a = (int)(a * k);
                }
            }
            uint32_t d = drow[tx];
            int ia = 255 - a;
            int dr = (int)((d >> 16) & 0xFF), dg = (int)((d >> 8) & 0xFF);
            int db = (int)(d & 0xFF), da = (int)((d >> 24) & 0xFF);
            int sr = (int)((s >> 16) & 0xFF), sg = (int)((s >> 8) & 0xFF), sb = (int)(s & 0xFF);
            int oa = a + da * ia / 255;
            int orr = sr + dr * ia / 255;
            int og  = sg + dg * ia / 255;
            int ob  = sb + db * ia / 255;
            if (orr > 255) orr = 255;
            if (og > 255) og = 255;
            if (ob > 255) ob = 255;
            drow[tx] = ((uint32_t)oa << 24) | ((uint32_t)orr << 16) | ((uint32_t)og << 8) | (uint32_t)ob;
        }
    }
}

/* ---------------- 文本 ---------------- */
static HDC     g_txtdc;
static HBITMAP g_txtdib;
static uint32_t* g_txtbits;
static int     g_txt_w, g_txt_h;

static void ensure_txtdc(void)
{
    if (g_txtdc) return;
    HDC screen = GetDC(NULL);
    g_txtdc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);
}

static void ensure_txtdib(int w, int h)
{
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (g_txtdib && g_txt_w == w && g_txt_h == h) return;
    ensure_txtdc();
    if (g_txtdib) { DeleteObject(g_txtdib); g_txtdib = NULL; g_txtbits = NULL; }
    g_txt_w = w; g_txt_h = h;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = NULL;
    g_txtdib = CreateDIBSection(g_txtdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    g_txtbits = (uint32_t*)bits;
}

static HFONT make_font(int fontpx, int bold)
{
    return CreateFontW(-fontpx, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

int ed_text_width(const wchar_t* s, int fontpx)
{
    if (!s || !s[0]) return 0;
    if (fontpx < 6) fontpx = 6;
    ensure_txtdc();
    HFONT hf = make_font(fontpx, 0);
    HGDIOBJ oldf = SelectObject(g_txtdc, hf);
    SIZE sz;
    sz.cx = 0; sz.cy = 0;
    GetTextExtentPoint32W(g_txtdc, s, (int)wcslen(s), &sz);
    SelectObject(g_txtdc, oldf);
    DeleteObject(hf);
    return sz.cx;
}

/* 绘制一行；返回实际宽度。align: 0 左, 1 居中 */
static int draw_line(uint32_t* dst, int W, int H, int x, int top, int maxw,
                     const wchar_t* s, int fontpx, uint32_t color, int align, int bold)
{
    if (!s || !s[0] || maxw < 4) return 0;
    if (fontpx < 6) fontpx = 6;

    int th = fontpx + fontpx / 2 + 6;
    const int ss = 2;                 /* 2 倍超采样：字形边缘更细腻 */
    int dwid = maxw * ss;
    int dhei = th * ss;
    ensure_txtdib(dwid, dhei);
    if (!g_txtdib || !g_txtbits) return 0;
    memset(g_txtbits, 0, (size_t)dwid * dhei * 4);

    HGDIOBJ oldbmp = SelectObject(g_txtdc, g_txtdib);
    HFONT hf = make_font(fontpx * ss, bold);
    HGDIOBJ oldf = SelectObject(g_txtdc, hf);
    SetBkMode(g_txtdc, TRANSPARENT);
    SetTextColor(g_txtdc, RGB(255, 255, 255));

    wchar_t buf[512];
    wcsncpy(buf, s, 510);
    buf[511] = 0;

    SIZE sz;
    GetTextExtentPoint32W(g_txtdc, buf, (int)wcslen(buf), &sz);
    if (sz.cx > dwid + ss * 2) {
        int n = (int)wcslen(buf);
        while (n > 1) {
            n--;
            buf[n] = 0;
            wcscat(buf, L"…");
            GetTextExtentPoint32W(g_txtdc, buf, (int)wcslen(buf), &sz);
            if (sz.cx <= dwid) break;
            buf[n] = 0;
        }
    }
    TextOutW(g_txtdc, 0, ss, buf, (int)wcslen(buf));

    SelectObject(g_txtdc, oldf);
    DeleteObject(hf);

    int outw = sz.cx / ss;
    if (outw > maxw) outw = maxw;
    int tx = (align == 1) ? x - outw / 2 : x;
    if (tx < 0) tx = 0;
    for (int y = 0; y < th; y++) {
        int ty = top + y;
        if (ty < g_clip_top || ty >= H) continue;
        uint32_t* drow = dst + (size_t)ty * W;
        for (int xx = 0; xx < outw; xx++) {
            int txx = tx + xx;
            if (txx < 0 || txx >= W) continue;
            int acc = 0;
            for (int sy = 0; sy < ss; sy++) {
                const uint32_t* srow = g_txtbits + (size_t)(y * ss + sy) * dwid + xx * ss;
                for (int sx = 0; sx < ss; sx++) acc += (int)((srow[sx] >> 16) & 0xFF);
            }
            int a = acc / (ss * ss);
            if (a) blend_px(drow + txx, color, a);
        }
    }
    SelectObject(g_txtdc, oldbmp);
    return outw;
}

int ed_draw_text(uint32_t* dst, int W, int H,
                 int cx, int top, int maxw,
                 const wchar_t* s, int fontpx, uint32_t color)
{
    if (!s || !s[0]) return 0;
    int w = ed_text_width(s, fontpx);
    if (w > maxw) w = maxw;
    int x = cx - w / 2;
    if (x < 0) x = 0;
    draw_line(dst, W, H, x, top, maxw, s, fontpx, color, 0, 0);
    return fontpx + fontpx / 2;
}

/* 量取文字可见墨迹框（相对 em 框顶部），用于按钮字形真居中 */
int ed_text_ink(const wchar_t* s, int fontpx, int* ink_top, int* ink_h)
{
    if (ink_top) *ink_top = 0;
    if (ink_h) *ink_h = fontpx;
    if (!s || !s[0]) return 0;
    if (fontpx < 6) fontpx = 6;

    int tw = ed_text_width(s, fontpx) + 2;
    if (tw < 4) tw = 4;
    int th = fontpx + fontpx / 2 + 6;
    const int ss = 2;
    ensure_txtdib(tw * ss, th * ss);
    if (!g_txtdib || !g_txtbits) return tw - 2;
    memset(g_txtbits, 0, (size_t)(tw * ss) * (th * ss) * 4);

    HGDIOBJ oldbmp = SelectObject(g_txtdc, g_txtdib);
    HFONT hf = make_font(fontpx * ss, 0);
    HGDIOBJ oldf = SelectObject(g_txtdc, hf);
    SetBkMode(g_txtdc, TRANSPARENT);
    SetTextColor(g_txtdc, RGB(255, 255, 255));
    TextOutW(g_txtdc, 0, ss, s, (int)wcslen(s));

    int first = -1, last = -1;
    for (int y = 0; y < th * ss; y++) {
        const uint32_t* row = g_txtbits + (size_t)y * (tw * ss);
        int any = 0;
        for (int x = 0; x < tw * ss; x++) {
            if ((row[x] >> 16) & 0xFF) { any = 1; break; }
        }
        if (any) { if (first < 0) first = y; last = y; }
    }

    SelectObject(g_txtdc, oldf);
    DeleteObject(hf);
    SelectObject(g_txtdc, oldbmp);

    if (first >= 0) {
        if (ink_top) *ink_top = first / ss;
        if (ink_h) *ink_h = (last - first + 1) / ss + 1;
    }
    return tw - 2;
}

/* 只量高度不绘制：折行后的内容总高度，用于卡片内滚动范围 */
int ed_text_wrap_h(const wchar_t* s, int fontpx, int maxw, int linegap)
{
    if (!s || !s[0] || maxw < 8) return 0;
    if (fontpx < 6) fontpx = 6;
    int lineh = fontpx + linegap;

    ensure_txtdc();
    HFONT hf = make_font(fontpx, 0);
    HGDIOBJ oldf = SelectObject(g_txtdc, hf);

    int y = 0;
    int n = (int)wcslen(s);
    int i = 0;
    wchar_t line[512];

    while (i < n) {
        if (s[i] == L'\n') { i++; y += lineh; continue; }
        int li = 0;
        int last_break = -1;
        SIZE sz;
        while (i < n && li < 510) {
            wchar_t ch = s[i];
            if (ch == L'\n') break;
            line[li] = ch;
            line[li + 1] = 0;
            GetTextExtentPoint32W(g_txtdc, line, li + 1, &sz);
            if (sz.cx > maxw && li > 0) break;
            if (ch == L' ' || ch == L'\t' || ch == L'，' || ch == L'。' ||
                ch == L'、' || ch == L'；' || ch == L'：')
                last_break = li;
            li++;
            i++;
        }
        if (last_break > 0 && i < n && s[i] != L'\n') {
            int back = li - 1 - last_break;
            i -= back;
            li = last_break + 1;
        }
        if (li > 0) y += lineh; else i++;
    }

    SelectObject(g_txtdc, oldf);
    DeleteObject(hf);
    return y;
}

/* 按字符宽度断行；返回绘制高度 */
int ed_draw_text_wrap(uint32_t* dst, int W, int H,
                      int x, int top, int maxw, int maxh,
                      const wchar_t* s, int fontpx, uint32_t color, int linegap)
{
    if (!s || !s[0] || maxw < 8) return 0;
    if (fontpx < 6) fontpx = 6;
    int lineh = fontpx + linegap;

    ensure_txtdc();
    HFONT hf = make_font(fontpx, 0);
    HGDIOBJ oldf = SelectObject(g_txtdc, hf);

    int y = top;
    int n = (int)wcslen(s);
    int i = 0;
    wchar_t line[512];

    while (i <= n && y + fontpx <= top + maxh) {
        if (i == n) break;
        if (s[i] == L'\n') { i++; y += lineh; continue; }

        int li = 0;
        int last_break = -1;
        SIZE sz;
        while (i < n && li < 510) {
            wchar_t ch = s[i];
            if (ch == L'\n') break;
            line[li] = ch;
            line[li + 1] = 0;
            GetTextExtentPoint32W(g_txtdc, line, li + 1, &sz);
            if (sz.cx > maxw && li > 0) break;
            if (ch == L' ' || ch == L'\t' || ch == L'，' || ch == L'。' ||
                ch == L'、' || ch == L'；' || ch == L'：')
                last_break = li;
            li++;
            i++;
        }
        if (last_break > 0 && i < n && s[i] != L'\n') {
            /* 回退到最近的断点 */
            int back = li - 1 - last_break;
            i -= back;
            li = last_break + 1;
        }
        line[li] = 0;
        if (li > 0) {
            draw_line(dst, W, H, x, y, maxw, line, fontpx, color, 0, 0);
            y += lineh;
        } else {
            i++;
        }
    }

    SelectObject(g_txtdc, oldf);
    DeleteObject(hf);
    return y - top;
}

/* ---------------- 缩放 ---------------- */
uint32_t* ed_resize_premul(const uint32_t* src, int sw, int sh, int dw, int dh)
{
    if (!src || sw < 1 || sh < 1 || dw < 1 || dh < 1) return NULL;
    uint32_t* out = (uint32_t*)calloc((size_t)dw * dh, 4);
    if (!out) return NULL;
    for (int y = 0; y < dh; y++) {
        double sy = (y + 0.5) * sh / dh - 0.5;
        int y0 = (int)floor(sy);
        double fy = sy - y0;
        int y1 = y0 + 1;
        if (y0 < 0) y0 = 0;
        if (y1 >= sh) y1 = sh - 1;
        if (y0 >= sh) y0 = sh - 1;
        for (int x = 0; x < dw; x++) {
            double sx = (x + 0.5) * sw / dw - 0.5;
            int x0 = (int)floor(sx);
            double fx = sx - x0;
            int x1 = x0 + 1;
            if (x0 < 0) x0 = 0;
            if (x1 >= sw) x1 = sw - 1;
            if (x0 >= sw) x0 = sw - 1;
            if (fx < 0) fx = 0;
            if (fx > 1) fx = 1;
            if (fy < 0) fy = 0;
            if (fy > 1) fy = 1;

            uint32_t p00 = src[(size_t)y0 * sw + x0], p10 = src[(size_t)y0 * sw + x1];
            uint32_t p01 = src[(size_t)y1 * sw + x0], p11 = src[(size_t)y1 * sw + x1];
            int acc[4];
            for (int c = 0; c < 4; c++) {
                int shf = 24 - c * 8;
                double v00 = (p00 >> shf) & 0xFF, v10 = (p10 >> shf) & 0xFF;
                double v01 = (p01 >> shf) & 0xFF, v11 = (p11 >> shf) & 0xFF;
                acc[c] = (int)((v00 * (1 - fx) + v10 * fx) * (1 - fy) +
                               (v01 * (1 - fx) + v11 * fx) * fy + 0.5);
            }
            int a = acc[0], r = acc[1], g = acc[2], b = acc[3];
            if (a < 0) a = 0;
            if (a > 255) a = 255;
            if (r < 0) r = 0; if (r > 255) r = 255;
            if (g < 0) g = 0; if (g > 255) g = 255;
            if (b < 0) b = 0; if (b > 255) b = 255;
            r = r * a / 255; g = g * a / 255; b = b * a / 255;
            out[(size_t)y * dw + x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) |
                                       ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    return out;
}

/* ---------------- 图标 ---------------- */
static uint32_t* hbitmap_to_argb(HBITMAP hbm, int* ow, int* oh)
{
    BITMAP bm;
    if (!hbm) return NULL;
    if (GetObjectW(hbm, sizeof(bm), &bm) != sizeof(bm)) return NULL;
    int w = bm.bmWidth, h = bm.bmHeight;
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;

    uint32_t* px = (uint32_t*)calloc((size_t)w * h, 4);
    if (!px) return NULL;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC hdc = GetDC(NULL);
    int got = GetDIBits(hdc, hbm, 0, (UINT)h, px, &bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, hdc);
    if (!got) { free(px); return NULL; }

    int anyalpha = 0;
    for (int i = 0; i < w * h; i++) {
        if ((px[i] >> 24) & 0xFF) { anyalpha = 1; break; }
    }
    if (!anyalpha) {
        for (int i = 0; i < w * h; i++) px[i] |= 0xFF000000u;
    } else {
        int cnt = 0;
        for (int i = 0; i < w * h && cnt < 8; i++) if ((px[i] >> 24) & 0xFF) cnt++;
        if (cnt <= 1) for (int i = 0; i < w * h; i++) px[i] |= 0xFF000000u;
    }
    *ow = w; *oh = h;
    return px;
}

typedef struct { void** vtbl; } ISIIF;

typedef struct {
    HRESULT (WINAPI *QueryInterface)(ISIIF*, const void*, void**);
    ULONG   (WINAPI *AddRef)(ISIIF*);
    ULONG   (WINAPI *Release)(ISIIF*);
    HRESULT (WINAPI *GetImage)(ISIIF*, SIZE, int, HBITMAP*);
} ISIIF_Vtbl;

typedef HRESULT (WINAPI *PFN_SHCreateItemFromParsingName)(const wchar_t*, void*, const void*, void**);

static const GUID kIID_ISIIF = { 0xbcc18b79, 0xba16, 0x442f, { 0x80, 0xc4, 0x8a, 0x59, 0xc3, 0x0c, 0x46, 0x3b } };

static void resolve_path(const wchar_t* in, wchar_t* out, int cap)
{
    ExpandEnvironmentStringsW(in, out, cap);
    if (wcschr(out, L'\\') || wcschr(out, L'/')) {
        if (GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES) {
            wchar_t alt[APP_PATH_CAP];
            if (SearchPathW(NULL, out, NULL, APP_PATH_CAP, alt, NULL)) {
                wcsncpy(out, alt, cap - 1);
                out[cap - 1] = 0;
            }
        }
        return;
    }
    wchar_t alt[APP_PATH_CAP];
    if (SearchPathW(NULL, out, NULL, APP_PATH_CAP, alt, NULL)) {
        wcsncpy(out, alt, cap - 1);
        out[cap - 1] = 0;
    }
}

static uint32_t* hicon_to_argb(HICON hicon, int want, int* ow, int* oh)
{
    *ow = 0; *oh = 0;
    if (!hicon) return NULL;

    const int base = 64;
    HDC hdc = GetDC(NULL);
    HDC mem = CreateCompatibleDC(hdc);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = base;
    bi.bmiHeader.biHeight = -base;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    uint32_t* out = NULL;
    if (dib && bits) {
        HGDIOBJ old = SelectObject(mem, dib);
        memset(bits, 0, (size_t)base * base * 4);
        DrawIconEx(mem, 0, 0, hicon, base, base, 0, NULL, DI_NORMAL);
        SelectObject(mem, old);
        uint32_t* tmp = (uint32_t*)malloc((size_t)base * base * 4);
        if (tmp) {
            memcpy(tmp, bits, (size_t)base * base * 4);
            int anyalpha = 0;
            for (int i = 0; i < base * base; i++) {
                if ((tmp[i] >> 24) & 0xFF) { anyalpha = 1; break; }
            }
            if (!anyalpha) for (int i = 0; i < base * base; i++) tmp[i] |= 0xFF000000u;
            out = ed_resize_premul(tmp, base, base, want, want);
            free(tmp);
        }
        DeleteObject(dib);
    }
    DeleteDC(mem);
    ReleaseDC(NULL, hdc);
    if (out) { *ow = want; *oh = want; }
    return out;
}

static uint32_t* folder_icon(int want, int* ow, int* oh)
{
    SHFILEINFOW sfi;
    memset(&sfi, 0, sizeof(sfi));
    if (!SHGetFileInfoW(L"C:\\", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                        SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES))
        return NULL;
    uint32_t* px = hicon_to_argb(sfi.hIcon, want, ow, oh);
    DestroyIcon(sfi.hIcon);
    return px;
}

/* 便签图标：自绘黄色便签纸 + 右上折角 + 内容横线，不再借用记事本图标 */
static uint32_t* note_icon(int want, int* ow, int* oh)
{
    int s = want;
    if (s < 10) s = 16;
    uint32_t* buf = (uint32_t*)calloc((size_t)s * s, sizeof(uint32_t));
    if (!buf) return NULL;

    int saved_clip = g_clip_top;
    g_clip_top = 0;

    double pad = s * 0.13;
    double x0 = pad, y0 = pad, x1 = s - pad, y1 = s - pad * 0.95;
    double r  = s * 0.10;
    double f  = (x1 - x0) * 0.34;            /* 折角腿长 */

    ed_fill_round(buf, s, s, x0, y0, x1, y1, r, 0xFFFFE9A8u);            /* 纸面 */
    ed_fill_round(buf, s, s, x0, y0, x1, y0 + (y1 - y0) * 0.24, r, 0xFFF3C94Fu); /* 顶部色带 */

    /* 右上折角 */
    for (int y = 0; y < s; y++) {
        double v = y - y0;
        if (v < 0 || v > f) continue;
        for (int x = 0; x < s; x++) {
            double u = x1 - (x + 1.0);
            if (u < 0) continue;
            double rem = f - (u + v);
            if (rem <= 0) continue;
            int a = rem >= 1.0 ? 255 : (int)(rem * 255);
            blend_px(buf + (size_t)y * s + x, 0xFFD9902Bu, a);
        }
    }

    /* 内容横线 */
    uint32_t lc = 0xB0743A12u;
    double lx0 = x0 + (x1 - x0) * 0.16;
    double lx1 = x1 - (x1 - x0) * 0.16;
    double lh = (y1 - y0) * 0.085;
    if (lh < 1) lh = 1;
    double top = y0 + (y1 - y0) * 0.42;
    double gap = (y1 - y0) * 0.21;
    ed_fill_round(buf, s, s, lx0, top, lx1, top + lh, lh / 2, lc);
    ed_fill_round(buf, s, s, lx0, top + gap, lx1, top + gap + lh, lh / 2, lc);
    ed_fill_round(buf, s, s, lx0, top + gap * 2, lx0 + (lx1 - lx0) * 0.62,
                  top + gap * 2 + lh, lh / 2, lc);

    /* 直通 alpha → 预乘（与 shell 图标同格式） */
    for (int i = 0; i < s * s; i++) {
        uint32_t p = buf[i];
        int a = (int)((p >> 24) & 0xFF);
        if (a == 0) { buf[i] = 0; continue; }
        if (a == 255) continue;
        int rr = (int)((p >> 16) & 0xFF), gg = (int)((p >> 8) & 0xFF), bb = (int)(p & 0xFF);
        buf[i] = ((uint32_t)a << 24) | ((uint32_t)(rr * a / 255) << 16) |
                 ((uint32_t)(gg * a / 255) << 8) | (uint32_t)(bb * a / 255);
    }

    g_clip_top = saved_clip;
    *ow = s;
    *oh = s;
    return buf;
}

/* alpha 包围盒：找出有效内容范围 */
static int pix_alpha_bbox(const uint32_t* px, int w, int h, int thresh,
                          int* bx0, int* by0, int* bx1, int* by1)
{
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y++) {
        const uint32_t* row = px + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            if ((int)(row[x] >> 24) > thresh) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
        }
    }
    if (x1 < 0) return 0;
    *bx0 = x0; *by0 = y0; *bx1 = x1; *by1 = y1;
    return 1;
}

/* 去掉透明留白后等比撑满 want x want（fill 为内容占比），让小图标视觉变大 */
static uint32_t* icon_trim_fit(uint32_t* src, int sw, int sh, int want, double fill)
{
    if (!src || sw <= 0 || sh <= 0 || want <= 0) return NULL;
    int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    if (!pix_alpha_bbox(src, sw, sh, 20, &bx0, &by0, &bx1, &by1)) return NULL;
    int bw = bx1 - bx0 + 1;
    int bh = by1 - by0 + 1;
    int side = bw > bh ? bw : bh;
    int target = (int)(want * fill + 0.5);
    if (target < 1) target = 1;
    double sc = (double)target / (double)side;
    int tw = (int)(bw * sc + 0.5);
    int th = (int)(bh * sc + 0.5);
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;

    if (bw == sw && bh == sh) {
        /* 本来就没有透明留白，只做尺寸统一 */
        if (tw == sw && th == sh) {
            uint32_t* cp = (uint32_t*)malloc((size_t)sw * sh * 4);
            if (!cp) return NULL;
            memcpy(cp, src, (size_t)sw * sh * 4);
            return cp;
        }
        uint32_t* rs0 = ed_resize_premul(src, sw, sh, tw, th);
        if (!rs0) return NULL;
        uint32_t* out0 = (uint32_t*)calloc((size_t)want * (size_t)want, 4);
        if (!out0) { free(rs0); return NULL; }
        int ox0 = (want - tw) / 2, oy0 = (want - th) / 2;
        for (int y = 0; y < th; y++) {
            int dy = y + oy0;
            if (dy < 0 || dy >= want) continue;
            memcpy(&out0[(size_t)dy * want + ox0], &rs0[(size_t)y * tw], (size_t)tw * 4);
        }
        free(rs0);
        return out0;
    }

    uint32_t* crop = (uint32_t*)malloc((size_t)bw * (size_t)bh * 4);
    if (!crop) return NULL;
    for (int y = 0; y < bh; y++)
        memcpy(&crop[(size_t)y * bw], &src[(size_t)(by0 + y) * sw + bx0], (size_t)bw * 4);

    uint32_t* rs = ed_resize_premul(crop, bw, bh, tw, th);
    free(crop);
    if (!rs) return NULL;

    uint32_t* out = (uint32_t*)calloc((size_t)want * (size_t)want, 4);
    if (!out) { free(rs); return NULL; }
    int ox = (want - tw) / 2, oy = (want - th) / 2;
    for (int y = 0; y < th; y++) {
        int dy = y + oy;
        if (dy < 0 || dy >= want) continue;
        memcpy(&out[(size_t)dy * want + ox], &rs[(size_t)y * tw], (size_t)tw * 4);
    }
    free(rs);
    return out;
}

/* 图片文件转图标：等比缩放后居中放到 want x want 透明画布 */
static uint32_t* image_to_icon(const wchar_t* full, int want)
{
    int sw = 0, sh = 0;
    uint32_t* src = bg_load_pixels2(full, &sw, &sh);
    if (!src || sw <= 0 || sh <= 0) { if (src) free(src); return NULL; }
    uint32_t* fitted = icon_trim_fit(src, sw, sh, want, 1.0);
    if (fitted) { free(src); return fitted; }

    int side = sw > sh ? sw : sh;
    int tw = (int)((double)sw * want / side + 0.5);
    int th = (int)((double)sh * want / side + 0.5);
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    uint32_t* rs = ed_resize_premul(src, sw, sh, tw, th);
    free(src);
    if (!rs) return NULL;
    uint32_t* out = (uint32_t*)calloc((size_t)want * (size_t)want, 4);
    if (!out) { free(rs); return NULL; }
    int ox = (want - tw) / 2, oy = (want - th) / 2;
    for (int y = 0; y < th; y++) {
        int dy = y + oy;
        if (dy < 0 || dy >= want) continue;
        memcpy(&out[(size_t)dy * want + ox], &rs[(size_t)y * tw], (size_t)tw * 4);
    }
    free(rs);
    return out;
}

static uint32_t* load_icon_pixels(const wchar_t* path, int want, int* ow, int* oh)
{
    *ow = 0; *oh = 0;
    if (!path || !path[0]) return NULL;

    wchar_t full[APP_PATH_CAP];
    resolve_path(path, full, APP_PATH_CAP);

    /* 自定义图标指向图片文件时，直接解码图片而不去取 shell 图标 */
    const wchar_t* dot = wcsrchr(full, L'.');
    if (dot && (_wcsicmp(dot, L".png") == 0 || _wcsicmp(dot, L".jpg") == 0 ||
                _wcsicmp(dot, L".jpeg") == 0 || _wcsicmp(dot, L".bmp") == 0 ||
                _wcsicmp(dot, L".gif") == 0 || _wcsicmp(dot, L".webp") == 0)) {
        uint32_t* pix = image_to_icon(full, want);
        if (pix) { *ow = want; *oh = want; return pix; }
    }

    HMODULE shell = GetModuleHandleW(L"shell32.dll");
    if (!shell) shell = LoadLibraryW(L"shell32.dll");
    if (shell) {
        PFN_SHCreateItemFromParsingName pfn =
            (PFN_SHCreateItemFromParsingName)GetProcAddress(shell, "SHCreateItemFromParsingName");
        if (pfn) {
            ISIIF* psiif = NULL;
            HRESULT hr = pfn(full, NULL, &kIID_ISIIF, (void**)&psiif);
            if (SUCCEEDED(hr) && psiif) {
                ISIIF_Vtbl* vt = (ISIIF_Vtbl*)psiif->vtbl;
                SIZE req;
                req.cx = want * 3;          /* 3 倍取样后缩小，图标更锐利 */
                req.cy = want * 3;
                HBITMAP hbm = NULL;
                hr = vt->GetImage(psiif, req, 4 | 1 | 0x100, &hbm);
                if (SUCCEEDED(hr) && hbm) {
                    int sw = 0, sh = 0;
                    uint32_t* src = hbitmap_to_argb(hbm, &sw, &sh);
                    DeleteObject(hbm);
                    if (src) {
                        uint32_t* out = icon_trim_fit(src, sw, sh, want, 0.98);
                        if (!out) out = ed_resize_premul(src, sw, sh, want, want);
                        free(src);
                        vt->Release(psiif);
                        if (out) { *ow = want; *oh = want; return out; }
                        return NULL;
                    }
                }
                vt->Release(psiif);
            }
        }
    }

    HICON hicon = NULL;
    UINT n = ExtractIconExW(full, 0, &hicon, NULL, 1);
    if (n == 0 || !hicon) {
        SHFILEINFOW sfi;
        memset(&sfi, 0, sizeof(sfi));
        if (SHGetFileInfoW(full, 0, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES)) {
            hicon = sfi.hIcon;
        }
    }
    if (!hicon) return NULL;
    int hw2 = 0, hh2 = 0;
    uint32_t* px2 = hicon_to_argb(hicon, want, &hw2, &hh2);
    DestroyIcon(hicon);
    if (px2 && hw2 > 0 && hh2 > 0) {
        uint32_t* fit = icon_trim_fit(px2, hw2, hh2, want, 0.98);
        if (fit) {
            free(px2);
            *ow = want; *oh = want;
            return fit;
        }
    }
    *ow = hw2; *oh = hh2;
    return px2;
}

typedef struct {
    wchar_t key[APP_PATH_CAP];
    int want;
    int w, h;
    uint32_t* argb;
} IconEntry;

static IconEntry g_icons[128];
static int g_icon_count;

void ed_icon_cache_clear(void)
{
    for (int i = 0; i < g_icon_count; i++) {
        if (g_icons[i].argb) free(g_icons[i].argb);
        g_icons[i].argb = NULL;
    }
    g_icon_count = 0;
}

uint32_t* ed_icon_cache_info(int* count)
{
    if (count) *count = g_icon_count;
    return NULL;
}

uint32_t* ed_get_icon(AppItem* app, int want, int* ow, int* oh)
{
    *ow = 0; *oh = 0;
    if (!app) return NULL;

    const wchar_t* key;
    wchar_t buf[APP_PATH_CAP];
    if (app->icon[0]) { wcsncpy(buf, app->icon, APP_PATH_CAP - 1); buf[APP_PATH_CAP - 1] = 0; key = buf; }
    else if (app->path[0]) { wcsncpy(buf, app->path, APP_PATH_CAP - 1); buf[APP_PATH_CAP - 1] = 0; key = buf; }
    else if (app->kind == KIND_NOTE) { wcscpy(buf, L"::note"); key = buf; }
    else { wcscpy(buf, L"::folder"); key = buf; }

    for (int i = 0; i < g_icon_count; i++) {
        if (g_icons[i].want == want && wcscmp(g_icons[i].key, key) == 0) {
            *ow = g_icons[i].w;
            *oh = g_icons[i].h;
            return g_icons[i].argb;
        }
    }

    int w = 0, h = 0;
    uint32_t* px = NULL;

    if (wcscmp(key, L"::folder") == 0) {
        px = folder_icon(want, &w, &h);
    } else if (wcscmp(key, L"::note") == 0) {
        px = note_icon(want, &w, &h);
    } else {
        px = load_icon_pixels(key, want, &w, &h);
    }

    if (!px) {
        dlog("icon FAIL: %s kind=%d", u8(key), app->kind);
        return NULL;
    }

    if (g_icon_count >= 128) {
        free(g_icons[0].argb);
        memmove(&g_icons[0], &g_icons[1], sizeof(IconEntry) * 127);
        g_icon_count = 127;
    }
    IconEntry* e = &g_icons[g_icon_count++];
    wcsncpy(e->key, key, APP_PATH_CAP - 1);
    e->key[APP_PATH_CAP - 1] = 0;
    e->want = want;
    e->w = w; e->h = h;
    e->argb = px;
    *ow = w;
    *oh = h;
    return px;
}