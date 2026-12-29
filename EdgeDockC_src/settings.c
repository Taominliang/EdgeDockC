/* EdgeDock C 版 —— Win11 设置风格图形化设置面板
   布局：左导航（5 个分类）+ 右卡片式内容区，卡片为白色圆角表层 */
#include "edock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <commdlg.h>
#include <stdarg.h>
#include <math.h>
#include <windowsx.h>

#define F_INT     1
#define F_BOOL    2
#define F_COLOR   3
#define F_CHOICE  4
#define F_PATH    5
#define F_DOUBLE  6
#define F_AUTO    7      /* 开机自启（注册表） */
#define F_THEME   8      /* Win11 主题下拉（int 0..3） */

#define C_CHOICE_POS  0
#define C_CHOICE_WAKE 1

/* ---- DPI 缩放（设置窗口按物理像素 1:1 绘制，避免 DPI 虚拟化把窗口放大后超屏） ---- */
static double g_sd = 1.0;
#define Z(v) ((int)((v) * g_sd + 0.5))

typedef void*  (WINAPI *PFN_SetThreadDpiCtx)(void* ctx);
typedef void*  (WINAPI *PFN_GetThreadDpiCtx)(void);
#define DPI_CTX_PER_MONITOR_V2 ((void*)-4)

static PFN_SetThreadDpiCtx g_pSetCtx;
static int                  g_dpi_api_ready;

static void dpi_api_init(void)
{
    if (g_dpi_api_ready) return;
    g_dpi_api_ready = 1;
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (u) g_pSetCtx = (PFN_SetThreadDpiCtx)(void*)GetProcAddress(u, "SetThreadDpiAwarenessContext");
}

/* 切到每显示器 DPI 感知，返回旧 context；失败返回 NULL */
static void* dpi_enter(void)
{
    dpi_api_init();
    if (!g_pSetCtx) return NULL;
    return g_pSetCtx(DPI_CTX_PER_MONITOR_V2);
}

static void dpi_leave(void* old)
{
    if (g_pSetCtx && old) g_pSetCtx(old);
}

/* 取真实系统 DPI（须在 dpi_enter 之后调用） */
static double dpi_detect(void)
{
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (u) {
        UINT (WINAPI *p)(void) = (UINT (WINAPI *)(void))GetProcAddress(u, "GetDpiForSystem");
        if (p) {
            UINT d = p();
            if (d >= 96 && d <= 480) return (double)d / 96.0;
        }
    }
    HDC dc = GetDC(NULL);
    int d = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    if (d < 96) d = 96;
    return (double)d / 96.0;
}

/* ---- 页面 ---- */
#define PAGE_COUNT 5
static const wchar_t* PAGE_NAMES[PAGE_COUNT] = {
    L"外观与布局", L"图标与文字", L"行为", L"颜色与效果", L"关于"
};

/* ---- 尺寸常量（逻辑值，经 Z() 缩放到物理像素） ---- */
#define WIN_W      Z(856)
#define WIN_H      Z(664)
#define NAV_X      Z(16)
#define NAV_W      Z(200)
#define NAV_Y0     Z(64)
#define NAV_H      Z(36)
#define NAV_GAP    Z(2)
#define CARD_L     Z(232)
#define CARD_TOP   Z(80)
#define CARD_BOT   (WIN_H - Z(76))
#define CARD_RPAD  Z(20)
#define ROW_H      Z(40)
#define CTRL_W     Z(184)
#define CARD_R     (WIN_W - Z(24))

static const wchar_t* PAGE_DESC[PAGE_COUNT] = {
    L"调整面板尺寸、停靠位置与整体外观",
    L"设置图标大小、边距与文字显示",
    L"控制展开、收起、唤醒与启动方式",
    L"自定义配色、背景与视觉效果",
    L"版本信息与使用说明"
};

typedef struct {
    int   type;
    const wchar_t* label;
    void* target;
    int   cap;      /* 字符串容量 / choice 子类型 */
    int   page;
    int   state;    /* 布尔开关当前状态（自绘 toggle 用） */
    int   disabled; /* 条件不满足：灰显且不可点 */
    HWND  hl;       /* 标签 */
    HWND  h;
    HWND  h2;

    /* ---- 数值滑块（自绘，无原生控件） ----
       is_float=1 时 target 指向 double，内部以 ×1000 定点比较 */
    int   is_float;
    int   vdef;
    int   hspan;
    int   absmin, absmax;
    int   vmin, vmax;    /* 对称化后的实际范围，默认值恒在正中间 */
    int   dragging;

    /* ---- 自绘下拉 ----
       items 由 init_values 填入静态字串表 */
    const wchar_t* items[6];
    int   item_count;
    int   sel;
    int   open;

    /* 控件命中矩形（客户区坐标） */
    RECT  rc;
} Field;

/* 每页下拉的候选项（静态字串，供自绘列表使用） */
static const wchar_t* THEME_ITEMS[4] = {
    L"跟随系统", L"Windows 11 浅色", L"Windows 11 深色", L"经典（自定义配色）"
};
static const wchar_t* POS_ITEMS[3] = { L"右侧", L"左侧", L"顶部" };
static const wchar_t* WAKE_ITEMS[2] = { L"悬停唤醒", L"点击唤醒" };

static Config*    g_cfg;
static wchar_t    g_cfg_path[MAX_PATH * 2];
static void     (*g_on_saved)(void);
static HWND       g_wnd;
static HFONT      g_font;
static HFONT      g_font_nav;
static HFONT      g_font_title;
static HFONT      g_font_brand;
static HFONT      g_font_page;
static int        g_registered;
static Field      g_fields[48];
static int        g_acrylic_idx = -1;   /* 亚克力开关字段下标（按主题条件灰显） */
static int        g_pill_pos_idx = -1;  /* 收起条位置字段下标（顶部停靠时无效，灰显） */
static int        g_field_count;
static int        g_page;             /* 当前页 */
static HWND       g_nav[PAGE_COUNT];
static HWND       g_about;
static int        g_page_scroll;      /* 当前页卡片内容滚动偏移 */
static HBRUSH     g_card_brush;
static HBRUSH     g_bg_brush;
static HPEN       g_card_pen;

/* 强调色：优先取系统高亮色，近似 Win11 强调色 */
static COLORREF accent_color(void)
{
    return GetSysColor(COLOR_HIGHLIGHT);
}

static int page_rows(int pg)
{
    int n = 0;
    for (int i = 0; i < g_field_count; i++) if (g_fields[i].page == pg) n++;
    return n;
}

/* 把默认值放到滑块正中间：范围以 vdef 为中心对称展开，再受物理上下限裁剪 */
static void field_range(Field* f)
{
    int lo = f->vdef - f->hspan, hi = f->vdef + f->hspan;
    if (lo < f->absmin) lo = f->absmin;
    if (hi > f->absmax) hi = f->absmax;
    int d = f->vdef - lo;
    if (hi - f->vdef < d) d = hi - f->vdef;
    if (d < 1) d = 1;
    f->vmin = f->vdef - d;
    f->vmax = f->vdef + d;
}

static void build_fields(void)
{
    Config* c = g_cfg;
    g_field_count = 0;
#define ADD(t, lbl, tgt, cp, pg) do { \
        memset(&g_fields[g_field_count], 0, sizeof(Field)); \
        g_fields[g_field_count].type = (t); \
        g_fields[g_field_count].cap = (cp); \
        g_fields[g_field_count].page = (pg); \
        g_fields[g_field_count].label = (lbl); \
        g_fields[g_field_count].target = (tgt); \
        g_field_count++; } while (0)
/* 数值滑块：def=默认值，hspan=默认值两侧半跨度，lo/hi=物理上下限；浮点统一 ×1000 */
#define ADDN(t, lbl, tgt, pg, def, hv, lo, hi) do { \
        ADD(t, lbl, tgt, 0, pg); \
        g_fields[g_field_count - 1].is_float = ((t) == F_DOUBLE); \
        g_fields[g_field_count - 1].vdef = (def); \
        g_fields[g_field_count - 1].hspan = (hv); \
        g_fields[g_field_count - 1].absmin = (lo); \
        g_fields[g_field_count - 1].absmax = (hi); \
        field_range(&g_fields[g_field_count - 1]); } while (0)

    /* 页 0：外观与布局 */
    ADD(F_THEME, L"界面主题", &c->theme, 0, 0);
    ADD(F_CHOICE, L"面板停靠位置", c->dock_position, C_CHOICE_POS, 0);
    ADDN(F_INT,  L"面板宽度（px）", &c->dock_width, 0, 280, 180, 100, 1200);
    ADDN(F_INT,  L"面板高度（px）", &c->dock_height, 0, 420, 300, 120, 3000);
    ADDN(F_INT,  L"收起条宽度（px）", &c->hidden_width, 0, 6, 5, 1, 60);
    ADDN(F_INT,  L"收起条长度（px）", &c->pill_len, 0, 132, 120, 40, 800);
    ADDN(F_INT,  L"收起条位置（%屏高）", &c->pill_pos, 0, 50, 50, 0, 100);
    g_pill_pos_idx = g_field_count - 1;
    ADDN(F_INT,  L"列数", &c->columns, 0, 4, 3, 1, 12);
    ADDN(F_INT,  L"内边距（px）", &c->padding, 0, 10, 12, 0, 60);
    ADDN(F_INT,  L"格子间距（px）", &c->spacing, 0, 8, 10, 0, 60);
    ADDN(F_INT,  L"面板圆角（px）", &c->corner_radius, 0, 20, 20, 0, 80);
    ADDN(F_DOUBLE, L"面板不透明度", &c->alpha, 0, 750, 650, 100, 1000);

    /* 页 1：图标与文字 */
    ADDN(F_INT,  L"文字字号（磅）", &c->text_size, 1, 9, 5, 5, 40);
    ADDN(F_INT,  L"图标大小（0=自动）", &c->icon_size, 1, 0, 32, 0, 256);
    ADDN(F_INT,  L"图标边距（px）", &c->icon_margin, 1, 10, 12, 0, 60);
    ADD(F_BOOL, L"显示图标文字", &c->show_text, 0, 1);
    ADD(F_BOOL, L"图标圆角", &c->icon_corner, 0, 1);

    /* 页 2：行为 */
    ADD(F_CHOICE, L"唤醒方式", c->wake_mode, C_CHOICE_WAKE, 2);
    ADDN(F_INT,  L"展开延迟（ms）", &c->show_delay_ms, 2, 150, 350, 0, 3000);
    ADDN(F_INT,  L"收起延迟（ms）", &c->hide_delay_ms, 2, 500, 500, 0, 3000);
    ADD(F_BOOL, L"点击空白处收起", &c->click_blank_shrink, 0, 2);
    ADD(F_BOOL, L"拖拽边缘调整尺寸", &c->resize_enabled, 0, 2);
    ADD(F_BOOL, L"最大化时完全隐藏", &c->hide_on_max, 0, 2);
    ADD(F_BOOL, L"窗口置顶", &c->topmost, 0, 2);
    ADD(F_BOOL, L"启动时隐藏", &c->start_hidden, 0, 2);
    ADD(F_BOOL, L"Ctrl+Alt+D 热键呼出", &c->hotkey_enabled, 0, 2);
    ADD(F_AUTO, L"开机自动启动", NULL, 0, 2);

    /* 页 3：颜色与效果 */
    ADD(F_COLOR, L"背景颜色", &c->bg_color, 0, 3);
    ADD(F_COLOR, L"收起条/胶囊背景色", &c->hidden_color, 0, 3);
    ADD(F_COLOR, L"文字颜色", &c->text_color, 0, 3);
    ADD(F_COLOR, L"悬停颜色", &c->hover_color, 0, 3);
    ADD(F_PATH, L"背景图片（BMP/JPG/PNG）", c->bg_image, APP_PATH_CAP, 3);
    ADD(F_BOOL, L"毛玻璃/亚克力背景", &c->acrylic, 0, 3);
    g_acrylic_idx = g_field_count - 1;
    ADD(F_BOOL, L"展开面板显示时间", &c->panel_clock, 0, 3);
#undef ADD
#undef ADDN
}

/* 亚克力只走经典主题的绘制路径（主题 3），其他主题下开关无实际作用 */
static int acrylic_available(void)
{
    return g_cfg && g_cfg->theme == 3;
}

/* 按当前主题刷新亚克力开关的可点状态：不满足条件则灰显禁用 */
static void sync_acrylic_state(void)
{
    if (g_acrylic_idx < 0 || g_acrylic_idx >= g_field_count) return;
    Field* f = &g_fields[g_acrylic_idx];
    int ok = acrylic_available();
    if (f->disabled == (ok ? 0 : 1) && f->hl) return;
    f->disabled = ok ? 0 : 1;
    f->label = ok ? L"毛玻璃/亚克力背景" : L"毛玻璃/亚克力背景（仅经典主题可用）";
    if (f->hl) {
        SetWindowTextW(f->hl, f->label);
        EnableWindow(f->hl, ok);
    }
    if (f->h) {
        EnableWindow(f->h, ok);
        InvalidateRect(f->h, NULL, TRUE);
    }
}

/* 顶部停靠时收起条位置由居中决定，该设置无效，需灰显禁用 */
static void sync_pill_pos_state(void)
{
    if (g_pill_pos_idx < 0 || g_pill_pos_idx >= g_field_count) return;
    Field* f = &g_fields[g_pill_pos_idx];
    int ok = (g_cfg && wcscmp(g_cfg->dock_position, L"top") != 0);
    if (f->disabled == (ok ? 0 : 1) && f->hl) return;
    f->disabled = ok ? 0 : 1;
    f->label = ok ? L"收起条位置（%屏高）" : L"收起条位置（顶部停靠时固定居中）";
    if (f->hl) {
        SetWindowTextW(f->hl, f->label);
        EnableWindow(f->hl, ok);
    }
    if (f->h) {
        EnableWindow(f->h, ok);
        InvalidateRect(f->h, NULL, TRUE);
    }
}

static void slog(const char* fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    int n = (int)strlen(buf);
    buf[n++] = '\r'; buf[n++] = '\n'; buf[n] = 0;
    static wchar_t setlog[MAX_PATH] = {0};
    if (!setlog[0]) {
        GetModuleFileNameW(NULL, setlog, MAX_PATH);
        wchar_t* sp = wcsrchr(setlog, L'\\');
        if (sp) wcscpy(sp + 1, L"setdbg.log");
    }
    HANDLE f = CreateFileW(setlog, FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        SetFilePointer(f, 0, NULL, FILE_END);
        WriteFile(f, buf, (DWORD)n, &wr, NULL);
        CloseHandle(f);
    }
}

static int g_dark;
static HBRUSH g_edit_brush;

/* 与主面板一致的明暗判断：theme 1=浅 2=深 3=经典(浅) 0=跟随系统 */
static int set_dark(void)
{
    int t = g_cfg ? g_cfg->theme : 0;
    if (t == 1) return 0;
    if (t == 2) return 1;
    if (t == 3) {
        /* 经典主题（自定配色）：窗口跟随背景颜色明暗，深底配深色控件 */
        COLORREF c = g_cfg->bg_color;
        int l = (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) / 1000;
        return l < 140;
    }
    int light = 1;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD cb = sizeof(light), type = 0;
        RegQueryValueExW(k, L"AppsUseLightTheme", NULL, &type, (LPBYTE)&light, &cb);
        RegCloseKey(k);
    }
    return light ? 0 : 1;
}

static void set_font(HWND h)
{
    if (h && g_font) SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE);
}

static COLORREF set_panel_color(void)
{
    if (g_cfg && g_cfg->theme == 3) return g_cfg->bg_color;
    if (g_dark) return RGB(0x20, 0x20, 0x20);
    return RGB(0xF3, 0xF3, 0xF3);
}

static COLORREF set_text_color(void)
{
    if (g_cfg && g_cfg->theme == 3) return g_cfg->text_color;
    if (g_dark) return RGB(0xF2, 0xF2, 0xF2);
    return RGB(0x1A, 0x1A, 0x1A);
}

static COLORREF set_card_color(void)
{
    /* 卡片与窗口背景同色：只用极淡描边+行分隔线区分层次，避免大片白色突兀 */
    return set_panel_color();
}

static COLORREF set_card_border(void)
{
    if (g_dark) {
        COLORREF p = set_panel_color();
        int r = GetRValue(p) + 30, g = GetGValue(p) + 30, b = GetBValue(p) + 30;
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;
        return RGB(r, g, b);
    }
    return RGB(0xDF, 0xDF, 0xDF);
}

static COLORREF set_edit_color(void)
{
    /* 输入框底色：深色面板上略亮一档，浅色下用白底 */
    if (!g_dark) return RGB(0xFF, 0xFF, 0xFF);
    COLORREF p = set_panel_color();
    int r = GetRValue(p) + 16, g = GetGValue(p) + 16, b = GetBValue(p) + 18;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return RGB(r, g, b);
}

/* 重建成依赖明暗的刷子与画笔 */
static void rebuild_theme_objects(void)
{
    if (g_bg_brush)   { DeleteObject(g_bg_brush);   g_bg_brush = NULL; }
    if (g_card_brush) { DeleteObject(g_card_brush); g_card_brush = NULL; }
    if (g_card_pen)   { DeleteObject(g_card_pen);   g_card_pen = NULL; }
    if (g_edit_brush) { DeleteObject(g_edit_brush); g_edit_brush = NULL; }
    g_bg_brush   = CreateSolidBrush(set_panel_color());
    g_card_brush = CreateSolidBrush(set_card_color());
    g_card_pen   = CreatePen(PS_SOLID, 1, set_card_border());
    g_edit_brush = CreateSolidBrush(set_edit_color());
}

static void color_text(COLORREF c, wchar_t* out, int cap)
{
    edock_color_to_str(c, out, cap);
}

/* ---- 抗锯齿圆角矩形 ----
   先生成预乘 ARGB 位图（纵向 4 子采样求平均内缩 + 行内小数覆盖），再 AlphaBlend 到目标 DC。
   比 GDI RoundRect 的边缘阶梯小得多，开关 / 下拉 / 按钮 / 滑块都用它。 */
static void aa_round(HDC dc, int x, int y, int w, int h, int r, COLORREF col, int alpha)
{
    if (w <= 0 || h <= 0 || alpha <= 0) return;
    int lim = (w < h ? w : h) / 2;
    if (r < 0) r = 0;
    if (r > lim) r = lim;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = NULL;
    HDC mdc = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!mdc || !bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        if (mdc) DeleteDC(mdc);
        return;
    }
    HGDIOBJ ob = SelectObject(mdc, bmp);
    memset(bits, 0, (size_t)w * (size_t)h * 4);

    int cr = GetRValue(col), cg = GetGValue(col), cb = GetBValue(col);
    uint32_t* px = (uint32_t*)bits;

    for (int yy = 0; yy < h; yy++) {
        double inset = 0;
        if (r > 0) {
            for (int k = 0; k < 4; k++) {
                double sy = yy + (k + 0.5) / 4.0;
                if (sy < r) {
                    double dy = r - sy;
                    inset += r - sqrt((double)r * r - dy * dy);
                } else if (sy > h - r) {
                    double dy = sy - (h - r);
                    inset += r - sqrt((double)r * r - dy * dy);
                }
            }
            inset /= 4.0;
        }
        double xa = inset, xb = w - inset;
        if (xb <= xa) continue;
        uint32_t* row = px + (size_t)yy * w;
        for (int xx = 0; xx < w; xx++) {
            double cover = fmin(xb, xx + 1.0) - fmax(xa, (double)xx);
            if (cover <= 0) continue;
            if (cover > 1) cover = 1;
            int a = (int)(cover * alpha + 0.5);
            if (a <= 0) continue;
            uint32_t pr = (uint32_t)(cr * a / 255);
            uint32_t pg = (uint32_t)(cg * a / 255);
            uint32_t pb = (uint32_t)(cb * a / 255);
            row[xx] = (pr << 16) | (pg << 8) | pb | ((uint32_t)a << 24);
        }
    }

    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    AlphaBlend(dc, x, y, w, h, mdc, 0, 0, w, h, bf);

    SelectObject(mdc, ob);
    DeleteObject(bmp);
    DeleteDC(mdc);
}

/* 填充 + 1px 边框的圆角控件底 */
static void aa_box(HDC dc, RECT rc, int r, COLORREF fill, COLORREF border)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    aa_round(dc, rc.left, rc.top, w, h, r, border, 255);
    if (w > 2 && h > 2)
        aa_round(dc, rc.left + 1, rc.top + 1, w - 2, h - 2, r > 1 ? r - 1 : 0, fill, 255);
}

/* 下拉右侧的 chevron（1px 折线，无锯齿感） */
static void aa_chevron(HDC dc, int cx, int cy, int s, COLORREF col)
{
    HPEN pen = CreatePen(PS_SOLID, Z(1) > 0 ? Z(1) : 1, col);
    HPEN op = (HPEN)SelectObject(dc, pen);
    MoveToEx(dc, cx - s, cy - s / 2, NULL);
    LineTo(dc, cx, cy + s / 2 + 1);
    LineTo(dc, cx + s, cy - s / 2);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void refresh_color_btn(int idx)
{
    Field* f = &g_fields[idx];
    wchar_t txt[24];
    if (!f->h) return;
    color_text(*(COLORREF*)f->target, txt, 24);
    SetWindowTextW(f->h, txt);
}

/* 卡片左右边界（高度固定，内容超出由滚动承担） */
static void card_rect(RECT* rc)
{
    rc->left = CARD_L;
    rc->right = CARD_R;
    rc->top = CARD_TOP;
    rc->bottom = CARD_BOT;
}

static int card_view_h(void) { return CARD_BOT - CARD_TOP; }

static int card_content_h(void)
{
    int rows = page_rows(g_page);
    if (rows < 1) rows = 1;
    return Z(10) + rows * ROW_H + Z(10);
}

static int card_scroll_max(void)
{
    int m = card_content_h() - card_view_h();
    return m > 0 ? m : 0;
}

/* 子控件按卡片可视区裁剪：滚动时越界部分不能画到卡片外（否则压住页标题/导航/底部按钮） */
static void place_child(HWND ch, int x, int y, int w, int hh, int show)
{
    if (!ch) return;
    if (!show || w <= 0 || hh <= 0) {
        SetWindowRgn(ch, NULL, TRUE);
        ShowWindow(ch, SW_HIDE);
        return;
    }
    RECT cr;
    card_rect(&cr);
    int l = x, tp = y, r = x + w, b = y + hh;
    if (l < cr.left + 1) l = cr.left + 1;
    if (tp < cr.top + 1) tp = cr.top + 1;
    if (r > cr.right - 1) r = cr.right - 1;
    if (b > cr.bottom - 1) b = cr.bottom - 1;
    if (r <= l || b <= tp) {
        SetWindowRgn(ch, NULL, TRUE);
        ShowWindow(ch, SW_HIDE);
        return;
    }
    if (l == x && tp == y && r == x + w && b == y + hh) {
        SetWindowRgn(ch, NULL, TRUE);     /* 完整可见：清掉旧的裁剪区 */
        ShowWindow(ch, SW_SHOW);
        return;
    }
    HRGN rg = CreateRectRgn(l - x, tp - y, r - x, b - y);
    if (rg) {
        if (!SetWindowRgn(ch, rg, TRUE)) DeleteObject(rg);   /* 成功后区域归系统所有 */
        ShowWindow(ch, SW_SHOW);
    }
}

static void layout_fields(HWND h)
{
    sync_acrylic_state();
    sync_pill_pos_state();
    int row[PAGE_COUNT] = {0};
    int cx = CARD_L + CARD_RPAD;
    int cxr = CARD_R - CARD_RPAD;          /* 控件右边界 */
    int fx = cxr - CTRL_W;                 /* 控件左边界 */
    int lblw = fx - cx - Z(14);
    if (lblw < Z(96)) lblw = Z(96);

    for (int i = 0; i < g_field_count; i++) {
        Field* f = &g_fields[i];
        int pg = f->page;
        if (pg < 0 || pg >= PAGE_COUNT) pg = 0;
        int y = CARD_TOP + Z(10) + row[pg] * ROW_H - g_page_scroll;
        /* 只显示完整落在卡片内的行：半行被 SetWindowRgn 裁一半就是“穿模” */
    int show = (pg == g_page) && (y >= CARD_TOP + Z(4)) && (y + ROW_H <= CARD_BOT - Z(2));

        if (!f->hl) {
            f->hl = CreateWindowExW(0, L"STATIC", f->label,
                                    WS_CHILD | SS_LEFTNOWORDWRAP,
                                    cx, y + Z(13), lblw, Z(20), h, NULL, NULL, NULL);
            set_font(f->hl);
        }
        int ly = y + (ROW_H - Z(20)) / 2;
        MoveWindow(f->hl, cx, ly, lblw, Z(20), TRUE);
        place_child(f->hl, cx, ly, lblw, Z(20), show);

        if (!f->h) {
            switch (f->type) {
            case F_INT:
            case F_DOUBLE:
                /* 自绘滑块：不创建控件，绘制与拖动命中都由父窗口负责 */
                break;
            case F_PATH:
                f->h = CreateWindowExW(0, L"EDIT", L"",
                                       WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                                       fx, y + Z(10), CTRL_W - Z(52), Z(26), h, (HMENU)(INT_PTR)(1000 + i), NULL, NULL);
                f->h2 = CreateWindowExW(0, L"BUTTON", L"浏览…",
                                        WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                        fx + CTRL_W - Z(48), y + Z(9), Z(48), Z(28), h,
                                        (HMENU)(INT_PTR)(2100 + i), NULL, NULL);
                break;
            case F_BOOL:
            case F_AUTO:
                /* 自绘开关（Win11 胶囊 toggle） */
                f->h = CreateWindowExW(0, L"BUTTON", L"",
                                       WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                       cxr - Z(42), y + (ROW_H - Z(22)) / 2, Z(42), Z(22),
                                       h, (HMENU)(INT_PTR)(1000 + i), NULL, NULL);
                break;
            case F_CHOICE:
            case F_THEME:
                /* 自绘下拉：本身是个按钮，弹出列表由独立气泡窗口绘制 */
                f->h = CreateWindowExW(0, L"BUTTON", L"",
                                       WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                       fx, y + Z(9), CTRL_W, Z(28), h, (HMENU)(INT_PTR)(1000 + i), NULL, NULL);
                break;
            case F_COLOR:
                f->h = CreateWindowExW(0, L"BUTTON", L"",
                                       WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                       cxr - Z(130), y + Z(9), Z(130), Z(28), h, (HMENU)(INT_PTR)(2000 + i), NULL, NULL);
                break;
            }
            set_font(f->h);
            if (f->h2) set_font(f->h2);
        }

        /* 位置：滑块不占子窗口，只记录命中矩形 */
        f->rc.left = fx; f->rc.right = cxr;
        f->rc.top = y + Z(6); f->rc.bottom = y + ROW_H - Z(6);
        {
            RECT cr2;
            card_rect(&cr2);
            if (f->rc.top < cr2.top) f->rc.top = cr2.top;
            if (f->rc.bottom > cr2.bottom) f->rc.bottom = cr2.bottom;
            if (f->rc.left < cr2.left) f->rc.left = cr2.left;
            if (f->rc.right > cr2.right) f->rc.right = cr2.right;
        }

        int px = 0, py = 0, pw = 0, phh = 0;
        if (f->type == F_PATH) {
            px = fx; py = y + Z(10); pw = CTRL_W - Z(52); phh = Z(26);
            MoveWindow(f->h, px, py, pw, phh, TRUE);
            if (f->h2) {
                int bx = fx + CTRL_W - Z(48), by = y + Z(9);
                MoveWindow(f->h2, bx, by, Z(48), Z(28), TRUE);
                place_child(f->h2, bx, by, Z(48), Z(28), show);
            }
        } else if (f->type == F_COLOR) {
            px = cxr - Z(130); py = y + Z(9); pw = Z(130); phh = Z(28);
            MoveWindow(f->h, px, py, pw, phh, TRUE);
        } else if (f->type == F_BOOL || f->type == F_AUTO) {
            px = cxr - Z(42); py = y + (ROW_H - Z(22)) / 2; pw = Z(42); phh = Z(22);
            MoveWindow(f->h, px, py, pw, phh, TRUE);
        } else if (f->type == F_CHOICE || f->type == F_THEME) {
            px = fx; py = y + Z(9); pw = CTRL_W; phh = Z(28);
            MoveWindow(f->h, px, py, pw, phh, TRUE);
        }
        if (f->h) place_child(f->h, px, py, pw, phh, show);

        /* 滚动后滑块矩形不可见时视为无效，避免误命中 */
        if (!show || f->rc.right <= f->rc.left || f->rc.bottom <= f->rc.top) {
            f->rc.left = f->rc.right = 0; f->rc.top = f->rc.bottom = 0;
        }

        row[pg]++;
    }

    if (g_about) {
        RECT rc;
        card_rect(&rc);
        MoveWindow(g_about, rc.left + CARD_RPAD, rc.top + Z(14),
                   rc.right - rc.left - CARD_RPAD * 2, rc.bottom - rc.top - Z(28), TRUE);
        ShowWindow(g_about, g_page == 4 ? SW_SHOW : SW_HIDE);
    }
}

/* 数值字段读写（浮点统一用 ×1000 定点，方便滑块按整数映射） */
static int  field_get(Field* f)
{
    if (f->is_float) return (int)(*(double*)f->target * 1000.0 + 0.5);
    return *(int*)f->target;
}
static void field_put(Field* f, int v)
{
    if (v < f->vmin) v = f->vmin;
    if (v > f->vmax) v = f->vmax;
    if (f->is_float) *(double*)f->target = (double)v / 1000.0;
    else *(int*)f->target = v;
}

/* 初始化控件值（只在创建时执行一次） */
static void init_values(HWND h)
{
    (void)h;
    for (int i = 0; i < g_field_count; i++) {
        Field* f = &g_fields[i];
        if (f->type == F_INT || f->type == F_DOUBLE) {
            field_put(f, field_get(f));   /* 现值超出滑块范围时夹回，默认值恒在中间 */
            continue;
        }
        if (!f->h) continue;
        switch (f->type) {
        case F_PATH:
            SetWindowTextW(f->h, (const wchar_t*)f->target);
            break;
        case F_BOOL:
            f->state = *(int*)f->target ? 1 : 0;
            InvalidateRect(f->h, NULL, TRUE);
            break;
        case F_AUTO:
            f->state = autostart_get() ? 1 : 0;
            InvalidateRect(f->h, NULL, TRUE);
            break;
        case F_THEME: {
            for (int k = 0; k < 4; k++) f->items[k] = THEME_ITEMS[k];
            f->item_count = 4;
            int t = *(int*)f->target;
            if (t < 0 || t > 3) t = 0;
            f->sel = t;
            InvalidateRect(f->h, NULL, TRUE);
            break;
        }
        case F_CHOICE:
            if (f->cap == C_CHOICE_POS) {
                for (int k = 0; k < 3; k++) f->items[k] = POS_ITEMS[k];
                f->item_count = 3;
                f->sel = wcscmp((wchar_t*)f->target, L"left") == 0 ? 1 :
                         (wcscmp((wchar_t*)f->target, L"top") == 0 ? 2 : 0);
            } else {
                for (int k = 0; k < 2; k++) f->items[k] = WAKE_ITEMS[k];
                f->item_count = 2;
                f->sel = wcscmp((wchar_t*)f->target, L"click") == 0 ? 1 : 0;
            }
            InvalidateRect(f->h, NULL, TRUE);
            break;
        case F_COLOR:
            refresh_color_btn(i);
            if (f->h) InvalidateRect(f->h, NULL, TRUE);
            break;
        }
    }
}

static int read_fields(void)
{
    for (int i = 0; i < g_field_count; i++) {
        Field* f = &g_fields[i];
        switch (f->type) {
        case F_INT:
        case F_DOUBLE:
            /* 滑块直接写 target，此处只做越界夹紧 */
            field_put(f, field_get(f));
            break;
        case F_PATH: {
            wchar_t txt[APP_PATH_CAP] = {0};
            GetWindowTextW(f->h, txt, APP_PATH_CAP - 1);
            wcscpy((wchar_t*)f->target, txt);
            break;
        }
        case F_BOOL:
            *(int*)f->target = f->state ? 1 : 0;
            break;
        case F_AUTO: {
            int on = f->state ? 1 : 0;
            wchar_t exe[MAX_PATH * 2] = {0};
            GetModuleFileNameW(NULL, exe, MAX_PATH * 2 - 1);
            if (on != autostart_get()) autostart_set(on, exe);
            break;
        }
        case F_THEME:
            *(int*)f->target = (f->sel < 0 || f->sel > 3) ? 0 : f->sel;
            break;
        case F_CHOICE:
            if (f->cap == C_CHOICE_POS) {
                wcscpy((wchar_t*)f->target, f->sel == 1 ? L"left" : (f->sel == 2 ? L"top" : L"right"));
            } else {
                wcscpy((wchar_t*)f->target, f->sel == 1 ? L"click" : L"hover");
            }
            break;
        }
    }
    return 1;
}

/* ---- 保存策略：调整即生效（落盘做合并防抖），点“保存”立即写入 ---- */
#define TIMER_APPLY 1
#define TIMER_POP   2
static int    g_dirty;
static Config g_snap;     /* 打开设置时的快照，用于“取消”回滚 */

static void flush_save(void)
{
    if (!g_dirty) return;
    g_dirty = 0;
    if (g_on_saved) g_on_saved();
    if (g_cfg && g_cfg_path[0]) config_save(g_cfg, g_cfg_path);
}

static void apply_live(void)
{
    /* 拖动滑块会高频触发，统一 120ms 合并一次应用，避免侧边栏重排卡顿 */
    g_dirty = 1;
    if (g_wnd) SetTimer(g_wnd, TIMER_APPLY, 120, NULL);
}

/* 单个下拉字段的值写回（选中项一落选就即时应用） */
static void read_field_one(int i)
{
    Field* f = &g_fields[i];
    if (f->type == F_THEME) {
        *(int*)f->target = (f->sel < 0 || f->sel > 3) ? 0 : f->sel;
    } else if (f->type == F_CHOICE) {
        if (f->cap == C_CHOICE_POS)
            wcscpy((wchar_t*)f->target, f->sel == 1 ? L"left" : (f->sel == 2 ? L"top" : L"right"));
        else
            wcscpy((wchar_t*)f->target, f->sel == 1 ? L"click" : L"hover");
    }
}

/* ---- 自绘下拉的弹出列表（独立气泡窗口，不抢焦点、不打断拖动） ---- */
#define POP_CLASS L"EdgeDockComboPop"
static HWND g_pop;
static int  g_pop_field = -1;
static int  g_pop_hover = -1;
static int  g_pop_press = -1;
static int  g_pop_ih;

static void combo_close(void)
{
    if (g_pop) {
        if (GetCapture() == g_pop) ReleaseCapture();
        ShowWindow(g_pop, SW_HIDE);
    }
    int fidx = g_pop_field;
    g_pop_field = -1;
    g_pop_hover = -1;
    g_pop_press = -1;
    if (fidx >= 0 && fidx < g_field_count) {
        g_fields[fidx].open = 0;
        if (g_fields[fidx].h) InvalidateRect(g_fields[fidx].h, NULL, TRUE);
    }
}

static LRESULT CALLBACK pop_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        int w = rc.right;

        aa_box(dc, rc, Z(8), set_card_color(),
               g_dark ? RGB(0x50, 0x50, 0x50) : RGB(0xC8, 0xC8, 0xC8));
        SetBkMode(dc, TRANSPARENT);

        Field* f = (g_pop_field >= 0 && g_pop_field < g_field_count) ? &g_fields[g_pop_field] : NULL;
        if (f) {
            for (int i = 0; i < f->item_count; i++) {
                RECT ir = { Z(5), Z(5) + i * g_pop_ih, w - Z(5), Z(5) + (i + 1) * g_pop_ih };
                if (i == g_pop_hover) {
                    aa_round(dc, ir.left, ir.top + Z(1), ir.right - ir.left,
                             ir.bottom - ir.top - Z(2), Z(6),
                             g_dark ? RGB(0x3A, 0x3A, 0x3A) : RGB(0xEA, 0xEA, 0xEA), 255);
                }
                SelectObject(dc, g_font);
                SetTextColor(dc, (i == f->sel) ? accent_color()
                                               : (g_dark ? RGB(0xEE, 0xEE, 0xEE) : RGB(0x22, 0x22, 0x22)));
                RECT tr = ir;
                tr.left += Z(10);
                tr.right -= Z(26);
                DrawTextW(dc, f->items[i], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                if (i == f->sel) {
                    int cw = Z(2) > 0 ? Z(2) : 2;
                    HPEN pen = CreatePen(PS_SOLID, cw, accent_color());
                    HPEN op = (HPEN)SelectObject(dc, pen);
                    int cx = ir.right - Z(14), cy = (ir.top + ir.bottom) / 2;
                    MoveToEx(dc, cx - Z(4), cy, NULL);
                    LineTo(dc, cx - Z(1), cy + Z(3));
                    LineTo(dc, cx + Z(4), cy - Z(4));
                    SelectObject(dc, op);
                    DeleteObject(pen);
                }
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int y = GET_Y_LPARAM(lp);
        Field* f = (g_pop_field >= 0 && g_pop_field < g_field_count) ? &g_fields[g_pop_field] : NULL;
        int hv = -1;
        if (f) {
            hv = (y - Z(5)) / g_pop_ih;
            if (hv < 0 || hv >= f->item_count) hv = -1;
        }
        if (hv != g_pop_hover) {
            g_pop_hover = hv;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int y = GET_Y_LPARAM(lp);
        Field* f = (g_pop_field >= 0 && g_pop_field < g_field_count) ? &g_fields[g_pop_field] : NULL;
        int i = (y - Z(5)) / g_pop_ih;
        g_pop_press = (f && i >= 0 && i < f->item_count) ? i : -1;
        return 0;
    }
    case WM_LBUTTONUP: {
        int y = GET_Y_LPARAM(lp);
        int idx = g_pop_field;
        Field* f = (idx >= 0 && idx < g_field_count) ? &g_fields[idx] : NULL;
        int i = (y - Z(5)) / g_pop_ih;
        if (f && i >= 0 && i < f->item_count && i == g_pop_press) {
            f->sel = i;
            read_field_one(idx);
            if (f->type == F_THEME && g_wnd) layout_fields(g_wnd);   /* 主题变了，亚克力可点状态跟着刷新 */
            if (f->type == F_CHOICE && f->cap == C_CHOICE_POS && g_wnd) layout_fields(g_wnd); /* 停靠位置变了，收起条位置可用性刷新 */
            apply_live();
            if (f->h) InvalidateRect(f->h, NULL, TRUE);
        }
        combo_close();
        return 0;
    }
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        combo_close();
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_DESTROY:
        if (h == g_pop) g_pop = NULL;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void combo_open(HWND owner, int idx)
{
    Field* f = &g_fields[idx];
    if (!f->h || f->item_count <= 0) return;
    if (g_pop_field == idx) { combo_close(); return; }
    combo_close();

    static int reg = 0;
    if (!reg) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = pop_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = POP_CLASS;
        RegisterClassExW(&wc);
        reg = 1;
    }

    g_pop_ih = Z(34);
    RECT ar;
    GetWindowRect(f->h, &ar);
    int w = ar.right - ar.left;
    if (w < Z(120)) w = Z(120);
    int hh = f->item_count * g_pop_ih + Z(10);
    int x = ar.left, y = ar.bottom + Z(4);

    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (y + hh > mi.rcWork.bottom) y = ar.top - Z(4) - hh;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
        if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
        if (x < mi.rcWork.left) x = mi.rcWork.left;
    }

    if (g_pop && !IsWindow(g_pop)) g_pop = NULL;
    if (g_pop) { DestroyWindow(g_pop); g_pop = NULL; }
    g_pop = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                            POP_CLASS, L"", WS_POPUP, x, y, w, hh,
                            owner, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_pop) { slog("pop create fail err=%lu", GetLastError()); return; }
    slog("combo_open idx=%d items=%d w=%d hh=%d pop=%p", idx, f->item_count, w, hh, (void*)g_pop);
    SetWindowPos(g_pop, HWND_TOPMOST, x, y, w, hh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ShowWindow(g_pop, SW_SHOWNOACTIVATE);
    UpdateWindow(g_pop);

    f->open = 1;
    g_pop_field = idx;
    g_pop_hover = f->sel;
    g_pop_press = -1;
    InvalidateRect(g_pop, NULL, TRUE);
    UpdateWindow(g_pop);
    InvalidateRect(f->h, NULL, TRUE);
    SetTimer(owner, TIMER_POP, 120, NULL);
}

static void do_save(void)
{
    read_fields();
    g_dirty = 0;
    if (g_wnd) KillTimer(g_wnd, TIMER_APPLY);
    if (!config_save(g_cfg, g_cfg_path)) {
        MessageBoxW(g_wnd, L"配置写入失败，请检查 config.json 是否被占用。",
                    L"EdgeDock 设置", MB_OK | MB_ICONWARNING | MB_TOPMOST);
    }
    if (g_on_saved) g_on_saved();   /* 保存即应用 */
}

static void pick_color(int idx)
{
    Field* f = &g_fields[idx];
    COLORREF cur = *(COLORREF*)f->target;
    static COLORREF custom[16];
    CHOOSECOLORW cc;
    memset(&cc, 0, sizeof(cc));
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = g_wnd;
    cc.rgbResult = cur;
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        *(COLORREF*)f->target = cc.rgbResult;
        refresh_color_btn(idx);
    }
}

static void pick_image(int idx)
{
    Field* f = &g_fields[idx];
    wchar_t file[APP_PATH_CAP] = {0};
    GetWindowTextW(f->h, file, APP_PATH_CAP - 1);
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_wnd;
    ofn.lpstrFilter = L"图片文件\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件\0*.*\0\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = APP_PATH_CAP;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) SetWindowTextW(f->h, file);
}

/* 导航项 / 底部按钮的自绘（Win11：选中项浅填充 + 左侧强调条；主按钮强调色） */
/* Win11 胶囊开关 */
static void draw_toggle(HDC dc, RECT rc, int on, int dis)
{
    int hh = rc.bottom - rc.top;
    COLORREF track = on ? accent_color()
                        : (g_dark ? RGB(0x4A, 0x4A, 0x4A) : RGB(0xCE, 0xCE, 0xCE));
    int ta = dis ? 70 : 255;      /* 禁用：轨道淡化，透出卡片色即灰显 */
    aa_round(dc, rc.left, rc.top, rc.right - rc.left, hh, hh / 2, track, ta);

    int kd = hh - Z(6);
    if (kd < Z(8)) kd = Z(8);
    int kx = on ? (rc.right - Z(3) - kd) : (rc.left + Z(3));
    int ky = rc.top + (hh - kd) / 2;
    aa_round(dc, kx, ky, kd, kd, kd / 2, RGB(0xFF, 0xFF, 0xFF), dis ? 150 : 255);
}

/* 自绘下拉：外观像 Win11 下拉按钮（自绘列表在弹出窗口里） */
static void draw_combo_btn(HDC dc, RECT rc, Field* f, int hot)
{
    COLORREF fill = g_dark ? (hot ? RGB(0x35, 0x35, 0x35) : RGB(0x2C, 0x2C, 0x2C))
                           : (hot ? RGB(0xEF, 0xEF, 0xEF) : RGB(0xF6, 0xF6, 0xF6));
    COLORREF bd = g_dark ? RGB(0x46, 0x46, 0x46) : RGB(0xD4, 0xD4, 0xD4);
    if (f->open) bd = accent_color();
    aa_box(dc, rc, Z(6), fill, bd);

    SelectObject(dc, g_font);
    SetTextColor(dc, g_dark ? RGB(0xF0, 0xF0, 0xF0) : RGB(0x1A, 0x1A, 0x1A));
    const wchar_t* t = (f->sel >= 0 && f->sel < f->item_count) ? f->items[f->sel] : L"";
    RECT tr = rc;
    tr.left += Z(12);
    tr.right -= Z(30);
    DrawTextW(dc, t, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    aa_chevron(dc, rc.right - Z(16), (rc.top + rc.bottom) / 2 + Z(1), Z(4),
               g_dark ? RGB(0xC0, 0xC0, 0xC0) : RGB(0x5A, 0x5A, 0x5A));
}

/* 颜色字段：左侧色块 + 色值 */
static void draw_color_btn(HDC dc, RECT rc, Field* f, int hot)
{
    COLORREF c = *(COLORREF*)f->target;
    COLORREF fill = g_dark ? (hot ? RGB(0x35, 0x35, 0x35) : RGB(0x2C, 0x2C, 0x2C))
                           : (hot ? RGB(0xEF, 0xEF, 0xEF) : RGB(0xF6, 0xF6, 0xF6));
    COLORREF bd = g_dark ? RGB(0x46, 0x46, 0x46) : RGB(0xD4, 0xD4, 0xD4);
    aa_box(dc, rc, Z(6), fill, bd);

    int sw = (rc.bottom - rc.top) - Z(8);
    int sx = rc.left + Z(6), sy = rc.top + Z(4);
    RECT sr = { sx, sy, sx + sw, sy + sw };
    aa_box(dc, sr, Z(4), c, g_dark ? RGB(0x66, 0x66, 0x66) : RGB(0xC4, 0xC4, 0xC4));

    wchar_t txt[24] = {0};
    if (f->cap == 1 && c == 0) wcscpy(txt, L"自动");
    else color_text(c, txt, 23);
    SelectObject(dc, g_font);
    SetTextColor(dc, g_dark ? RGB(0xF0, 0xF0, 0xF0) : RGB(0x1A, 0x1A, 0x1A));
    RECT tr = rc;
    tr.left = sr.right + Z(8);
    DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

/* 小按钮（浏览… 等） */
static void draw_small_btn(HDC dc, RECT rc, const wchar_t* txt, int hot)
{
    COLORREF fill = hot ? (g_dark ? RGB(0x3A, 0x3A, 0x3A) : RGB(0xE6, 0xE6, 0xE6))
                        : (g_dark ? RGB(0x2C, 0x2C, 0x2C) : RGB(0xF6, 0xF6, 0xF6));
    COLORREF bd = g_dark ? RGB(0x46, 0x46, 0x46) : RGB(0xD4, 0xD4, 0xD4);
    aa_box(dc, rc, Z(6), fill, bd);
    SelectObject(dc, g_font);
    SetTextColor(dc, g_dark ? RGB(0xF0, 0xF0, 0xF0) : RGB(0x1A, 0x1A, 0x1A));
    DrawTextW(dc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

/* 滑块：默认值恒在正中，可向两侧拖动 */
#define SLIDER_TXTW Z(56)

static int slider_track(Field* f, int mx)
{
    int trackL = f->rc.left + Z(8);
    int trackR = f->rc.right - SLIDER_TXTW - Z(8);
    int span = trackR - trackL;
    if (span < 1) span = 1;
    double t = (double)(mx - trackL) / (double)span;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return f->vmin + (int)((f->vmax - f->vmin) * t + 0.5);
}

static void draw_slider(HDC dc, int idx)
{
    Field* f = &g_fields[idx];
    RECT rc = f->rc;
    if (rc.right <= rc.left) return;

    int cy = (rc.top + rc.bottom) / 2;
    int trackL = rc.left + Z(8);
    int trackR = rc.right - SLIDER_TXTW - Z(8);
    if (trackR - trackL < Z(20)) return;

    int v = field_get(f);
    double t = (double)(v - f->vmin) / (double)(f->vmax - f->vmin);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    int knobx = trackL + (int)((trackR - trackL) * t + 0.5);
    int mid = trackL + (trackR - trackL) / 2;

    int th = Z(4);
    if (th < 3) th = 3;

    aa_round(dc, trackL, cy - th / 2, trackR - trackL, th, th / 2,
             g_dark ? RGB(0x45, 0x45, 0x45) : RGB(0xD2, 0xD2, 0xD2), 255);

    /* 选中段从默认值位置双向延伸，直观表达“默认在中间” */
    if (knobx != mid) {
        int a = knobx < mid ? knobx : mid;
        int b = knobx < mid ? mid : knobx;
        aa_round(dc, a, cy - th / 2, b - a, th, th / 2, accent_color(), 255);
    }

    /* 默认值刻度 */
    if (f->vdef > f->vmin && f->vdef < f->vmax) {
        int tw = Z(1) > 0 ? Z(1) : 1;
        RECT mk = { mid, cy - th / 2 - Z(3), mid + tw, cy + th / 2 + Z(3) };
        HBRUSH hb = CreateSolidBrush(g_dark ? RGB(0x7A, 0x7A, 0x7A) : RGB(0xA0, 0xA0, 0xA0));
        FillRect(dc, &mk, hb);
        DeleteObject(hb);
    }

    /* 圆钮：强调色细环 + 白色实心 */
    int d = Z(14);
    if (d < 10) d = Z(10);
    int rw = Z(2) > 0 ? Z(2) : 2;
    aa_round(dc, knobx - d / 2 - rw, cy - d / 2 - rw, d + rw * 2, d + rw * 2,
             (d + rw * 2) / 2, accent_color(), 255);
    aa_round(dc, knobx - d / 2, cy - d / 2, d, d, d / 2, RGB(0xFF, 0xFF, 0xFF), 255);

    /* 右侧数值 */
    wchar_t txt[24] = {0};
    if (f->is_float) _snwprintf(txt, 23, L"%.2f", *(double*)f->target);
    else _snwprintf(txt, 23, L"%d", *(int*)f->target);
    SelectObject(dc, g_font);
    SetTextColor(dc, g_dark ? RGB(0xE8, 0xE8, 0xE8) : RGB(0x33, 0x33, 0x33));
    RECT tr = { trackR + Z(4), rc.top, rc.right, rc.bottom };
    DrawTextW(dc, txt, -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

static void draw_ownerdraw(LPDRAWITEMSTRUCT dis)
{
    HDC dc = dis->hDC;
    RECT rc = dis->rcItem;
    int id = (int)dis->CtlID;
    int hot = (dis->itemState & ODS_SELECTED) ? 1 : 0;

    SetBkMode(dc, TRANSPARENT);

    /* 背景统一清成卡片色，避免局部刷新残留 */
    HBRUSH bg = CreateSolidBrush(set_card_color());
    FillRect(dc, &rc, bg);
    DeleteObject(bg);

    /* 字段控件 */
    if (id >= 2100 && id < 2100 + g_field_count) {
        int i = id - 2100;
        if (i < g_field_count && g_fields[i].type == F_PATH) { draw_small_btn(dc, rc, L"浏览…", hot); return; }
    }
    if (id >= 2000 && id < 2000 + g_field_count) {
        int i = id - 2000;
        if (i < g_field_count) draw_color_btn(dc, rc, &g_fields[i], hot);
        return;
    }
    if (id >= 1000 && id < 1000 + g_field_count) {
        Field* f = &g_fields[id - 1000];
        if (f->type == F_BOOL || f->type == F_AUTO) draw_toggle(dc, rc, f->disabled ? 0 : f->state, f->disabled);
        else if (f->type == F_CHOICE || f->type == F_THEME) draw_combo_btn(dc, rc, f, hot);
        return;
    }

    /* 左导航 */
    if (id >= 100 && id < 100 + PAGE_COUNT) {
        int selected = (id - 100 == g_page);
        RECT r = rc;
        r.left += Z(2);
        r.right -= Z(2);
        COLORREF bcol = selected ? (g_dark ? RGB(0x38, 0x38, 0x38) : RGB(0xE7, 0xE7, 0xE7))
                      : (hot ? (g_dark ? RGB(0x2C, 0x2C, 0x2C) : RGB(0xEC, 0xEC, 0xEC))
                             : set_panel_color());
        aa_round(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, Z(8), bcol, 255);

        if (selected) {
            int bw = Z(3) > 0 ? Z(3) : 2;
            aa_round(dc, r.left + Z(3), r.top + Z(9), bw, (r.bottom - r.top) - Z(18), bw / 2,
                     accent_color(), 255);
        }

        SelectObject(dc, g_font_nav ? g_font_nav : g_font);
        SetTextColor(dc, selected ? (g_dark ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x1A, 0x1A, 0x1A))
                                  : (g_dark ? RGB(0xC6, 0xC6, 0xC6) : RGB(0x44, 0x44, 0x44)));
        RECT tr = r;
        tr.left += Z(18);
        DrawTextW(dc, PAGE_NAMES[id - 100], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    /* 底部按钮 */
    int primary = (id == 1);
    wchar_t txt[64] = {0};
    GetWindowTextW(dis->hwndItem, txt, 63);

    if (primary) {
        COLORREF ac = accent_color();
        if (hot) {
            int rr = GetRValue(ac) + 16, gg = GetGValue(ac) + 16, bb = GetBValue(ac) + 16;
            ac = RGB(rr > 255 ? 255 : rr, gg > 255 ? 255 : gg, bb > 255 ? 255 : bb);
        }
        aa_round(dc, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, Z(8), ac, 255);
    } else {
        COLORREF fill = hot ? (g_dark ? RGB(0x3E, 0x3E, 0x3E) : RGB(0xE4, 0xE4, 0xE4))
                            : (g_dark ? RGB(0x30, 0x30, 0x30) : RGB(0xFA, 0xFA, 0xFA));
        aa_box(dc, rc, Z(8), fill, g_dark ? RGB(0x46, 0x46, 0x46) : RGB(0xD6, 0xD6, 0xD6));
    }

    SelectObject(dc, g_font);
    SetTextColor(dc, primary ? RGB(0xFF, 0xFF, 0xFF)
                             : (g_dark ? RGB(0xF2, 0xF2, 0xF2) : RGB(0x1A, 0x1A, 0x1A)));
    DrawTextW(dc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void paint_window(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);

    SetBkMode(dc, TRANSPARENT);

    /* 左上品牌（与导航同列，风格对齐 PixelPerch 式设置页） */
    if (g_font_brand) SelectObject(dc, g_font_brand);
    else SelectObject(dc, g_font);
    SetTextColor(dc, set_text_color());
    RECT br = { NAV_X + Z(10), Z(16), NAV_X + NAV_W, Z(44) };
    DrawTextW(dc, L"EdgeDock", -1, &br, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dc, g_font);

    /* 右侧页标题 + 页说明 */
    if (g_font_page) SelectObject(dc, g_font_page);
    else SelectObject(dc, g_font_nav ? g_font_nav : g_font);
    SetTextColor(dc, set_text_color());
    RECT pr = { CARD_L, Z(14), CARD_R, Z(42) };
    DrawTextW(dc, PAGE_NAMES[g_page], -1, &pr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dc, g_font);
    SetTextColor(dc, g_dark ? RGB(0x9A, 0x9A, 0x9A) : RGB(0x77, 0x77, 0x77));
    RECT dr = { CARD_L, Z(44), CARD_R, Z(66) };
    DrawTextW(dc, PAGE_DESC[g_page], -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* 卡片（关于页同样使用卡片承载文本） */
    RECT rc;
    card_rect(&rc);
    {
        HBRUSH ob = (HBRUSH)SelectObject(dc, g_card_brush);
        HPEN op = (HPEN)SelectObject(dc, g_card_pen);
        RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, Z(8), Z(8));
        SelectObject(dc, ob);
        SelectObject(dc, op);
    }

    /* 卡片内：行分隔线 + 右侧滚动条（仅在内容溢出时出现） */
    HRGN clip = CreateRectRgn(rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1);
    SelectClipRgn(dc, clip);

    if (g_page != 4) {
        for (int i = 0; i < g_field_count; i++) {
            Field* f = &g_fields[i];
            if (f->type != F_INT && f->type != F_DOUBLE) continue;
            if (f->page != g_page || f->rc.right <= f->rc.left) continue;
            draw_slider(dc, i);
        }
    }

    if (g_page != 4) {
        HPEN lp2 = CreatePen(PS_SOLID, 1, g_dark ? RGB(0x38, 0x38, 0x38) : RGB(0xE2, 0xE2, 0xE2));
        HPEN opl = (HPEN)SelectObject(dc, lp2);
        int rows = page_rows(g_page);
        int lx0 = rc.left + CARD_RPAD, lx1 = rc.right - CARD_RPAD;
        for (int r = 1; r < rows; r++) {
            int y = CARD_TOP + Z(10) + r * ROW_H - g_page_scroll;
            MoveToEx(dc, lx0, y, NULL);
            LineTo(dc, lx1, y);
        }
        SelectObject(dc, opl);
        DeleteObject(lp2);
    }

    int maxs = card_scroll_max();
    if (maxs > 0) {
        int trk = rc.bottom - rc.top - Z(16);
        int vh = card_view_h();
        int ch = card_content_h();
        int th = trk * vh / ch;
        if (th < Z(20)) th = Z(20);
        int ty = rc.top + Z(8) + (trk - th) * g_page_scroll / maxs;
        int bx = rc.right - Z(6);
        HBRUSH sb = CreateSolidBrush(g_dark ? RGB(0x5A, 0x5A, 0x5A) : RGB(0xB0, 0xB0, 0xB0));
        HBRUSH ob = (HBRUSH)SelectObject(dc, sb);
        HPEN op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
        RoundRect(dc, bx, ty, bx + Z(3), ty + th, Z(3), Z(3));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(sb);
    }

    SelectClipRgn(dc, NULL);
    DeleteObject(clip);

    EndPaint(h, &ps);
}

/* 标题栏与窗口背景同色（Win11 沉浸式标题栏；dwmapi 动态加载，零额外链接依赖） */
static void apply_titlebar(HWND hwnd)
{
    HMODULE dw = LoadLibraryW(L"dwmapi.dll");
    if (!dw) { slog("dwm load fail"); return; }
    typedef HRESULT(WINAPI * PFN_SET)(HWND, DWORD, LPCVOID, DWORD);
    PFN_SET fn = (PFN_SET)GetProcAddress(dw, "DwmSetWindowAttribute");
    if (!fn) { FreeLibrary(dw); slog("dwm proc fail"); return; }

    BOOL dk = g_dark ? TRUE : FALSE;
    COLORREF cap = set_panel_color();
    COLORREF txc = set_text_color();
    HRESULT r1 = fn(hwnd, 20, &dk, sizeof(dk));
    HRESULT r2 = fn(hwnd, 35, &cap, sizeof(cap));
    HRESULT r3 = fn(hwnd, 34, &cap, sizeof(cap));
    HRESULT r4 = fn(hwnd, 36, &txc, sizeof(txc));
    slog("titlebar dark=%d cap=%06X hr=%ld/%ld/%ld/%ld", (int)dk, (unsigned)cap,
         (long)r1, (long)r2, (long)r3, (long)r4);
    FreeLibrary(dw);
}

static LRESULT CALLBACK set_proc_inner(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        rebuild_theme_objects();
        g_page = 0;
        g_page_scroll = 0;

        for (int i = 0; i < PAGE_COUNT; i++) {
            g_nav[i] = CreateWindowExW(0, L"BUTTON", PAGE_NAMES[i],
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       NAV_X, NAV_Y0 + i * (NAV_H + NAV_GAP), NAV_W, NAV_H,
                                       h, (HMENU)(INT_PTR)(100 + i), NULL, NULL);
        }
        g_about = CreateWindowExW(0, L"STATIC",
                                  L"EdgeDock C 版  v0.7\r\n\r\n"
                                  L"面板风格：Windows 11 NavigationView + 任务栏式时间日期\r\n"
                                  L"分组、便签内嵌编辑、桌面图标、批量删除均可在侧边栏右键完成\r\n\r\n"
                                  L"设置只影响外观与行为，条目的增删改在侧边栏右键菜单中进行。",
                                  WS_CHILD | SS_LEFT, 0, 0, 10, 10, h, NULL, NULL, NULL);
        set_font(g_about);

        slog("WM_CREATE fields=%d", g_field_count);
        layout_fields(h);
        init_values(h);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, g_bg_brush ? g_bg_brush : (HBRUSH)(COLOR_BTNFACE + 1));
        return 1;
    }
    case WM_PAINT:
        paint_window(h);
        return 0;
    case WM_MOUSEWHEEL: {
        int maxs = card_scroll_max();
        if (maxs > 0) {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            g_page_scroll += (delta > 0) ? -ROW_H : ROW_H;
            if (g_page_scroll > maxs) g_page_scroll = maxs;
            if (g_page_scroll < 0) g_page_scroll = 0;
            layout_fields(h);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
        if (g_pop) combo_close();
        if (g_page != 4) {
            for (int i = 0; i < g_field_count; i++) {
                Field* f = &g_fields[i];
                if (f->type != F_INT && f->type != F_DOUBLE) continue;
                if (f->page != g_page || f->rc.right <= f->rc.left) continue;
                if (mx < f->rc.left || mx >= f->rc.right) continue;
                if (my < f->rc.top || my >= f->rc.bottom) continue;
                int lim = f->rc.right - SLIDER_TXTW;
                /* 同一滑条 400ms 内再点一次 = 恢复默认值（默认值恒在轨道正中） */
                static int dbl_idx = -1;
                static DWORD dbl_t = 0;
                DWORD now = GetTickCount();
                if (dbl_idx == i && now - dbl_t < 400) {
                    dbl_t = 0;
                    dbl_idx = -1;
                    field_put(f, f->vdef);
                    InvalidateRect(h, &f->rc, FALSE);
                    apply_live();
                    return 0;
                }
                dbl_idx = i;
                dbl_t = now;
                f->dragging = 1;
                SetCapture(h);
                field_put(f, slider_track(f, mx > lim ? lim : mx));
                InvalidateRect(h, &f->rc, FALSE);
                apply_live();
                return 0;
            }
        }
        break;
    }
    case WM_MOUSEMOVE: {
        int mx = GET_X_LPARAM(lp);
        int any = 0;
        for (int i = 0; i < g_field_count; i++) {
            Field* f = &g_fields[i];
            if (!f->dragging) continue;
            int lim = f->rc.right - SLIDER_TXTW;
            field_put(f, slider_track(f, mx > lim ? lim : mx));
            InvalidateRect(h, &f->rc, FALSE);
            any = 1;
        }
        if (any) apply_live();
        break;
    }
    case WM_LBUTTONUP:
        for (int i = 0; i < g_field_count; i++) {
            Field* f = &g_fields[i];
            if (!f->dragging) continue;
            f->dragging = 0;
            if (GetCapture() == h) ReleaseCapture();
            apply_live();
        }
        break;
    case WM_TIMER:
        if (wp == TIMER_APPLY) {
            KillTimer(h, TIMER_APPLY);
            flush_save();
            return 0;
        }
        if (wp == TIMER_POP) {
            if (!g_pop) { KillTimer(h, TIMER_POP); return 0; }
            POINT pt;
            GetCursorPos(&pt);
            RECT pr;
            GetWindowRect(g_pop, &pr);
            if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) && !PtInRect(&pr, pt)) {
                KillTimer(h, TIMER_POP);
                combo_close();
            }
            return 0;
        }
        break;
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE: {
        int d = set_dark();
        if (d != g_dark) {
            g_dark = d;
            rebuild_theme_objects();
            apply_titlebar(h);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    }
    case WM_DRAWITEM:
        draw_ownerdraw((LPDRAWITEMSTRUCT)lp);
        return TRUE;
    case WM_CTLCOLORSTATIC: {
        SetBkMode((HDC)wp, TRANSPARENT);
        SetTextColor((HDC)wp, set_text_color());
        return (LRESULT)(g_card_brush ? g_card_brush : (HBRUSH)(COLOR_BTNFACE + 1));
    }
    case WM_CTLCOLOREDIT: {
        SetBkMode((HDC)wp, OPAQUE);
        SetTextColor((HDC)wp, set_text_color());
        SetBkColor((HDC)wp, g_dark ? set_edit_color() : RGB(0xFB, 0xFB, 0xFB));
        return (LRESULT)(g_edit_brush ? g_edit_brush : GetStockObject(WHITE_BRUSH));
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        /* 字段控件：开关立即生效，下拉打开自绘列表 */
        if (id >= 1000 && id < 1000 + g_field_count) {
            Field* f = &g_fields[id - 1000];
            if (f->type == F_BOOL || f->type == F_AUTO) {
                if (f->disabled) return 0;      /* 条件不满足：不给开 */
                f->state = f->state ? 0 : 1;
                if (f->type == F_BOOL) {
                    *(int*)f->target = f->state;
                } else {
                    wchar_t exe[MAX_PATH * 2] = {0};
                    GetModuleFileNameW(NULL, exe, MAX_PATH * 2 - 1);
                    autostart_set(f->state, exe);
                }
                if (f->h) InvalidateRect(f->h, NULL, TRUE);
                apply_live();
            } else if (f->type == F_CHOICE || f->type == F_THEME) {
                combo_open(h, id - 1000);
            }
            return 0;
        }
        if (id >= 2100 && id < 2100 + g_field_count) {
            int i = id - 2100;
            if (i < g_field_count && g_fields[i].type == F_PATH) { pick_image(i); apply_live(); }
            return 0;
        }
        if (id >= 2000 && id < 2000 + g_field_count) {
            int i = id - 2000;
            if (i < g_field_count && g_fields[i].type == F_COLOR) { pick_color(i); apply_live(); }
            return 0;
        }
        if (id >= 100 && id < 100 + PAGE_COUNT) {
            int np = id - 100;
            if (np != g_page) {
                g_page = np;
                g_page_scroll = 0;
                combo_close();
                layout_fields(h);
                for (int i = 0; i < PAGE_COUNT; i++) InvalidateRect(g_nav[i], NULL, TRUE);
                InvalidateRect(h, NULL, TRUE);
            }
            return 0;
        }
        if (id == 1) { /* 保存：立即写盘并应用 */
            do_save();
            DestroyWindow(h);
            return 0;
        }
        if (id == 2) { /* 取消：回滚到打开时的状态，撤销即时生效的改动 */
            combo_close();
            *g_cfg = g_snap;
            g_dirty = 0;
            if (g_wnd) KillTimer(g_wnd, TIMER_APPLY);
            if (g_on_saved) g_on_saved();
            DestroyWindow(h);
            return 0;
        }
        if (id == 3) { /* 恢复默认：立即生效 */
            Config d;
            config_defaults(&d);
            d.apps = g_cfg->apps;
            d.app_count = g_cfg->app_count;
            d.extra_count = g_cfg->extra_count;
            memcpy(d.extra_keys, g_cfg->extra_keys, sizeof(d.extra_keys));
            memcpy(d.extra_raw, g_cfg->extra_raw, sizeof(d.extra_raw));
            *g_cfg = d;
            g_snap = d;
            for (int i = 0; i < g_field_count; i++) {
                if (g_fields[i].h) DestroyWindow(g_fields[i].h);
                if (g_fields[i].h2) DestroyWindow(g_fields[i].h2);
                if (g_fields[i].hl) DestroyWindow(g_fields[i].hl);
            }
            build_fields();
            layout_fields(h);
            init_values(h);
            InvalidateRect(h, NULL, TRUE);
            apply_live();
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_APPLY);
        combo_close();
        flush_save();
        if (g_bg_brush) { DeleteObject(g_bg_brush); g_bg_brush = NULL; }
        if (g_card_brush) { DeleteObject(g_card_brush); g_card_brush = NULL; }
        if (g_card_pen) { DeleteObject(g_card_pen); g_card_pen = NULL; }
        if (g_edit_brush) { DeleteObject(g_edit_brush); g_edit_brush = NULL; }
        for (int i = 0; i < g_field_count; i++) {
            g_fields[i].h = NULL;
            g_fields[i].h2 = NULL;
            g_fields[i].hl = NULL;
        }
        for (int i = 0; i < PAGE_COUNT; i++) g_nav[i] = NULL;
        g_about = NULL;
        g_wnd = NULL;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* 包装：处理消息期间切到 DPI 感知，保证本窗口内部坐标始终为物理像素 */
static LRESULT CALLBACK set_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    void* old = dpi_enter();
    LRESULT r = set_proc_inner(h, msg, wp, lp);
    dpi_leave(old);
    return r;
}

int settings_alive(void)
{
    return (g_wnd && IsWindow(g_wnd)) ? 1 : 0;
}

void settings_open(HWND owner, Config* cfg, const wchar_t* cfg_path, void (*on_saved)(void))
{
    (void)owner;

    /* 整个创建过程在 DPI 感知上下文内完成，窗口即按物理像素布局 */
    void* oldctx = dpi_enter();

    if (g_wnd) {
        dpi_leave(oldctx);
        SetForegroundWindow(g_wnd);
        return;
    }
    g_cfg = cfg;
    g_snap = *cfg;          /* 取消时回滚到打开设置时的状态 */
    g_dirty = 0;
    g_on_saved = on_saved;
    wcsncpy(g_cfg_path, cfg_path, MAX_PATH * 2 - 1);
    g_cfg_path[MAX_PATH * 2 - 1] = 0;

    g_sd = dpi_detect();
    g_dark = set_dark();

    if (!g_registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = set_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"EdgeDockSettings";
        wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
        RegisterClassExW(&wc);
        g_registered = 1;
    }

    if (g_font)      { DeleteObject(g_font);      g_font = NULL; }
    if (g_font_nav)  { DeleteObject(g_font_nav);  g_font_nav = NULL; }
    if (g_font_title){ DeleteObject(g_font_title);g_font_title = NULL; }
    if (g_font_brand){ DeleteObject(g_font_brand);g_font_brand = NULL; }
    if (g_font_page) { DeleteObject(g_font_page); g_font_page = NULL; }
    g_font = CreateFontW(-Z(12), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_font_nav = CreateFontW(-Z(14), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_font_brand = CreateFontW(-Z(16), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                               DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_font_page = CreateFontW(-Z(22), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                              DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_font_title = CreateFontW(-Z(28), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

    build_fields();

    RECT rc = { 0, 0, WIN_W, WIN_H };
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&rc, st, FALSE);
    int tw = rc.right - rc.left, th = rc.bottom - rc.top;
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (th > sh - Z(40)) { th = sh - Z(40); }
    int px = (sw - tw) / 2, py = (sh - th) / 2;
    if (py < Z(10)) py = Z(10);

    g_wnd = CreateWindowExW(WS_EX_TOPMOST, L"EdgeDockSettings", L"EdgeDock 设置",
                            st, px, py, tw, th,
                            NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_wnd) { slog("CreateWindow fail err=%lu", GetLastError()); dpi_leave(oldctx); return; }

    /* 底部按钮：保存（强调色）/ 取消 / 恢复默认 */
    {
        int by = WIN_H - Z(52);
        int bw = Z(96), bh = Z(32);
        HWND ok = CreateWindowExW(0, L"BUTTON", L"保存",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                  WIN_W - Z(24) - bw, by, bw, bh, g_wnd, (HMENU)1, NULL, NULL);
        HWND cc = CreateWindowExW(0, L"BUTTON", L"取消",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                  WIN_W - Z(24) - bw * 2 - Z(8), by, bw, bh, g_wnd, (HMENU)2, NULL, NULL);
        HWND rd = CreateWindowExW(0, L"BUTTON", L"恢复默认",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                  CARD_L, by, bw, bh, g_wnd, (HMENU)3, NULL, NULL);
        set_font(ok); set_font(cc); set_font(rd);
    }

    apply_titlebar(g_wnd);
    slog("settings_wnd=%p sd=%.3f size=%dx%d err=%lu", (void*)g_wnd, g_sd, tw, th, GetLastError());
    ShowWindow(g_wnd, SW_SHOW);
    SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    apply_titlebar(g_wnd);
    SetForegroundWindow(g_wnd);
    InvalidateRect(g_wnd, NULL, TRUE);

    dpi_leave(oldctx);
}
