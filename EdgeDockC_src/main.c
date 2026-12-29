/* EdgeDock v0.8 ―侧边玻璃 Dock / 信息面板
 * 布局与交互参PixelPerch（胶面板 morph、顶部图标栏、分区内容毛玻璃、自动避让全屏）
 * 但保EdgeDock 全部功能：分/ 侄/ / 拖拽排序 / 拖拽调尺/ 设置面板 / 配置写回 / 机自¤
 * Win32 + GDI，无方依赁
 */
#include "edock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdarg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <objbase.h>
#include <shobjidl.h>
#include <iphlpapi.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <tlhelp32.h>

#define CLS_NAME L"EdgeDockClass"
#define TIMER_ANIM 1
#define TIMER_POLL 2
#define TIMER_TICK 3
#define ANIM_STEPS 16
#define ANIM_INTERVAL 11
#define HOTKEY_ID 1

void ed_icon_cache_clear(void);

/* 标签超长用省略号收尾，避免溢出 */
static void ellipsize_label(wchar_t* out, int cap, const wchar_t* src, int maxw, int fpx)
{
    wcsncpy(out, src, cap - 1);
    out[cap - 1] = 0;
    if (maxw <= 0 || ed_text_width(out, fpx) <= maxw) return;
    wchar_t tmp[160];
    int n = (int)wcslen(out);
    while (n >= 0) {
        int k = (n < cap - 3) ? n : cap - 3;
        wcsncpy(tmp, out, k);
        tmp[k] = 0;
        wcscat(tmp, L"\u2026");
        if (ed_text_width(tmp, fpx) <= maxw || k == 0) {
            wcsncpy(out, tmp, cap - 1);
            out[cap - 1] = 0;
            return;
        }
        n--;
    }
}


/* 命中编码 */
#define HIT_NONE     (-1)
#define HIT_TAB_APP  1000
#define HIT_TAB_NOTE 1001
#define HIT_BTN_SET  1100
#define HIT_BTN_HIDE 1101
#define HIT_NOTE_NEW 2100
#define HIT_NOTE_PREV 2101
#define HIT_NOTE_NEXT 2102
#define HIT_NOTE_BACK 2105
#define HIT_NOTE_DEL 2103
#define HIT_NOTE_TITLE 2104
#define HIT_NOTE_ITEM 2000
#define HIT_NOTE_BODY 2300
#define HIT_SYS_TASKMGR 3100

/* v0.7：Win11 Win+V 板历史，工具页整页移除，页收故 */
enum { TAB_APPS = 0, TAB_NOTES = 1, TAB_SYS = 2 };
#define TAB_COUNT 3

static Config    g_cfg;
static wchar_t   g_cfg_path[MAX_PATH];
static HWND      g_hwnd;
static double    g_dpi = 1.0;
static int       g_mon_x, g_mon_y, g_mon_w, g_mon_h;
static HDC       g_memdc;
static HBITMAP   g_dib;
static uint32_t* g_bits;
static int       g_dib_w, g_dib_h;
static int       g_x, g_y, g_w, g_h;        /* 窗口屏幕矩形 */
static int       g_sh;                      /* 阴影边距 */
static int       g_panel_w, g_panel_h;      /* 面板尺（不影！*/

static int g_expanded, g_animating, g_anim_dir, g_anim_step;
static int g_expanded_target;               /* 动画 展开 0 收起 */
static int g_hover = HIT_NONE;

/* v0.7：批量删除（应用页选） */
#define BULK_MAX 512
#define HIT_BULK_DEL    4501
#define HIT_BULK_CANCEL 4502
#define HIT_BULK_ALL    4503
#define HIT_BULK_BACK   4504
#define HIT_BULK_ITEM   4600
static int g_bulk;
static int g_bulk_confirm;
static unsigned char g_bulk_sel[BULK_MAX];
static void bulk_enter(void);
static void bulk_exit(void);
static void bulk_apply(void);
static int bulk_bar_h(void);
static int g_tab = TAB_APPS;
static int g_thin_mode = 0;        /* 大化窗口时缩成细*/
static int g_last_min = -1;        /* 收起态时钟分钟缓*/
static int g_scroll, g_note_scroll, g_body_scroll;

/* 视图 */
static AppItem* g_view;
static int      g_view_count;
static int      g_in_group;
static AppItem* g_group_item;

/* 侄*/
static AppItem* g_notes[MAX_APPS];
static int      g_note_count;
static AppItem* g_sel_note;

/* v0.7：剪贴板历史已移除（Win+V ），相关状一并删*/

/* 便编辑：浮层主窗+ 处EDIT（在主窗口之上，?常获得键盘输入） */
static HWND     g_note_host;
static HWND     g_note_edit;
static AppItem* g_note_edit_owner;
static HBRUSH   g_edit_brush;
static HFONT    g_edit_font;
static COLORREF g_edit_bg;
static int      g_note_ph;        /* 空便签的灰色占位提示怀*/
static int      g_note_key_grab;  /* 编辑期间临时摘掉主窗 NOACTIVATE */
static WNDPROC  g_note_edit_old;
static int      g_need_repaint;   /* edit overlay hidden/committed, ask the view to repaint */
static int      g_edit_font_px;   /* 当前编辑字号，text_size 变化时重廉*/
#define NOTE_PH_TEXT L"在这里输入便签内容…"

/* 原地命名（资源管理器式内联重命名：不另开窗口，直接盖在名字上！*/
static HWND     g_nm_host;
static HWND     g_nm_edit;
static WNDPROC  g_nm_old;
static AppItem* g_nm_owner;
static int      g_nm_mode;        /* 0=应用条目 1=便签页标颁*/
static int      g_nm_di;          /* 应用条目显示索引 */
static int      g_nm_is_new;      /* 1 = 新建后首次命吁*/
static int      g_nm_closing;
static HFONT    g_nm_font;
static int      g_nm_font_px;
static HBRUSH   g_nm_brush;

/* 交互 */
static int   g_lbtn_prev;
static POINT g_down_pt;
static int   g_pressed;        /* 按下的命*/
static int   g_drag_active, g_drag_from, g_drag_target;
static int   g_resize_active;
static int   g_resize_w0, g_resize_h0;
static int   g_zone;           /* 1 条目 2 tab 3 侄 body 5 resize */
static int   g_hidden_by_fs;
static int   g_pinned;
static int   g_pin_by_settings;         /* 呼出后钉住，不因鼠标离开收起 */
static int   g_hidden_by_max;  /* 大化窗口时完全隐*/
static DWORD g_show_deadline, g_hide_deadline;

/* 背景/亚克*/
static uint32_t* g_bg_px;
static int g_bg_w, g_bg_h;
static uint32_t* g_acr_px;
static int g_acr_w, g_acr_h;
static int g_acr_lum = -1;   /* 抓屏区域平均亮度：判断桌面底色是否和文字撞色 */

/* 绘制几何*/
#define S(v) ed_sc(v)
static int bulk_bar_h(void) { return g_bulk ? S(30) : 0; }

/* ---------------- 日志 ---------------- */
static void dbg_log(const char* fmt, ...)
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
    static char b[4][1024];
    static int i = 0;
    char* o = b[i = (i + 1) % 4];
    o[0] = 0;
    if (s) WideCharToMultiByte(CP_UTF8, 0, s, -1, o, 1024, NULL, NULL);
    return o;
}

static uint32_t argb_of(COLORREF c, int a)
{
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    return ((uint32_t)a << 24) | ((uint32_t)GetRValue(c) << 16) |
           ((uint32_t)GetGValue(c) << 8) | (uint32_t)GetBValue(c);
}

/* ---------------- Win11 Fluent 一---------------
  theme: 0=跟随系统 1=浅色 2=深色 3=经典（沿用配的自定义配色
  浅色 Mica 参色 #F3F3F3 / 文字 #1A1A1A / 描边 rgba(0,0,0,0.06~0.10)
  深色 Mica 参色 #202020 / 文字 #FFFFFF
   Win11 强调色取系统强调色，取不到时用默认 Win11 蓝色 #0067C0            */
static int      g_w11_dark = 0;
static COLORREF g_w11_accent = RGB(0x00, 0x67, 0xC0);

static void w11_reg_dword(const wchar_t* sub, const wchar_t* name, DWORD* out)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    DWORD v = 0, sz = sizeof(v), type = 0;
    if (RegQueryValueExW(k, name, NULL, &type, (BYTE*)&v, &sz) == ERROR_SUCCESS &&
        type == REG_DWORD && sz == sizeof(v))
        *out = v;
    RegCloseKey(k);
}

static void w11_theme_init(void)
{
    DWORD light = 1;
    w11_reg_dword(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                  L"AppsUseLightTheme", &light);

    if (g_cfg.theme == 1) g_w11_dark = 0;
    else if (g_cfg.theme == 2) g_w11_dark = 1;
    else if (g_cfg.theme == 3) g_w11_dark = 0;
    else g_w11_dark = light ? 0 : 1;

    DWORD acc = 0;
    w11_reg_dword(L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", &acc);
    if (acc && (acc & 0x00FFFFFF)) {
    /* AccentColor 0xAABBGGRR 存放 */
        g_w11_accent = RGB(acc & 0xFF, (acc >> 8) & 0xFF, (acc >> 16) & 0xFF);
    } else {
        g_w11_accent = RGB(0x00, 0x67, 0xC0);
    }
}

static int w11_classic(void) { return g_cfg.theme == 3; }

static const wchar_t* w11_theme_name(void)
{
    if (g_cfg.theme == 1) return L"light";
    if (g_cfg.theme == 2) return L"dark";
    if (g_cfg.theme == 3) return L"classic";
    return L"auto";
}

static COLORREF w11_panel(void)
{
    if (w11_classic()) return g_cfg.bg_color;
    return g_w11_dark ? RGB(0x20, 0x20, 0x20) : RGB(0xF3, 0xF3, 0xF3);
}

/* 收起条底色：统一使用设置里的"收起条颜色"，各主题都生效 */
static COLORREF w11_pill(void)
{
    return g_cfg.hidden_color;
}

static COLORREF w11_text(void)
{
    if (w11_classic()) return g_cfg.text_color;
    return g_w11_dark ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x1A, 0x1A, 0x1A);
}

/* 叠加基色：浅色主题叠黑，深色主题叠白（Fluent hover/描边都是浅） */
static COLORREF w11_neutral(void)
{
    if (w11_classic()) return g_cfg.hover_color;
    return g_w11_dark ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x00, 0x00, 0x00);
}

static uint32_t w11_accent_argb(int a) { return argb_of(g_w11_accent, a); }

/* 感知亮度 0..255：用来判断两块颜色够不够分得开 */
static int lum_ref(COLORREF c)
{
    return (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) / 1000;
}

static int lum32(uint32_t c)
{
    return ((int)((c >> 16) & 0xFF) * 299 + (int)((c >> 8) & 0xFF) * 587 +
            (int)(c & 0xFF) * 114) / 1000;
}

/* 收起条上的指示条颜色：靠对比度自动选黑白（时间胶囊已移除，不再有自定色） */
static COLORREF w11_pill_text(void)
{
    COLORREF pc = w11_pill();
    COLORREF tc = w11_text();
    int d = lum_ref(pc) - lum_ref(tc);
    if (d < 0) d = -d;
    if (d < 96) return lum_ref(pc) > 140 ? RGB(0x00, 0x00, 0x00) : RGB(0xFF, 0xFF, 0xFF);
    return tc;
}

/* 毛玻璃/亚克力是否在用（只在经典主题绘制，这里统一口径） */
static int glass_on(void) { return w11_classic() && g_cfg.acrylic; }

/* ---------------- 视图 ---------------- */
static void reset_view(void)
{
    g_in_group = 0;
    g_group_item = NULL;
    g_view = g_cfg.apps;
    g_view_count = g_cfg.app_count;
    g_scroll = 0;
    g_hover = HIT_NONE;
}

static AppItem* disp_item(int i)
{
    if (i < 0 || i >= g_view_count) return NULL;
    return &g_view[i];
}

/* 分组指针是否仍指向配置树内的有效分组（防 realloc/重载后悬空） */
static int group_still_valid(void)
{
    if (!g_in_group || !g_group_item) return 0;
    for (int i = 0; i < g_cfg.app_count; i++) {
        AppItem* a = &g_cfg.apps[i];
        if (a == g_group_item && a->kind == KIND_GROUP) return 1;
        if (a->kind != KIND_GROUP) continue;
        for (int j = 0; j < a->child_count; j++)
            if (&a->children[j] == g_group_item && a->children[j].kind == KIND_GROUP) return 1;
    }
    return 0;
}

static int disp_count(void)
{
    if (g_in_group && g_group_item && group_still_valid()) return g_group_item->child_count; /* 返回入口已上移到标题栏，不再占格 */
    return g_view_count;
}

static void enter_group(AppItem* g)
{
    if (!g || g->kind != KIND_GROUP) return;
    g_in_group = 1;
    g_group_item = g;
    g_view = g->children;
    g_view_count = g->child_count;
    g_scroll = 0;
    g_hover = HIT_NONE;
}

static void leave_group(void)
{
    reset_view();
}

static void collect_notes(void)
{
    g_note_count = 0;
    for (int i = 0; i < g_cfg.app_count; i++) {
        AppItem* it = &g_cfg.apps[i];
        if (it->kind == KIND_NOTE) {
            if (g_note_count < MAX_APPS) g_notes[g_note_count++] = it;
        } else if (it->kind == KIND_GROUP) {
            for (int j = 0; j < it->child_count; j++) {
                if (it->children[j].kind == KIND_NOTE && g_note_count < MAX_APPS)
                    g_notes[g_note_count++] = &it->children[j];
            }
        }
    }
    int found = 0;
    for (int i = 0; i < g_note_count; i++)
        if (g_notes[i] == g_sel_note) { found = 1; break; }
    if (!found) g_sel_note = g_note_count ? g_notes[0] : NULL;
}

/* ---------------- 背景 ---------------- */
static uint32_t* scale_cover(const uint32_t* src, int sw, int sh, int dw, int dh)
{
    if (!src || sw < 1 || sh < 1 || dw < 1 || dh < 1) return NULL;
    double rs = (double)dw / sw, rt = (double)dh / sh;
    double k = (rs > rt) ? rs : rt;
    int cw = (int)(sw * k + 0.5), ch = (int)(sh * k + 0.5);
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    uint32_t* mid = ed_resize_premul(src, sw, sh, cw, ch);
    if (!mid) return NULL;
    int ox = (cw - dw) / 2, oy = (ch - dh) / 2;
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    uint32_t* out = (uint32_t*)calloc((size_t)dw * dh, 4);
    if (!out) { free(mid); return NULL; }
    for (int y = 0; y < dh; y++) {
        int sy = y + oy;
        if (sy >= ch) sy = ch - 1;
        memcpy(out + (size_t)y * dw, mid + (size_t)sy * cw + ox, (size_t)dw * 4);
    }
    free(mid);
    return out;
}

static void ensure_bg_image(int dw, int dh)
{
    if (!g_cfg.bg_image[0]) return;
    if (g_bg_px && g_bg_w == dw && g_bg_h == dh) return;
    int sw = 0, sh = 0;
    uint32_t* raw = bg_load_pixels2(g_cfg.bg_image, &sw, &sh);
    if (!raw) {
        if (!g_bg_px) dbg_log("bg load fail: %s", u8(g_cfg.bg_image));
        return;
    }
    uint32_t* sc = scale_cover(raw, sw, sh, dw, dh);
    free(raw);
    if (!sc) return;
    if (g_bg_px) free(g_bg_px);
    g_bg_px = sc;
    g_bg_w = dw;
    g_bg_h = dh;
    dbg_log("bg ready %dx%d", dw, dh);
}

/* 展开后面板的几何（与 apply_window/place_expanded 完全一致） */
static int is_top(void);
static int side_panel_x(int pw);
static void render(void);
static void blit(void);

static void expanded_geom(int* pw, int* ph, int* px, int* py)
{
    int w = S(g_cfg.dock_width), h = S(g_cfg.dock_height);
    if (w < S(120)) w = S(200);
    if (h < S(120)) h = S(160);
    if (h > g_mon_h - S(24)) h = g_mon_h - S(24);
    int x, y;
    if (is_top()) {
        x = g_mon_x + (g_mon_w - w) / 2;
        y = g_mon_y;
    } else {
        x = side_panel_x(w);
        y = g_mon_y + (g_mon_h - h) / 2;
    }
    *pw = w; *ph = h; *px = x; *py = y;
}

/* 抓屏会把窗口自己一起抓进来（收起态是胶囊条，展开态是整块面板），
 * 这里用邻近像素把那块区域抹平，模糊后看不出窗口残留。 */
static void blur_cover_self(uint32_t* px, int w, int h, int rx, int ry)
{
    if (!px) return;
    int x0 = g_x - rx, y0 = g_y - ry;
    int x1 = x0 + g_w, y1 = y0 + g_h;
    if (x1 <= 0 || y1 <= 0 || x0 >= w || y0 >= h) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x1 <= x0 || y1 <= y0) return;
    int xs = (x0 > 0) ? x0 - 1 : (x1 < w ? x1 : -1);
    int ys = (y0 > 0) ? y0 - 1 : (y1 < h ? y1 : -1);
    if (xs < 0 && ys < 0) return;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            uint32_t c;
            if (xs >= 0 && ys >= 0) {
                uint32_t a = px[(size_t)y * w + xs];
                uint32_t b = px[(size_t)ys * w + x];
                int rr = (int)((a >> 16) & 0xFF) + (int)((b >> 16) & 0xFF);
                int gg = (int)((a >> 8) & 0xFF) + (int)((b >> 8) & 0xFF);
                int bb = (int)(a & 0xFF) + (int)(b & 0xFF);
                c = 0xFF000000u | ((uint32_t)(rr / 2) << 16) |
                    ((uint32_t)(gg / 2) << 8) | (uint32_t)(bb / 2);
            } else if (xs >= 0) {
                c = px[(size_t)y * w + xs];
            } else {
                c = px[(size_t)ys * w + x];
            }
            px[(size_t)y * w + x] = c;
        }
    }
}

/* 抓"展开态面板位置"的桌面背景并模糊缓存。
 * 要点：必须按展开后的目标几何抓。收起时 g_panel_w/h 还是胶囊尺寸，
 * 若按当前尺寸抓，缓存尺寸和展开后的面板对不上，draw_bg_layer 会整块丢弃，
 * 表现就是"第一次能看到毛玻璃，收起再展开就没了"。 */
static void grab_acrylic(int force)
{
    if (!g_cfg.acrylic) return;
    if (!w11_classic()) return;   /* 亚克力只在经典主题下绘制 */

    int w, h, x, y;
    expanded_geom(&w, &h, &x, &y);
    if (w < 2 || h < 2) return;
    if (!force && g_acr_px && g_acr_w == w && g_acr_h == h) return;

    int rad = S(26);
    if (rad < 8) rad = 10;

    uint32_t* px = NULL;
    if (g_expanded && !g_animating) {
        /* 已展开：窗口正压在面板区域上，先隐一帧再抓，避免把自身内容糊上去 */
        if (g_bits && g_dib_w > 0 && g_dib_h > 0) {
            memset(g_bits, 0, (size_t)g_dib_w * g_dib_h * 4);
            blit();
        }
        px = bg_grab_blur(x, y, w, h, rad);
        render();
        blit();
    } else {
        px = bg_grab_blur(x, y, w, h, rad);
        blur_cover_self(px, w, h, x, y);
    }

    if (px) {
        /* 顺手算一下平均亮度，后面用来自适应面板遮罩强度 */
        long long sum = 0;
        int cnt = 0;
        long long total = (long long)w * h;
        for (long long i = 0; i < total; i += 7) { sum += lum32(px[i]); cnt++; }
        g_acr_lum = cnt ? (int)(sum / cnt) : -1;
        if (g_acr_px) free(g_acr_px);
        g_acr_px = px;
        g_acr_w = w;
        g_acr_h = h;
        dbg_log("acrylic %dx%d @%d,%d lum=%d", w, h, x, y, g_acr_lum);
    } else {
        dbg_log("acrylic grab failed");
    }
}

/* 背景层：允许缓存尺寸与当前面板尺寸不同（展开动画会逐帧改变尺寸），
 * 采样时按比例映射，动画过程中毛玻璃不断层。 */
static void draw_bg_layer(int ox, int oy)
{
    uint32_t* ov = NULL;
    int sw = 0, sh = 0;
    if (g_cfg.acrylic && g_acr_px && g_acr_w > 1 && g_acr_h > 1) {
        ov = g_acr_px; sw = g_acr_w; sh = g_acr_h;
    } else {
        ensure_bg_image(g_panel_w, g_panel_h);
        if (g_bg_px && g_bg_w > 1 && g_bg_h > 1) { ov = g_bg_px; sw = g_bg_w; sh = g_bg_h; }
    }
    if (!ov) return;
    int k = g_cfg.acrylic ? 78 : 218;
    if (g_cfg.acrylic) {
        /* 毛玻璃必须以面板色（背景颜色）为主导：桌面只做隐约纹理。
         * 否则浅色桌面把整块面板冲白，背景颜色与文字对比度一起丢。 */
        int bl = lum_ref(w11_panel());
        int dl = (g_acr_lum >= 0) ? g_acr_lum : bl;
        int tl = lum_ref(w11_text());
        for (; k >= 24; k -= 6) {
            int mix = (bl * (255 - k) + dl * k) / 255;
            int eff = (mix * 240 + dl * 15) / 255;
            int dd = eff - tl;
            if (dd < 0) dd = -dd;
            if (dd >= 110) break;
        }
        if (k < 24) k = 24;
    }
    int ik = 255 - k;
    int exact = (sw == g_panel_w && sh == g_panel_h);
    for (int y = 0; y < g_panel_h; y++) {
        int ty = oy + y;
        if (ty < 0 || ty >= g_dib_h) continue;
        int sy = exact ? y : (int)((long long)y * sh / g_panel_h);
        if (sy >= sh) sy = sh - 1;
        if (sy < 0) sy = 0;
        uint32_t* drow = g_bits + (size_t)ty * g_dib_w;
        const uint32_t* srow = ov + (size_t)sy * sw;
        for (int x = 0; x < g_panel_w; x++) {
            int tx = ox + x;
            if (tx < 0 || tx >= g_dib_w) continue;
            uint32_t d = drow[tx];
            uint32_t da = d & 0xFF000000u;
            if (!da) continue;
            int sx = exact ? x : (int)((long long)x * sw / g_panel_w);
            if (sx >= sw) sx = sw - 1;
            if (sx < 0) sx = 0;
            uint32_t sp = srow[sx];
            int rr = (int)((d >> 16) & 0xFF) * ik / 255 + (int)((sp >> 16) & 0xFF) * k / 255;
            int gg = (int)((d >> 8) & 0xFF) * ik / 255 + (int)((sp >> 8) & 0xFF) * k / 255;
            int bb = (int)(d & 0xFF) * ik / 255 + (int)(sp & 0xFF) * k / 255;
            drow[tx] = da | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
        }
    }
}

/* ---------------- 布局 ---------------- */
typedef struct {
    int pad, gap, cols, cell, icon, text_h, item_h;
    int ax, ay, aw, ah;          /* 内区（面板部坐标！*/
} Layout;

static int tabbar_h(void) { return S(46); }

static int text_font_px(void) { return ed_text_font_px(g_cfg.text_size); }

static Layout layout_calc(void)
{
    Layout L;
    L.pad = S(g_cfg.padding);
    L.gap = S(g_cfg.spacing);
    L.cols = g_cfg.columns;
    if (L.cols < 1) L.cols = 1;
    L.ax = L.pad;
    L.ay = tabbar_h() + S(4) + (g_tab == TAB_APPS ? bulk_bar_h() : 0);
    L.aw = g_panel_w - L.pad * 2;
    L.ah = g_panel_h - L.ay - L.pad;
    if (L.aw < 20) L.aw = 20;
    if (L.ah < 20) L.ah = 20;

    int half = L.gap / 2;
    int avail = L.aw - L.cols * half * 2;
    L.cell = avail / L.cols;
    if (L.cell < S(34)) L.cell = S(34);

    int margin = S(g_cfg.icon_margin);
    if (g_cfg.icon_size > 0) {
        L.icon = S(g_cfg.icon_size);
        if (L.icon > L.cell - S(2)) L.icon = L.cell - S(2);
    } else {
        L.icon = L.cell - margin;
    }
    if (L.icon < S(16)) L.icon = S(16);

    L.text_h = g_cfg.show_text ? text_font_px() + S(5) : 0;
    L.item_h = L.cell + L.text_h + L.gap;
    return L;
}

static int grid_content_h(int count, Layout L)
{
    int rows = (count + L.cols - 1) / L.cols;
    if (rows < 1) rows = 1;
    return rows * L.item_h + L.pad;
}

/* 内区可视高度：layout_calc L.ah 致（底部留出 padding*/
static int apps_view_h(Layout L)
{
    int vh = g_panel_h - L.ay - L.pad;
    return vh > 0 ? vh : 0;
}

/* 内高度：最后一行不再叠加间距，避免滚到底时滑出*/
static int apps_content_h(int count, Layout L)
{
    int rows = (count + L.cols - 1) / L.cols;
    if (rows < 1) rows = 1;
    int h = rows * L.item_h - L.gap;
    return h > 0 ? h : 0;
}

/* 应用页最大滚动量（渲染滚滚动条共用同一口径*/
static int apps_scroll_max(void)
{
    if (g_tab != TAB_APPS) return 0;
    Layout L = layout_calc();
    int m = apps_content_h(disp_count(), L) - apps_view_h(L);
    return m > 0 ? m : 0;
}

static void item_rect(int idx, Layout L, int* rx, int* ry, int* rw, int* rh)
{
    int col = idx % L.cols;
    int row = idx / L.cols;
    int half = L.gap / 2;
    *rx = L.ax + half + col * (L.cell + half * 2);
    *ry = L.ay + row * L.item_h - g_scroll;
    *rw = L.cell;
    *rh = L.item_h - L.gap;
}

/* ---------------- 图形片---------------- */
static void seg(uint32_t* px, int W, int H,
                double x0, double y0, double x1, double y1,
                double r, uint32_t color)
{
    double bx0 = fmin(x0, x1) - r - 2, bx1 = fmax(x0, x1) + r + 2;
    double by0 = fmin(y0, y1) - r - 2, by1 = fmax(y0, y1) + r + 2;
    int ax = (int)floor(bx0), bx = (int)ceil(bx1);
    int ay = (int)floor(by0), by = (int)ceil(by1);
    if (ax < 0) ax = 0;
    if (ay < 0) ay = 0;
    if (bx > W) bx = W;
    if (by > H) by = H;
    double dx = x1 - x0, dy = y1 - y0;
    double len2 = dx * dx + dy * dy;
    for (int y = ay; y < by; y++) {
        uint32_t* row = px + (size_t)y * W;
        for (int x = ax; x < bx; x++) {
            double cxp = x + 0.5, cyp = y + 0.5;
            double t = 0;
            if (len2 > 1e-9) {
                t = ((cxp - x0) * dx + (cyp - y0) * dy) / len2;
                if (t < 0) t = 0;
                if (t > 1) t = 1;
            }
            double px0 = x0 + dx * t, py0 = y0 + dy * t;
            double ddx = cxp - px0, ddy = cyp - py0;
            double d = sqrt(ddx * ddx + ddy * ddy);
            double k = r - d;
            if (k <= 0) continue;
            double a = (k < 1) ? k : 1.0;
            int sa = (int)(((color >> 24) & 0xFF) * a);
            if (sa <= 0) continue;
            uint32_t cc = (color & 0x00FFFFFF) | ((uint32_t)sa << 24);
            int ia = 255 - sa;
            uint32_t d0 = row[x];
            int dr = (int)((d0 >> 16) & 0xFF), dg = (int)((d0 >> 8) & 0xFF);
            int db = (int)(d0 & 0xFF), da = (int)((d0 >> 24) & 0xFF);
            int sr = (int)((color >> 16) & 0xFF), sg = (int)((color >> 8) & 0xFF);
            int sb = (int)(color & 0xFF);
            int oa = sa + da * ia / 255;
            int orr = (sr * sa + dr * da * ia / 255) / (oa ? oa : 1);
            int og = (sg * sa + dg * da * ia / 255) / (oa ? oa : 1);
            int ob = (sb * sa + db * da * ia / 255) / (oa ? oa : 1);
            row[x] = ((uint32_t)oa << 24) | ((uint32_t)orr << 16) | ((uint32_t)og << 8) | (uint32_t)ob;
        }
    }
}

/* 齿轮图标：像素级 SDF + 3x3 超采样，保证小尺寸也对称清晰 */
static void gear_icon(uint32_t* px, int W, int H, double cx, double cy, double s, uint32_t col)
{
    const double PI2 = 6.283185307179586;
    double ringR = s * 0.20;
    double th = s * 0.13;
    if (th < 1.6) th = 1.6;
    double ro = s * 0.42;
    double toothW = th * 1.1;
    int half = (int)(ro + 2.0);
    int sa = (int)((col >> 24) & 0xFF);
    int sr = (int)((col >> 16) & 0xFF), sg = (int)((col >> 8) & 0xFF), sb = (int)(col & 0xFF);
    const int N = 3;
    for (int y = (int)cy - half; y <= (int)cy + half; y++) {
        if (y < 0 || y >= H) continue;
        for (int x = (int)cx - half; x <= (int)cx + half; x++) {
            if (x < 0 || x >= W) continue;
            int hit = 0;
            for (int sy = 0; sy < N; sy++) {
                for (int sx = 0; sx < N; sx++) {
                    double dxs = (double)x + (sx + 0.5) / N - cx;
                    double dys = (double)y + (sy + 0.5) / N - cy;
                    double r = sqrt(dxs * dxs + dys * dys);
                    if (r > ro) continue;
                    if (fabs(r - ringR) <= th / 2.0) { hit++; continue; }
                    if (r > ringR - th / 2.0) {
                        double a = atan2(dys, dxs);
                        double u = a + PI2 * 10.0;
                        double cell = PI2 / 8.0;
                        u = fmod(u, cell);
                        double da = u - cell / 2.0;
                        if (fabs(da) * r <= toothW / 2.0) { hit++; continue; }
                    }
                }
            }
            if (!hit) continue;
            int cov = hit * 255 / (N * N);
            int ea = sa * cov / 255;
            if (ea <= 0) continue;
            uint32_t* p = px + (size_t)y * W + x;
            uint32_t d = *p;
            int da2 = (int)((d >> 24) & 0xFF);
            int dr = (int)((d >> 16) & 0xFF), dg = (int)((d >> 8) & 0xFF), db = (int)(d & 0xFF);
            int ia = 255 - ea;
            int oa = ea + da2 * ia / 255;
            if (oa <= 0) { *p = 0; continue; }
            int orr = (sr * ea + dr * da2 * ia / 255) / oa;
            int og = (sg * ea + dg * da2 * ia / 255) / oa;
            int ob = (sb * ea + db * da2 * ia / 255) / oa;
            *p = ((uint32_t)oa << 24) | ((uint32_t)orr << 16) | ((uint32_t)og << 8) | (uint32_t)ob;
        }
    }
}

/* 图标字形 应用 1 侄2 设置 3 收起 4 加号 */
static void glyph(uint32_t* px, int W, int H, int cx, int cy, int sz, int id, uint32_t col)
{
    int s = sz;
    int t = s / 7;
    if (t < 2) t = 2;
    if (id == 0) {
        int b = s * 4 / 10;
        int d = s / 12;
        ed_fill_round(px, W, H, cx - b - d / 2, cy - b - d / 2, cx - d / 2, cy - d / 2, s / 9, col);
        ed_fill_round(px, W, H, cx + d / 2, cy - b - d / 2, cx + b + d / 2, cy - d / 2, s / 9, col);
        ed_fill_round(px, W, H, cx - b - d / 2, cy + d / 2, cx - d / 2, cy + b + d / 2, s / 9, col);
        ed_fill_round(px, W, H, cx + d / 2, cy + d / 2, cx + b + d / 2, cy + b + d / 2, s / 9, col);
    } else if (id == 1) {
        int b = s * 4 / 10;
        ed_stroke_round(px, W, H, cx - b, cy - b, cx + b, cy + b, s / 9, (double)t, col, 1);
        seg(px, W, H, cx - b + t * 2, cy - b / 3, cx + b - t * 2, cy - b / 3, t / 2.0, col);
        seg(px, W, H, cx - b + t * 2, cy + b / 3, cx + b - t * 2, cy + b / 3, t / 2.0, col);
    } else if (id == 2) {
        /* Fluent/Win11 风格齿轮 */
        gear_icon(px, W, H, (double)cx, (double)cy, (double)s, col);
    } else if (id == 3) {
        int b = s * 3 / 10;
        seg(px, W, H, cx - b, cy - b, cx + b / 2, cy, t / 2.0 + 0.4, col);
        seg(px, W, H, cx - b, cy + b, cx + b / 2, cy, t / 2.0 + 0.4, col);
    } else if (id == 4) {
        int b = s * 3 / 10;
        seg(px, W, H, cx - b, cy, cx + b, cy, t / 2.0 + 0.2, col);
        seg(px, W, H, cx, cy - b, cx, cy + b, t / 2.0 + 0.2, col);
    } else if (id == 7) {
        /* 便签：右上折角的纸片 + 内容短线（区别于记事本/文档图标） */
        int b = s * 4 / 10;
        int f = s * 3 / 10;
        if (f < 3) f = 3;
        double lw = t / 2.0 + 0.5;
        seg(px, W, H, cx - b, cy - b, cx - b, cy + b, lw, col);              /* 左边 */
        seg(px, W, H, cx - b, cy + b, cx + b, cy + b, lw, col);              /* 底边 */
        seg(px, W, H, cx + b, cy + b, cx + b, cy - b + f, lw, col);          /* 右边（上半留折角） */
        seg(px, W, H, cx - b, cy - b, cx + b - f, cy - b, lw, col);          /* 顶边（右侧留折角） */
        seg(px, W, H, cx + b - f, cy - b, cx + b, cy - b + f, lw, col);      /* 折角斜边 */
        seg(px, W, H, cx - b + t, cy - b / 4, cx + b - t, cy - b / 4, lw * 0.8, col);
        seg(px, W, H, cx - b + t, cy + b / 4 + 1, cx + b - t * 3, cy + b / 4 + 1, lw * 0.8, col);
    } else if (id == 6) {
        int b = s * 4 / 10;
        static const int hs[4] = { 5, 9, 3, 7 };
        int bw = t + 1;
        for (int i = 0; i < 4; i++) {
            int bx = cx - b + i * (b * 2 / 4) + (b * 2 / 4 - bw) / 2;
            int bh = b * hs[i] / 10;
            ed_fill_round(px, W, H, bx, cy + b - bh, bx + bw, cy + b, bw / 2.0 + 0.3, col);
        }
    } else if (id == 5) {
        int b = s * 4 / 10;
        int yy[2] = { -b / 2, b / 2 };
        double kx[2] = { -b / 3.0, b / 3.0 };
        for (int i = 0; i < 2; i++) {
            seg(px, W, H, cx - b, cy + yy[i], cx + b, cy + yy[i], t / 2.0, col);
            int r2 = t;
            ed_fill_round(px, W, H, cx + (int)kx[i] - r2, cy + yy[i] - r2,
                          cx + (int)kx[i] + r2, cy + yy[i] + r2, r2, col);
        }
    }
}

/* ---------------- 渲染 ---------------- */
static void now_hm(wchar_t* out, int cap)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snwprintf(out, cap - 1, L"%02d:%02d", st.wHour, st.wMinute);
    out[cap - 1] = 0;
}

static void now_ymd(wchar_t* out, int cap)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    static const wchar_t* wk[] = { L"日", L"一", L"二", L"三", L"四", L"五", L"六" };
    int wd = st.wDayOfWeek;
    if (wd < 0 || wd > 6) wd = 0;
    _snwprintf(out, cap - 1, L"%d月%d日 周%s", st.wMonth, st.wDay, wk[wd]);
    out[cap - 1] = 0;
}

static void render_tabbar(int ox, int oy)
{
    int h = tabbar_h();
    int col = argb_of(w11_text(), 255);
    int dim = argb_of(w11_text(), glass_on() ? 190 : (w11_classic() ? 150 : 160));
    int fill_hot = g_w11_dark ? 18 : 12;

  /* Win11 导航栏：4 32x36 的圆角项，激活项 = 强调色图+ 底部 3px 指示*/
    int bw = S(36), bh = S(32), bstep = S(38), bx0 = S(6);
    static const int gid[TAB_COUNT] = { 0, 7, 6 };
    int cy = oy + h / 2;

    for (int i = 0; i < TAB_COUNT; i++) {
        int x = bx0 + i * bstep;
        int active = (g_tab == i);
        int hot = (g_hover == HIT_TAB_APP + i);
        if (hot && !active)
            ed_fill_round(g_bits, g_dib_w, g_dib_h,
                          ox + x, cy - bh / 2, ox + x + bw, cy + bh / 2,
                          S(4), argb_of(w11_neutral(), fill_hot));
        int ic = active ? w11_accent_argb(255) : dim;
        glyph(g_bits, g_dib_w, g_dib_h, ox + x + bw / 2, cy - S(2), S(18), gid[i], ic);
        if (active) {
            int iw = S(16), ih = S(3);
            ed_fill_round(g_bits, g_dib_w, g_dib_h,
                          ox + x + bw / 2 - iw / 2, cy + bh / 2 - ih,
                          ox + x + bw / 2 + iw / 2, cy + bh / 2,
                          ih / 2.0, w11_accent_argb(255));
        }
    }

  /* 右侧：时钟 + 设置 + 收起箭头（Win11 标题栏按钮 32x32 圆角 4） */
    int btn = S(32);
    int hidex = g_panel_w - S(12) - btn / 2;  /* 收起箭头中心，右边缘留 12px */
    int setx = hidex - btn - S(8);            /* 齿轮中心，与箭头保持 8px 间距 */

    if (g_hover == HIT_BTN_HIDE)
        ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + hidex - btn / 2, cy - btn / 2,
                      ox + hidex + btn / 2, cy + btn / 2, S(4), argb_of(w11_neutral(), fill_hot));
    if (g_hover == HIT_BTN_SET)
        ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + setx - btn / 2, cy - btn / 2,
                      ox + setx + btn / 2, cy + btn / 2, S(4), argb_of(w11_neutral(), fill_hot));

    glyph(g_bits, g_dib_w, g_dib_h, ox + setx, cy, S(20), 2, dim);
    glyph(g_bits, g_dib_w, g_dib_h, ox + hidex, cy, S(18), 3,
          (g_hover == HIT_BTN_HIDE) ? col : dim);

  /* 时间：Win11 任务栏样式两行（时间 + 日期），紧贴设置按钮左侧，可用开关关*/
    if (g_cfg.panel_clock) {
        wchar_t hm[16], md[16];
        SYSTEMTIME st;
        GetLocalTime(&st);
        _snwprintf(hm, 15, L"%02d:%02d", st.wHour, st.wMinute);
        hm[15] = 0;
        _snwprintf(md, 15, L"%02d/%02d", st.wMonth, st.wDay);
        md[15] = 0;
        int f1 = ed_text_font_px(9), f2 = ed_text_font_px(7);
        int clock_r = setx - S(20);
        int clock_l = clock_r - S(46);
        int left_limit = bx0 + (TAB_COUNT - 1) * bstep + bw + S(4);
        if (clock_l < left_limit) clock_l = left_limit;
        int cw = clock_r - clock_l;
        if (cw >= S(26)) {
            int cxm = ox + (clock_l + clock_r) / 2;
            int total = f1 + S(2) + f2;
            int ty = cy - total / 2;
            ed_draw_text(g_bits, g_dib_w, g_dib_h, cxm, ty, cw, hm, f1,
                         argb_of(w11_text(), 240));
            ed_draw_text(g_bits, g_dib_w, g_dib_h, cxm, ty + f1 + S(2), cw, md, f2,
                         argb_of(w11_text(), 165));
        }
    }

    /* Win11 导航栏底部分隔线（极淡） */
    ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + S(12), oy + h - 1,
                  ox + g_panel_w - S(12), oy + h, 0.5,
                  argb_of(w11_neutral(), g_w11_dark ? 26 : 18));
}

/* 批量工具条按0=删除/?删除=取消/返回=允*/
static void bulk_btn_rect(int which, int* bl, int* bt, int* br, int* bb)
{
    int pad = S(g_cfg.padding);
    int by = tabbar_h() + S(2);
    int bh = bulk_bar_h();
    int narrow = (g_panel_w < S(250));
    int wc = narrow ? S(34) : S(42);
    int wd = narrow ? S(40) : S(48);
    int wa = narrow ? S(30) : S(36);
    int gap = S(5);
    int cr = g_panel_w - pad, cl = cr - wc;
    int dr = cl - gap, dl = dr - wd;
    int ar = dl - gap, al = ar - wa;
    if (which == 0) { *bl = dl; *br = dr; }
    else if (which == 1) { *bl = cl; *br = cr; }
    else { *bl = al; *br = ar; }
    *bt = by + S(2);
    *bb = by + bh - S(6);
}

static int bulk_sel_count(void)
{
    int sel_n = 0;
    int n = disp_count();
    for (int i = 0; i < n && i < BULK_MAX; i++) if (g_bulk_sel[i]) sel_n++;
    return sel_n;
}

/* 用墨迹框把文字真正垂直居中到 [band_top, band_top+band_h)：em 框居中最容易视觉偏下 */
static int vcenter_top(const wchar_t* s, int fpx, int band_top, int band_h)
{
    int ink_top = 0;
    int ink_h = fpx;
    if (!s || !s[0]) return band_top + (band_h - fpx) / 2;
    ed_text_ink(s, fpx, &ink_top, &ink_h);
    if (ink_h <= 0) ink_h = fpx;
    return band_top + (band_h - ink_h) / 2 - ink_top;
}

static void render_bulk_bar(int ox, int oy)
{
    if (!g_bulk) return;
    int pad = S(g_cfg.padding);
    int by = tabbar_h() + S(2);
    int bh = bulk_bar_h();
    int bl = pad, br = g_panel_w - pad, bt = by + S(2), bb = by + bh - S(6);

    ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + bl, oy + bt, ox + br, oy + bb,
                  S(6), argb_of(w11_neutral(), g_w11_dark ? 20 : 12));

    int sel_n = bulk_sel_count();
    int fpx = ed_text_font_px(8);
    wchar_t txt[64];
    if (g_bulk_confirm)
        _snwprintf(txt, 63, L"确定删除 %d 项？", sel_n);
    else
        _snwprintf(txt, 63, L"已选 %d 项", sel_n);
    txt[63] = 0;

    int al_l, al_t, al_r, al_b;
    bulk_btn_rect(2, &al_l, &al_t, &al_r, &al_b);
    int tx0 = bl + S(7);
    int tx1 = (g_bulk_confirm ? al_r : al_l) - S(5);
    if (tx1 < tx0 + S(10)) tx1 = tx0 + S(10);
    ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + (tx0 + tx1) / 2,
                 oy + vcenter_top(txt, fpx, bt, bb - bt),
                 tx1 - tx0, txt, fpx,
                 g_bulk_confirm ? w11_accent_argb(255) : argb_of(w11_text(), 232));

    int cnt = g_bulk_confirm ? 2 : 3;
    for (int k = 0; k < cnt; k++) {
        int x0, y0, x1, y1;
        bulk_btn_rect(k, &x0, &y0, &x1, &y1);
        int primary = (k == 0 && sel_n > 0);
        COLORREF bgc = primary ? w11_accent_argb(255)
                              : argb_of(w11_neutral(), g_w11_dark ? 28 : 18);
        ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + x0, oy + y0, ox + x1, oy + y1,
                      S(4), bgc);
        const wchar_t* lab;
        if (g_bulk_confirm) lab = (k == 0) ? L"删除" : L"返回";
        else lab = (k == 0) ? L"删除" : (k == 1) ? L"取消" : L"全选";
        COLORREF tc;
        if (k == 0) tc = primary ? argb_of(RGB(255, 255, 255), 255) : argb_of(w11_text(), 110);
        else tc = argb_of(w11_text(), 230);
        ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + (x0 + x1) / 2,
                     oy + vcenter_top(lab, fpx, y0, y1 - y0),
                     x1 - x0, lab, fpx, tc);
    }
}

static void render_apps(int ox, int oy)
{
    Layout L = layout_calc();
    int n = disp_count();
    int col = argb_of(w11_text(), 255);

    render_bulk_bar(ox, oy);
    ed_set_clip_top(L.ay);   /* 内容只在标题栏下方绘制：滚出即裁掉，不再穿模盖住菜单栏 */

    for (int i = 0; i < n; i++) {
        int x, y, w, h;
        item_rect(i, L, &x, &y, &w, &h);
        if (y + h < L.ay || y > g_panel_h - L.pad) continue;

        int hot = (g_hover == i);
        int drop = (g_drag_active && g_drag_target == i && g_drag_from != i);
        int picked = (g_bulk && i < BULK_MAX && g_bulk_sel[i]);
    /* Win11 卡片：圆4，悬8% 填充，落炉= 强调色描*/
        if (hot || drop) {
            if (drop) {
                ed_fill_round(g_bits, g_dib_w, g_dib_h,
                              ox + x - L.gap / 2, oy + y, ox + x + w + L.gap / 2, oy + y + h,
                              S(6), w11_accent_argb(38));
                ed_stroke_round(g_bits, g_dib_w, g_dib_h,
                                ox + x - L.gap / 2, oy + y, ox + x + w + L.gap / 2, oy + y + h,
                                S(6), 1.2, w11_accent_argb(200), 1);
            } else {
                ed_fill_round(g_bits, g_dib_w, g_dib_h,
                              ox + x - L.gap / 2, oy + y, ox + x + w + L.gap / 2, oy + y + h,
                              S(6), argb_of(w11_neutral(), g_w11_dark ? 16 : 11));
            }
        }

        if (picked) {
            ed_fill_round(g_bits, g_dib_w, g_dib_h,
                          ox + x - L.gap / 2, oy + y, ox + x + w + L.gap / 2, oy + y + h,
                          S(6), w11_accent_argb(30));
            ed_stroke_round(g_bits, g_dib_w, g_dib_h,
                            ox + x - L.gap / 2, oy + y, ox + x + w + L.gap / 2, oy + y + h,
                            S(6), 1.2, w11_accent_argb(210), 1);
        }

        AppItem* it = disp_item(i);
        if (!it) continue;

        int iw = 0, ih = 0;
        uint32_t* argb = ed_get_icon(it, L.icon, &iw, &ih);
        if (argb && iw > 0) {
            int ix = ox + x + (w - iw) / 2;
            int iy = oy + y + (L.cell - ih) / 2;
      /* 图标下一层很淡的投影，避免图标像直接抠在面板*/
            int sy0 = iy + ih - S(1);
            ed_fill_round(g_bits, g_dib_w, g_dib_h,
                          ix + iw / 6, sy0, ix + iw - iw / 6, sy0 + S(2),
                          S(1), (uint32_t)(g_w11_dark ? 26 : 14) << 24);
            int rad = g_cfg.icon_corner ? (int)(iw * 0.18) : 0;
            ed_blend_bitmap(g_bits, g_dib_w, g_dib_h, argb, iw, ih, ix, iy, rad);
        } else {
            glyph(g_bits, g_dib_w, g_dib_h, ox + x + w / 2, oy + y + L.cell / 2,
                  L.icon / 2, it->kind == KIND_GROUP ? 0 : (it->kind == KIND_NOTE ? 7 : 1),
                  argb_of(w11_text(), 200));
        }

        if (g_cfg.show_text && L.text_h > 0) {
            int fpx = text_font_px();
            wchar_t lbl[APP_NAME_CAP + 8];
            int lw = w + L.gap;
            ellipsize_label(lbl, APP_NAME_CAP + 8, it->name, lw - S(2), fpx);
            ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + x + w / 2,
                         oy + y + vcenter_top(lbl, fpx, L.cell, L.text_h),
                         lw, lbl, fpx, col);
        }

        /* 勾选圈最后画：画在图标/文字之上，不会被图标盖住 */
        if (picked) {
            int cr = S(7);
            int cx = ox + x + w - cr - S(1), cy = oy + y + cr + S(1);
            ed_fill_round(g_bits, g_dib_w, g_dib_h, cx - cr, cy - cr, cx + cr, cy + cr,
                          cr, w11_accent_argb(255));
            {
                int fpx2 = ed_text_font_px(7);
                ed_draw_text(g_bits, g_dib_w, g_dib_h, cx,
                             vcenter_top(L"\x2713", fpx2, cy - cr, cr * 2),
                             cr * 2, L"\x2713", fpx2, argb_of(RGB(255, 255, 255), 255));
            }
        }
    }

  /* 滚动条：Win11 细条px，圆头，半明*/
    int content_h = apps_content_h(n, L);
    int view_h = apps_view_h(L);
    if (content_h > view_h) {
        int trackTop = L.ay + S(2), trackBot = g_panel_h - L.pad;
        int trackH = trackBot - trackTop;
        if (trackH > 8) {
            int thumbH = trackH * view_h / content_h;
            if (thumbH < S(20)) thumbH = S(20);
            if (thumbH > trackH) thumbH = trackH;
            int maxScroll = content_h - view_h;
            int sc = g_scroll;
            if (sc < 0) sc = 0;
            if (sc > maxScroll) sc = maxScroll;
            int thumbTop = trackTop;
            if (maxScroll > 0) thumbTop = trackTop + (trackH - thumbH) * sc / maxScroll;
            int bw = S(3);
            int bx = g_panel_w - S(5);
            ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + bx, oy + thumbTop,
                          ox + bx + bw, oy + thumbTop + thumbH, bw / 2.0,
                          argb_of(w11_neutral(), 130));
        }
    }
    ed_set_clip_top(0);
}

static void note_edit_commit(void);
static void note_edit_flush(void);
static void note_edit_position(void);
static void note_edit_open(AppItem* it);
static void note_edit_position(void);
static void note_edit_style(void);
static void note_edit_sync(void);
static void name_edit_sync(void);
static int  note_text_px(void);
static void force_focus(HWND h);
static void note_release_keyboard(void) { /* 浮层自成前台，无需额外挂靠/释放 */ }
static void note_grab_keyboard(void) { }
static COLORREF note_card_bg(void);

/* 便正文卡片/ 内嵌编辑控件共用的矩客户坐标*/
/* 便签页顶部工具条高度 */
static int note_tool_h(void) { return S(32); }

/* 便签工具条按钮矩形：0=删除 1=上一杀2=返回 3=新建 */
static RECT note_tool_btn(int kind)
{
    Layout L = layout_calc();
    int bw = S(26), gap = S(6), dw = S(46);
    int right = g_panel_w - L.pad;
    int ty = L.ay + (note_tool_h() - bw) / 2;
    RECT r;
    r.top = g_sh + ty;
    r.bottom = r.top + bw;
    int x;
    if (kind == 3)      x = right - bw;
    else if (kind == 2) x = right - bw - gap - bw;
    else if (kind == 1) x = right - bw - gap - bw - gap - bw;
    else                x = right - bw - gap - bw - gap - bw - gap - dw;
    r.left = g_sh + x;
    r.right = r.left + ((kind == 0) ? dw : bw);   /* 只有“删除”是宽按钮，‹ › + 统一同尺寸 */
    return r;
}

/* 便签正文卡片 = 内嵌编辑控件宿主区域，整幅铺满，不再分左右栏 */
static void note_body_rect(RECT* rc)
{
    Layout L = layout_calc();
    int ntop = L.ay + note_tool_h() + S(8);
    int nbot = g_panel_h - L.pad;
    rc->left = g_sh + L.pad;
    rc->top = g_sh + ntop;
    rc->right = g_sh + g_panel_w - L.pad;
    rc->bottom = g_sh + nbot;
    if (rc->right < rc->left + S(40)) rc->right = rc->left + S(40);
    if (rc->bottom < rc->top + S(40)) rc->bottom = rc->top + S(40);
}

/* 便签卡片底色：跟面板明暗走（不能照拉 g_w11_dark，
 * 经典主题下 g_w11_dark 恒为 0，面板反而是深色，会出现白卡片白字） */
static COLORREF note_card_bg(void)
{
    COLORREF p = w11_panel();
    int lp = lum_ref(p);
    COLORREF card;
    if (lp >= 140) {
        card = RGB(0xFF, 0xFF, 0xFF);
    } else {
        int r = GetRValue(p), g = GetGValue(p), b = GetBValue(p);
        card = RGB(r + (255 - r) * 26 / 100,
                   g + (255 - g) * 26 / 100,
                   b + (255 - b) * 26 / 100);
    }
    /* 底和字碰色（颜色自定义玩歪时会发生）：按文字明暗反着来 */
    int d = lum_ref(card) - lum_ref(w11_text());
    if (d < 0) d = -d;
    if (d < 70) card = (lum_ref(w11_text()) >= 140) ? RGB(0x24, 0x24, 0x2C)
                                                    : RGB(0xFF, 0xFF, 0xFF);
    return card;
}

/* 便签正文统一字号：查看与编辑必须同一口径，不冀看着小、点开变大" */
static int note_text_px(void)
{
    int ts = g_cfg.text_size;
    if (ts < 8) ts = 8;
    return ed_text_font_px(ts);
}

static int note_row_h(void) { return S(38); }

static void render_notes(int ox, int oy)
{
    Layout L = layout_calc();
    int top = L.ay;
    int bot = g_panel_h - L.pad;
    int col = argb_of(w11_text(), 255);
    int dim = argb_of(w11_text(), glass_on() ? 190 : (w11_classic() ? 150 : 160));
    int fs1 = ed_text_font_px(10);
    int fs2 = ed_text_font_px(7);

    /* 顶部工具条：左标颁+ 右按钮组（删陀/ 上一杀/ 下一杀/ 新建！*/
    {
        RECT bd = note_tool_btn(0);
        int nameL = L.pad;
        int nameW = (bd.left - g_sh - S(8)) - nameL;
        if (nameW < S(40)) nameW = S(40);
        wchar_t nm[APP_NAME_CAP];
        if (g_sel_note) wcsncpy(nm, g_sel_note->name[0] ? g_sel_note->name : L"新便签", APP_NAME_CAP - 1);
        else wcscpy(nm, L"便签");
        nm[APP_NAME_CAP - 1] = 0;
        ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + nameL + nameW / 2,
                     oy + top + S(3), nameW, nm, fs1, col);
        if (g_sel_note && g_sel_note->note_time[0]) {
            wchar_t tm[40];
            wcsncpy(tm, g_sel_note->note_time, 39);
            tm[39] = 0;
            ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + nameL + nameW / 2,
                         oy + top + S(3) + fs1 + S(2), nameW, tm, fs2, dim);
        }
        const wchar_t* lbl[4] = { L"删除", L"\x2039", L"\x203A", L"+" };
        int hits[4] = { HIT_NOTE_DEL, HIT_NOTE_PREV, HIT_NOTE_NEXT, HIT_NOTE_NEW };
        for (int i = 0; i < 4; i++) {
            RECT r = note_tool_btn(i);
            int rl = r.left - g_sh, rt = r.top - g_sh;
            int rw = r.right - r.left, rh = r.bottom - r.top;
            int off = (!g_sel_note && i != 3);
            int hot = (!off && g_hover == hits[i]);
            ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + rl, oy + rt, ox + rl + rw, oy + rt + rh,
                          S(4), argb_of(w11_neutral(), hot ? (g_w11_dark ? 30 : 22)
                                                          : (g_w11_dark ? 16 : 10)));
            ed_stroke_round(g_bits, g_dib_w, g_dib_h, ox + rl, oy + rt, ox + rl + rw, oy + rt + rh,
                            S(4), 1.0, argb_of(w11_neutral(), g_w11_dark ? 34 : 22), 1);
            /* 按真实墨迹框居中：横竖都居中，不再靠 1.5×字号估算 */
            int ink_top = 0, ink_h = fs1;
            ed_text_ink(lbl[i], fs1, &ink_top, &ink_h);
            int ty2 = rt + (rh - ink_h) / 2 - ink_top;
            if (ty2 < rt) ty2 = rt;
            ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + rl + rw / 2,
                         oy + ty2, rw, lbl[i], fs1, off ? dim : col);
        }
    }

    /* 正文卡片：铺满剩余空间，写字不再挤在右边一小条 */
    RECT card;
    note_body_rect(&card);
    int cl = card.left - g_sh, ct = card.top - g_sh;
    int cr = card.right - g_sh, cb = card.bottom - g_sh;
    COLORREF cbg = note_card_bg();
    ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + cl, oy + ct, ox + cr, oy + cb,
                  S(6), argb_of(cbg, 255));
    ed_stroke_round(g_bits, g_dib_w, g_dib_h, ox + cl, oy + ct, ox + cr, oy + cb,
                    S(6), 1.0, argb_of(w11_neutral(), g_w11_dark ? 30 : 20), 1);

    int editing = (g_note_host && g_note_edit_owner && g_sel_note &&
                   g_note_edit_owner == g_sel_note && IsWindowVisible(g_note_host));
    if (!editing) {
        int fs3 = note_text_px();
        int pad = S(7);
        int availH = cb - ct - pad * 2;
        int innerW = cr - cl - pad * 2;
        if (innerW < S(20)) innerW = S(20);

        /* 换便签时正文滚动归零 */
        static AppItem* last_note = NULL;
        if (last_note != g_sel_note) { last_note = g_sel_note; g_body_scroll = 0; }

        if (!g_sel_note) {
            ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + (cl + cr) / 2, oy + ct + (cb - ct) / 3,
                         cr - cl - S(12),
                         g_note_count ? L"用上方箭头选择便签" : L"点右上角 + 新建便签",
                         fs3, argb_of(w11_text(), 130));
        } else if (g_sel_note->note && g_sel_note->note[0]) {
            /* 像div 一样：正文严格限制在卡片这个模块内，超出的部分在卡片里滚动 */
            int fullH = ed_text_wrap_h(g_sel_note->note, fs3, innerW, S(4));
            int maxs = fullH - availH;
            if (maxs < 0) maxs = 0;
            if (g_body_scroll > maxs) g_body_scroll = maxs;
            if (g_body_scroll < 0) g_body_scroll = 0;

            int cw = cr - cl, ch = cb - ct;
            uint32_t* tmp = (uint32_t*)calloc((size_t)cw * ch, 4);
            if (tmp) {
                uint32_t bgc = argb_of(cbg, 255);
                for (int i = 0; i < cw * ch; i++) tmp[i] = bgc;
                ed_draw_text_wrap(tmp, cw, ch, pad, pad - g_body_scroll,
                                  innerW, availH + g_body_scroll,
                                  g_sel_note->note, fs3, argb_of(w11_text(), 228), S(4));
                for (int y = 0; y < ch; y++) {
                    int ty = oy + ct + y;
                    if (ty < 0 || ty >= g_dib_h) continue;
                    int tx = ox + cl;
                    if (tx < 0 || tx + cw > g_dib_w) continue;
                    memcpy(g_bits + (size_t)ty * g_dib_w + tx, tmp + (size_t)y * cw,
                           (size_t)cw * 4);
                }
                free(tmp);
                /* 正文覆盖了卡片内描边，补回一圈边界，模块感不被抹掀*/
                ed_stroke_round(g_bits, g_dib_w, g_dib_h, ox + cl, oy + ct, ox + cr, oy + cb,
                                S(6), 1.0, argb_of(w11_neutral(), g_w11_dark ? 30 : 20), 1);
                /* 卡片内细滚动条：告诉用户这是有范围的模块，可滚动 */
                if (maxs > 0) {
                    int sbx = cr - S(4);
                    int thumbH = availH * availH / fullH;
                    if (thumbH < S(18)) thumbH = S(18);
                    int thumbY = ct + pad + (availH - thumbH) * g_body_scroll / maxs;
                    ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + sbx, oy + thumbY,
                                  ox + sbx + S(2), oy + thumbY + thumbH, S(1),
                                  argb_of(w11_text(), 70));
                }
            }
        } else {
            ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + (cl + cr) / 2, oy + ct + (cb - ct) / 3,
                         cr - cl - S(12), L"点击此处开始输入", fs3, argb_of(w11_text(), 120));
        }
    }
}



/* ---------------- 工具页（动作 + 板历史） ---------------- */
static void render(void);
static void blit(void);
static void on_settings_saved(void);
static int tools_btn_h(void) { return S(30); }
static int tools_vgap(void) { return S(8); }
static int tools_title_h(void) { return text_font_px() + S(12); }
/* ---------------- 系统状（PixelPerch 小组件） ---------------- */
typedef struct {
    int cpu;
    int gpu;                       /* -1 = 不可*/
    unsigned long long mem_used_kb, mem_total_kb;
    double net_in_kbs, net_out_kbs;
    unsigned long long uptime_sec;
    int proc_count;
} SysInfo;
static SysInfo g_sys;

/* GPU 占用：PDH "GPU Engine(*)\Utilization Percentage" 求和（Vista+ 英文计数器名，与系统无关*/
static PDH_HQUERY g_pdh_q;
static PDH_HCOUNTER g_pdh_gpu;
static int g_pdh_state;            /* 0 始化 1 -1 不可*/
static PDH_FMT_COUNTERVALUE_ITEM_W* g_pdh_buf;
static DWORD g_pdh_buf_sz;

static int gpu_sample(void)
{
    if (g_pdh_state == 0) {
        g_pdh_state = -1;
        if (PdhOpenQueryW(NULL, 0, &g_pdh_q) == ERROR_SUCCESS) {
            if (PdhAddEnglishCounterW(g_pdh_q,
                    L"\\GPU Engine(*)\\Utilization Percentage", 0, &g_pdh_gpu) == ERROR_SUCCESS) {
                PdhCollectQueryData(g_pdh_q);   /* 次只为建立基*/
                g_pdh_state = 1;
            } else {
                PdhCloseQuery(g_pdh_q);
                g_pdh_q = NULL;
            }
        }
    }
    if (g_pdh_state != 1) return -1;
    if (PdhCollectQueryData(g_pdh_q) != ERROR_SUCCESS) return -1;

    DWORD sz = g_pdh_buf_sz, cnt = 0;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(g_pdh_gpu, PDH_FMT_DOUBLE, &sz, &cnt, g_pdh_buf);
    if (st == PDH_MORE_DATA) {
        PDH_FMT_COUNTERVALUE_ITEM_W* nb =
            (PDH_FMT_COUNTERVALUE_ITEM_W*)realloc(g_pdh_buf, sz);
        if (!nb) return -1;
        g_pdh_buf = nb;
        g_pdh_buf_sz = sz;
        st = PdhGetFormattedCounterArrayW(g_pdh_gpu, PDH_FMT_DOUBLE, &sz, &cnt, g_pdh_buf);
    }
    if (st != ERROR_SUCCESS || !g_pdh_buf) return -1;

    double sum = 0;
    for (DWORD i = 0; i < cnt; i++) {
        if (g_pdh_buf[i].FmtValue.CStatus != ERROR_SUCCESS) continue;
        double v = g_pdh_buf[i].FmtValue.doubleValue;
        if (v < 0) continue;
        sum += v;
    }
    if (sum > 100.0) sum = 100.0;
    return (int)(sum + 0.5);
}

static void sys_sample(void);
/* 后台采样线程：GPU/网络查询偶发阻塞数百毫秒，放主线程外，避允点系统状态卡佃 */
#define WM_SYS_REFRESH (WM_APP + 7)
static HANDLE g_sys_thr;
static HANDLE g_sys_evt;
static DWORD WINAPI sys_worker(LPVOID pv)
{
    (void)pv;
    g_sys_evt = CreateEventW(NULL, FALSE, FALSE, NULL);
    for (;;) {
        /* 只在系统状态页可见时采样，其余时间纯睡眠：不再无谓枚举 GPU 计数噎*/
        int want = (g_hwnd && g_expanded && !g_animating && g_tab == TAB_SYS);
        if (want) {
            ULONGLONG t0 = GetTickCount64();
            sys_sample();
            ULONGLONG dt = GetTickCount64() - t0;
            if (dt > 50) dbg_log("sys_sample cost %llu ms", dt);
            if (g_hwnd && g_expanded && !g_animating && g_tab == TAB_SYS)
                PostMessageW(g_hwnd, WM_SYS_REFRESH, 0, 0);
        }
        if (g_sys_evt) WaitForSingleObject(g_sys_evt, want ? 900 : 1200);
        else Sleep(1000);
    }
    return 0;
}
static void sys_worker_start(void)
{
    if (g_sys_thr) return;
    g_sys_thr = CreateThread(NULL, 0, sys_worker, NULL, 0, NULL);
    dbg_log("sys worker %p", (void*)g_sys_thr);
}

static void sys_sample(void)
{
  /* CPU：GetSystemTimes ¤*/
    static ULONGLONG last_idle = 0, last_kern = 0, last_user = 0;
    FILETIME fi, fk, fu;
    if (GetSystemTimes(&fi, &fk, &fu)) {
        ULONGLONG i = ((ULONGLONG)fi.dwHighDateTime << 32) | fi.dwLowDateTime;
        ULONGLONG k = ((ULONGLONG)fk.dwHighDateTime << 32) | fk.dwLowDateTime;
        ULONGLONG u = ((ULONGLONG)fu.dwHighDateTime << 32) | fu.dwLowDateTime;
        if (last_kern || last_user) {
            ULONGLONG di = i - last_idle, dk = k - last_kern, du = u - last_user;
            ULONGLONG tot = dk + du;
            if (tot > 0 && di <= tot) {
                int busy = (int)((tot - di) * 100 / tot);
                if (busy < 0) busy = 0;
                if (busy > 100) busy = 100;
                g_sys.cpu = busy;
            }
        }
        last_idle = i; last_kern = k; last_user = u;
    }

    /* 内存 */
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        g_sys.mem_total_kb = ms.ullTotalPhys / 1024ULL;
        g_sys.mem_used_kb = (ms.ullTotalPhys - ms.ullAvailPhys) / 1024ULL;
    }

  /* GPU（替C 盘占 */
    g_sys.gpu = gpu_sample();

    /* 网络吞吐 */
    static DWORD64 last_in = 0, last_out = 0;
    static DWORD last_tick = 0;
    DWORD sz = 0;
    if (GetIfTable(NULL, &sz, FALSE) == ERROR_INSUFFICIENT_BUFFER && sz) {
        PMIB_IFTABLE tbl = (PMIB_IFTABLE)malloc(sz);
        if (tbl && GetIfTable(tbl, &sz, FALSE) == NO_ERROR) {
            DWORD64 in = 0, out = 0;
            for (DWORD i = 0; i < tbl->dwNumEntries; i++) {
                MIB_IFROW* r = &tbl->table[i];
                if (r->dwType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
                if (r->dwOperStatus != MIB_IF_OPER_STATUS_CONNECTED &&
                    r->dwOperStatus != MIB_IF_OPER_STATUS_OPERATIONAL) continue;
                in += r->dwInOctets;
                out += r->dwOutOctets;
            }
            DWORD now = GetTickCount();
            if (last_tick && now > last_tick && in >= last_in && out >= last_out) {
                double dt = (now - last_tick) / 1000.0;
                if (dt > 0) {
                    g_sys.net_in_kbs = (double)(in - last_in) / 1024.0 / dt;
                    g_sys.net_out_kbs = (double)(out - last_out) / 1024.0 / dt;
                }
            }
            last_in = in; last_out = out; last_tick = now;
        }
        if (tbl) free(tbl);
    }

  /* 机时*/
    g_sys.uptime_sec = GetTickCount64() / 1000ULL;

  /* 进程*/
    DWORD pids[2048];
    DWORD need = 0;
    if (EnumProcesses(pids, sizeof(pids), &need))
        g_sys.proc_count = (int)(need / sizeof(DWORD));
}
static void fmt_gb(wchar_t* out, int cap, unsigned long long bytes)
{
    double gb = (double)bytes / (1024.0 * 1024.0 * 1024.0);
    _snwprintf(out, cap - 1, L"%.1f GB", gb);
    out[cap - 1] = 0;
}

static void fmt_rate(wchar_t* out, int cap, double kbs)
{
    if (kbs >= 1024.0) _snwprintf(out, cap - 1, L"%.1f MB/s", kbs / 1024.0);
    else _snwprintf(out, cap - 1, L"%.0f KB/s", kbs);
    out[cap - 1] = 0;
}

static int sys_row_h(void) { return text_font_px() + S(9) + S(4) + S(11); }

static int sys_footer_h(void) { return S(9) + tools_btn_h(); }

static int sys_need_h(void)
{
    int pad = S(g_cfg.padding);
    return tabbar_h() + S(4) + tools_title_h() + 6 * sys_row_h() + sys_footer_h() + pad;
}

static void sys_bar(int ox, int oy, int x0, int x1, int y, double frac, int bh)
{
    uint32_t track = argb_of(w11_neutral(), g_w11_dark ? 40 : 28);
    uint32_t fill = w11_accent_argb(255);
    ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + x0, oy + y, ox + x1, oy + y + bh,
                  bh / 2.0, track);
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    int fw = (int)((x1 - x0) * frac);
    if (fw > 0)
        ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + x0, oy + y, ox + x0 + fw, oy + y + bh,
                      bh / 2.0, fill);
}

static void sys_line(int ox, int oy, int x0, int x1, int y,
                     const wchar_t* label, const wchar_t* value, double frac, int fpx)
{
    uint32_t c_text = argb_of(w11_text(), 235);
    int lw = ed_text_width(label, fpx);
    int maxlw = (x1 - x0) * 42 / 100;
    if (lw > maxlw) lw = maxlw;
    ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + x0 + lw / 2, oy + y, lw, label, fpx, c_text);

    int vw = ed_text_width(value, fpx) + S(4);
    int maxvw = (x1 - x0) * 56 / 100;
    if (vw > maxvw) vw = maxvw;
    ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + x1 - vw / 2, oy + y, vw, value, fpx,
                 argb_of(w11_text(), 250));

    if (frac >= 0)
        sys_bar(ox, oy, x0, x1, y + fpx + S(7), frac, S(3));
}

static void render_sys(int ox, int oy)
{
    int pad = S(g_cfg.padding);
    int x0 = pad, x1 = g_panel_w - pad;
    int fpx = text_font_px();
    uint32_t c_title = argb_of(w11_text(), glass_on() ? 190 : (w11_classic() ? 150 : 165));
    int y = tabbar_h() + S(4);

    ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + (x0 + x1) / 2, oy + y,
                 x1 - x0, L"系统状态", fpx, c_title);
    y += tools_title_h();

    wchar_t v1[64], v2[64], tmp[64];

    /* CPU */
    _snwprintf(v1, 63, L"%d%%", g_sys.cpu);
    v1[63] = 0;
    sys_line(ox, oy, x0, x1, y, L"CPU", v1, g_sys.cpu / 100.0, fpx);
    y += sys_row_h();

    /* 内存 */
    fmt_gb(v1, 64, g_sys.mem_used_kb * 1024ULL);
    fmt_gb(v2, 64, g_sys.mem_total_kb * 1024ULL);
    _snwprintf(tmp, 63, L"%s / %s", v1, v2);
    tmp[63] = 0;
    double memf = g_sys.mem_total_kb ? (double)g_sys.mem_used_kb / (double)g_sys.mem_total_kb : 0;
    sys_line(ox, oy, x0, x1, y, L"内存", tmp, memf, fpx);
    y += sys_row_h();

  /* GPU 占用（v0.7 取代 C 盘占 */
    if (g_sys.gpu >= 0) {
        _snwprintf(tmp, 63, L"%d%%", g_sys.gpu);
        tmp[63] = 0;
        sys_line(ox, oy, x0, x1, y, L"GPU", tmp, g_sys.gpu / 100.0, fpx);
    } else {
        sys_line(ox, oy, x0, x1, y, L"GPU", L"不可用", -1, fpx);
    }
    y += sys_row_h();

    /* 网络 */
    fmt_rate(v1, 64, g_sys.net_in_kbs);
    fmt_rate(v2, 64, g_sys.net_out_kbs);
    _snwprintf(tmp, 63, L"←%s  ←%s", v1, v2);
    tmp[63] = 0;
    sys_line(ox, oy, x0, x1, y, L"网络", tmp, -1, fpx);
    y += sys_row_h();

  /* 机时*/
    unsigned long long up = g_sys.uptime_sec;
    unsigned long long hh = up / 3600, mm = (up % 3600) / 60;
    if (hh > 0) _snwprintf(tmp, 63, L"%llu 小时 %llu 分", hh, mm);
    else _snwprintf(tmp, 63, L"%llu 分钟", mm);
    tmp[63] = 0;
    sys_line(ox, oy, x0, x1, y, L"开机", tmp, -1, fpx);
    y += sys_row_h();

  /* 进程*/
    _snwprintf(tmp, 63, L"%d 个", g_sys.proc_count);
    tmp[63] = 0;
    sys_line(ox, oy, x0, x1, y, L"进程", tmp, -1, fpx);
    y += sys_row_h();

    /* 底部按钮：Win11 标准按钮风格 */
    y += S(9);
    int hot = (g_hover == HIT_SYS_TASKMGR);
    ed_fill_round(g_bits, g_dib_w, g_dib_h, ox + x0, oy + y, ox + x1, oy + y + tools_btn_h(),
                  S(4), argb_of(w11_neutral(), hot ? (g_w11_dark ? 26 : 18)
                                                   : (g_w11_dark ? 16 : 10)));
    ed_stroke_round(g_bits, g_dib_w, g_dib_h, ox + x0, oy + y,
                    ox + x1, oy + y + tools_btn_h(),
                    S(4), 1.0, argb_of(w11_neutral(), g_w11_dark ? 34 : 22), 1);
    ed_draw_text(g_bits, g_dib_w, g_dib_h, ox + (x0 + x1) / 2,
                 oy + y + (tools_btn_h() - fpx) / 2, x1 - x0,
                 L"打开任务管理器", fpx, argb_of(w11_text(), 240));
}

static int pill_clock_on(void);

/* 收起态胶囊：3 倍超采样绘制后降采样贴回，细条圆描边/时钟不出 */
/* 整数倍盒式降采样：超采样做整块区域平均，才不会像双线性那样漏采样、边缘才真平滁*/
static uint32_t* pill_down_box(const uint32_t* src, int sw, int sh, int dw, int dh, int ss)
{
    if (!src || dw < 1 || dh < 1 || ss < 1) return NULL;
    if (sw != dw * ss || sh != dh * ss) return ed_resize_premul(src, sw, sh, dw, dh);
    uint32_t* out = (uint32_t*)calloc((size_t)dw * dh, sizeof(uint32_t));
    if (!out) return NULL;
    int n = ss * ss;
    for (int y = 0; y < dh; y++) {
        for (int x = 0; x < dw; x++) {
            int sa = 0, sr = 0, sg = 0, sb = 0;
            for (int j = 0; j < ss; j++) {
                const uint32_t* row = src + (size_t)(y * ss + j) * sw + (x * ss);
                for (int i = 0; i < ss; i++) {
                    uint32_t p = row[i];
                    int a = (int)((p >> 24) & 255);
                    sa += a;
                    sr += (int)((p >> 16) & 255) * a;
                    sg += (int)((p >> 8) & 255) * a;
                    sb += (int)(p & 255) * a;
                }
            }
            int a = (sa + n / 2) / n;
            int r = (sr + n / 2) / n;
            int g = (sg + n / 2) / n;
            int b = (sb + n / 2) / n;
            if (r > a) r = a;
            if (g > a) g = a;
            if (b > a) b = a;
            out[(size_t)y * dw + x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) |
                                      ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    return out;
}

static void pill_render_ss(int ox, int oy)
{
    int pw = g_panel_w, ph = g_panel_h;
    if (pw < 2 || ph < 2) return;
    double r = pw / 2.0;
    if (ph / 2.0 < r) r = ph / 2.0;
    double av = w11_classic() ? g_cfg.alpha : (g_cfg.alpha < 0.94 ? 0.94 : g_cfg.alpha);
    int a = (int)(av * 255.0 + 0.5);
    const int SS = 6;
    int W = pw * SS, H = ph * SS;
    if (W < 2 || H < 2) return;
    uint32_t* t = (uint32_t*)calloc((size_t)W * (size_t)H, sizeof(uint32_t));
    if (!t) return;
    ed_fill_round(t, W, H, 0, 0, W, H, r * SS, argb_of(w11_pill(), a));
    {
        int cw = S(2);
        if (cw < 1) cw = 1;
        ed_fill_round(t, W, H, W / 2.0 - cw * SS / 2.0, H / 2.0 - S(14) * SS,
                      W / 2.0 + cw * SS / 2.0, H / 2.0 + S(14) * SS, cw * SS / 2.0,
                      argb_of(w11_pill_text(), 130));
    }
    ed_stroke_round(t, W, H, 0, 0, W, H, r * SS,
                    (double)(S(1) < 1 ? 1 : S(1)) * SS,
                    argb_of(w11_neutral(), w11_classic() ? 46 : (g_w11_dark ? 26 : 22)), 1);

    uint32_t* small = pill_down_box(t, W, H, pw, ph, SS);
    free(t);
    if (!small) return;
    for (int y = 0; y < ph; y++) {
        int dy = oy + y;
        if (dy < 0 || dy >= g_dib_h) continue;
        uint32_t* dst = g_bits + (size_t)dy * g_dib_w;
        const uint32_t* src = small + (size_t)y * pw;
        for (int x = 0; x < pw; x++) {
            int dx = ox + x;
            if (dx < 0 || dx >= g_dib_w) continue;
            dst[dx] = src[x];
        }
    }
    free(small);
}

static void render(void)
{
    if (!g_hwnd || !g_bits) return;
    if (g_in_group && !group_still_valid()) reset_view();   /* 分组被删/重载后回主视图 */

    memset(g_bits, 0, (size_t)g_dib_w * g_dib_h * 4);

    int ox = g_sh, oy = g_sh;
    int pw = g_panel_w, ph = g_panel_h;
    if (pw < 2 || ph < 2) return;

    /* 圆角半径统一读配置：之前 Win11 主题分支写死 S(8)，设置里的面板圆角不生效 */
    double r = S(g_cfg.corner_radius);
    if (r < 0) r = 0;
    if (!g_expanded && !g_animating) {
        r = pw / 2.0;
        if (ph / 2.0 < r) r = ph / 2.0;
    }
    if (r > pw / 2.0) r = pw / 2.0;
    if (r > ph / 2.0) r = ph / 2.0;

  /* Win11 表层要更实的底，浅色下尤其明*/
    double av = w11_classic() ? g_cfg.alpha : (g_cfg.alpha < 0.94 ? 0.94 : g_cfg.alpha);
    if (glass_on() && (g_expanded || g_animating) && av < 0.94) av = 0.94;   /* 玻璃展开态底要够实，否则桌面透上来把颜色冲淡 */
    int a = (int)(av * 255.0 + 0.5);

  /* 面板底：Windows 11 使用实心深色表层（Mica 为静态近似，不做实时模糊*/
    int pill_only = (!g_animating && !g_expanded);
    if (!pill_only) {
        ed_fill_round(g_bits, g_dib_w, g_dib_h, ox, oy, ox + pw, oy + ph, r,
                      argb_of(w11_panel(), a));
    /* 背景/ 亚克力（仅经典模式保留，Win11 模式不使用重型特效） */
        if (w11_classic()) draw_bg_layer(ox, oy);
    }

  /* 冀*/
    if (!g_animating && g_expanded) {
        render_tabbar(ox, oy);
        if (g_tab == TAB_APPS) render_apps(ox, oy);
        else if (g_tab == TAB_SYS) render_sys(ox, oy);
        else render_notes(ox, oy);
    } else if (pill_only) {
    /* 收起态整条走 3 倍超采样，细胶囊的圆角与描边不再出锯*/
        pill_render_ss(ox, oy);
    }

  /* 内描边：Win11 用极淡中性色 1px 边（收起已在超采样里画过！*/
    if (!pill_only) {
        int bw = S(1) < 1 ? 1 : S(1);
        /* 统一单道 1px 中性内描边，玻璃模式不再额外加轮廓与外光圈 */
        ed_stroke_round(g_bits, g_dib_w, g_dib_h, ox, oy, ox + pw, oy + ph, r,
                        bw, argb_of(w11_neutral(), w11_classic() ? 46 : (g_w11_dark ? 26 : 22)), 1);
    }

    note_edit_sync();
    name_edit_sync();

    /* edit host may just have been shown/hidden after the frame was drawn:
       draw once more so the card never stays visually empty */
    if (g_need_repaint) {
        static int guard = 0;
        g_need_repaint = 0;
        if (guard < 2) { guard++; render(); guard--; }
    }
}

/* ---------------- 窗口位图 ---------------- */
static void ensure_dib(int w, int h)
{
    if (w < 1 || h < 1) return;
    if (g_dib && g_dib_w == w && g_dib_h == h) return;
    if (g_dib) { DeleteObject(g_dib); g_dib = NULL; g_bits = NULL; }
    g_dib_w = w; g_dib_h = h;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    g_dib = CreateDIBSection(g_memdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    g_bits = (uint32_t*)bits;
}


/* 调试：若 exe 同目录存dump.flag，则把当前合成结果出一BMP（灰底不透明）并删除 flag */
static void dump_bmp_if_flagged(void)
{
    wchar_t flag[MAX_PATH], out[MAX_PATH];
    if (!GetModuleFileNameW(NULL, flag, MAX_PATH)) return;
    wchar_t* s = wcsrchr(flag, L'\\');
    if (!s) return;
    wcscpy(s + 1, L"dump.flag");
    if (GetFileAttributesW(flag) == INVALID_FILE_ATTRIBUTES) return;

    if (!g_bits) return;
    if (g_animating) return;
    if (g_panel_w < 20) return;
    if (!GetModuleFileNameW(NULL, out, MAX_PATH)) return;
    s = wcsrchr(out, L'\\');
    if (!s) return;
    wcscpy(s + 1, L"render_dump.bmp");

    FILE* f = _wfopen(out, L"wb");
    if (!f) return;
    int row = g_dib_w * 4;
    BITMAPFILEHEADER fh;
    memset(&fh, 0, sizeof(fh));
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + (DWORD)row * g_dib_h;
    BITMAPINFOHEADER ih;
    memset(&ih, 0, sizeof(ih));
    ih.biSize = sizeof(ih);
    ih.biWidth = g_dib_w;
    ih.biHeight = g_dib_h;
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    ih.biCompression = BI_RGB;
    fwrite(&fh, 1, sizeof(fh), f);
    fwrite(&ih, 1, sizeof(ih), f);

    uint8_t* line = (uint8_t*)malloc(row);
    if (!line) { fclose(f); return; }
    for (int y = g_dib_h - 1; y >= 0; y--) {
        const uint32_t* sp = g_bits + (size_t)y * g_dib_w;
        for (int x = 0; x < g_dib_w; x++) {
            uint32_t c = sp[x];
            int a = (int)((c >> 24) & 0xFF);
            int ia = 255 - a;
            int r = (int)((c >> 16) & 0xFF) * a / 255 + 128 * ia / 255;
            int g = (int)((c >> 8) & 0xFF) * a / 255 + 120 * ia / 255;
            int b = (int)(c & 0xFF) * a / 255 + 140 * ia / 255;
            line[x * 4 + 0] = (uint8_t)b;
            line[x * 4 + 1] = (uint8_t)g;
            line[x * 4 + 2] = (uint8_t)r;
            line[x * 4 + 3] = 255;
        }
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
    DeleteFileW(flag);
    dbg_log("dump %dx%d", g_dib_w, g_dib_h);
}

/* 便编辑的显位置同（render 每帧调用，保证收起切页动画时不残留） */
static void note_edit_sync(void)
{
    if (!g_note_host) return;
    if (g_note_edit_owner && g_sel_note && g_note_edit_owner != g_sel_note) note_edit_commit();
    int want = g_expanded && !g_animating && g_tab == TAB_NOTES && g_note_edit_owner &&
               (!g_sel_note || g_sel_note == g_note_edit_owner);
    if (!want) {
        /* 收起/切页只是暂时隐藏编辑框：落盘但保留编辑状态，回来继续写 */
        if (g_note_edit_owner && IsWindowVisible(g_note_host)) {
            note_edit_flush();
            ShowWindow(g_note_host, SW_HIDE);
            note_release_keyboard();
            g_need_repaint = 1;   /* this frame was drawn as edit mode, repaint with body */
        }
        return;
    }
    if (!IsWindowVisible(g_note_host)) ShowWindow(g_note_host, SW_SHOWNA);
    note_edit_position();
}

static void blit(void)
{
    if (!g_hwnd || !g_dib) return;

    /* ULW 的 AC_SRC_ALPHA 要求像素为预乘 alpha，而内部合成（blend_px / ed_fill_round
     * / ed_stroke_round）用的是直通 alpha。直接提交会让半透明像素按预乘解释、亮度被
     * 放大，表现就是圆角抗锯齿一圈发白。这里在提交前统一做直通 -> 预乘转换。 */
    static HBITMAP   pm_dib = NULL;
    static HDC       pm_dc = NULL;
    static uint32_t* pm_bits = NULL;
    static int       pm_w = 0, pm_h = 0;

    if (!pm_dc) pm_dc = CreateCompatibleDC(NULL);
    if (!pm_bits || pm_w != g_dib_w || pm_h != g_dib_h) {
        if (pm_dib) { DeleteObject(pm_dib); pm_dib = NULL; pm_bits = NULL; }
        BITMAPINFO bi;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = g_dib_w;
        bi.bmiHeader.biHeight = -g_dib_h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* pv = NULL;
        pm_dib = CreateDIBSection(pm_dc, &bi, DIB_RGB_COLORS, &pv, NULL, 0);
        pm_bits = (uint32_t*)pv;
        pm_w = g_dib_w; pm_h = g_dib_h;
    }
    if (!pm_bits) return;

    size_t n = (size_t)g_dib_w * (size_t)g_dib_h;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = g_bits[i];
        unsigned a = c >> 24;
        if (a == 0) { pm_bits[i] = 0; continue; }
        if (a == 255) { pm_bits[i] = c; continue; }
        unsigned rr = (((c >> 16) & 0xFF) * a + 127) / 255;
        unsigned gg = (((c >> 8) & 0xFF) * a + 127) / 255;
        unsigned bb = ((c & 0xFF) * a + 127) / 255;
        pm_bits[i] = (a << 24) | (rr << 16) | (gg << 8) | bb;
    }

    HDC screen = GetDC(NULL);
    HGDIOBJ old = SelectObject(pm_dc, pm_dib);
    POINT dst, src;
    dst.x = g_x; dst.y = g_y;
    src.x = 0; src.y = 0;
    SIZE sz;
    sz.cx = g_dib_w; sz.cy = g_dib_h;
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    if (!UpdateLayeredWindow(g_hwnd, screen, &dst, &sz, pm_dc, &src, 0, &bf, ULW_ALPHA))
        dbg_log("ULW fail %lu", GetLastError());
    SelectObject(pm_dc, old);
    ReleaseDC(NULL, screen);
    dump_bmp_if_flagged();
}

static int is_top(void)
{
    return wcscmp(g_cfg.dock_position, L"top") == 0;
}

static int side_panel_x(int pw)
{
    if (wcscmp(g_cfg.dock_position, L"left") == 0) return g_mon_x;
    return g_mon_x + g_mon_w - pw;
}

static void sync_shadow(void)
{
    /* 面板外阴影已取消：无论配置如何都不再留阴影边距 */
    g_sh = 0;
}

/* 收起条/面板共用的垂直中心：按当前显示器高度百分比定位（0=顶 100=底） */
static int pill_center_y(void)
{
    int pct = g_cfg.pill_pos;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return g_mon_y + (int)((long long)g_mon_h * pct / 100);
}

static void apply_window(int pw, int ph)
{
    g_panel_w = pw;
    g_panel_h = ph;
    int px, py;
    if (is_top()) {                      /* 顶部居中：PixelPerch 式下拉面*/
        px = g_mon_x + (g_mon_w - pw) / 2;
        py = g_mon_y;
    } else {
        px = side_panel_x(pw);
        py = pill_center_y() - ph / 2;   /* 按设置的位置百分比居中，夹紧在屏内 */
        int top = g_mon_y, bot = g_mon_y + g_mon_h - ph;
        if (bot < top) bot = top;
        if (py < top) py = top;
        if (py > bot) py = bot;
    }
    sync_shadow();
    if (pw + g_sh * 2 > g_mon_w) g_sh = 0;

    g_x = px - g_sh;
    g_y = py - g_sh;
    g_w = pw + g_sh * 2;
    g_h = ph + g_sh * 2;

    ensure_dib(g_w, g_h);
    if (!g_bits) return;
    render();
    blit();
}

/* 收起条上的“时间胶囊”功能已移除：收起态恒定画一条细圆条 */
static int pill_clock_on(void)
{
    return 0;
}

static int pill_w(void)
{
    if (pill_clock_on()) {
        int w = S(g_cfg.pill_clock_width);
        if (w < S(34)) w = S(34);
        if (w > g_mon_w / 5) w = g_mon_w / 5;
        return w;
    }
    if (is_top()) {                      /* 顶部隐藏条横向展开 */
        int w2 = S(g_cfg.pill_len);
        if (w2 > g_mon_w / 3) w2 = g_mon_w / 3;
        return w2;
    }
    int w = S(g_cfg.hidden_width);
    if (w < S(4)) w = S(4);
    return w;
}

static int pill_h(void)
{
    if (pill_clock_on()) {
        int h = S(28);
        if (h < S(22)) h = S(22);
        return h;
    }
    if (is_top()) {                      /* 顶部隐藏条高度用 hidden_width */
        int th = S(g_cfg.hidden_width);
        if (th < S(4)) th = S(4);
        return th;
    }
    int h = S(g_cfg.pill_len);
    if (h > g_mon_h - S(60)) h = g_mon_h - S(60);
    if (h < S(40)) h = S(40);
    return h;
}

static void place_hidden(void)
{
    apply_window(pill_w(), pill_h());
}

/* 内应高度：避免面板底部出现大片空白（?配置高限制） */
static int expanded_need_h(void) __attribute__((unused));
static int expanded_need_h(void)
{
    int target_w = S(g_cfg.dock_width);
    if (target_w < S(120)) target_w = S(200);
    int save_w = g_panel_w;
    g_panel_w = target_w;
    Layout L = layout_calc();
    g_panel_w = save_w;

    int need;
    if (g_tab == TAB_APPS) {
        int n = disp_count();
        if (n < 1) n = 1;
        need = L.ay + grid_content_h(n, L) + S(2);
    } else if (g_tab == TAB_SYS) {
        need = sys_need_h();
    } else {
        int rows = g_note_count > 0 ? g_note_count : 1;
        int listh = rows * note_row_h();
        if (listh > S(240)) listh = S(240);
        need = L.ay + S(28) + S(6) + listh + S(2);
    }
    if (need < S(180)) need = S(180);
    dbg_log("need_h tab=%d n=%d cols=%d item_h=%d ay=%d need=%d",
            g_tab, g_tab == TAB_APPS ? disp_count() : g_note_count, L.cols, L.item_h, L.ay, need);
    return need;
}

static void place_expanded(void)
{
    /* 高度固定为配置值，切换页/内容增减都不再自动伸缩；内容超出可视区时由滚动承担（应用页滚轮 + 滚动条） */
    int w = S(g_cfg.dock_width);
    int h = S(g_cfg.dock_height);
    if (w < S(120)) w = S(200);
    if (h < S(120)) h = S(160);
    if (h > g_mon_h - S(24)) h = g_mon_h - S(24);
    apply_window(w, h);
    note_edit_position();
}

/* ---------------- 动画（胶面板 morph---------------- */
static void anim_tick(void)
{
    g_anim_step++;
    double p = (double)(g_anim_step + 1) / ANIM_STEPS;
    if (p > 1) p = 1;
    double t = 1 - pow(1 - p, 3);   /* easeOutCubic */

    int w0 = pill_w(), h0 = pill_h();
    int w1 = S(g_cfg.dock_width);
    int h1 = S(g_cfg.dock_height);
    if (h1 > g_mon_h - S(24)) h1 = g_mon_h - S(24);
    if (w1 < S(120)) w1 = S(200);

    int cw, ch;
    if (g_anim_dir > 0) {
        cw = (int)(w0 + (w1 - w0) * t);
        ch = (int)(h0 + (h1 - h0) * t);
    } else {
        cw = (int)(w1 + (w0 - w1) * t);
        ch = (int)(h1 + (h0 - h1) * t);
    }
    if (cw < 2) cw = 2;
    if (ch < 2) ch = 2;

    apply_window(cw, ch);

    if (g_anim_step >= ANIM_STEPS - 1) {
        KillTimer(g_hwnd, TIMER_ANIM);
        g_animating = 0;
        if (g_anim_dir > 0) {
            g_expanded = 1;
            place_expanded();
        } else {
            g_expanded = 0;
            g_scroll = 0;
            g_note_scroll = 0;
            g_body_scroll = 0;
            g_hover = HIT_NONE;
            /* 收起只是窗口缩小，不清分组/页签：只有标题栏 > 主动返回才退出 */
            if (g_tab == TAB_NOTES) collect_notes();
            place_hidden();
        }
        render();
        blit();
    }
}

static void start_expand(void)
{
    if (g_animating || g_expanded) return;
    g_animating = 1;
    g_anim_dir = 1;
    g_anim_step = 0;
    g_hover = HIT_NONE;
    if (g_cfg.acrylic) grab_acrylic(1);   /* 每次展开都按展开态几何重新抓 */
    SetTimer(g_hwnd, TIMER_ANIM, ANIM_INTERVAL, NULL);
}

static void start_shrink(void)
{
    g_pinned = 0;
    if (g_animating || !g_expanded) return;
    if (g_note_edit_owner) note_edit_flush();   /* 收起只落盘，保留编辑状态 */
    g_animating = 1;
    g_anim_dir = -1;
    g_anim_step = 0;
    g_hover = HIT_NONE;
    SetTimer(g_hwnd, TIMER_ANIM, ANIM_INTERVAL, NULL);
}

/* ---------------- 命中测试 ---------------- */
static int pt_in_panel(POINT pt, int* lx, int* ly)
{
    int px = g_x + g_sh, py = g_y + g_sh;
    *lx = pt.x - px;
    *ly = pt.y - py;
    return (pt.x >= px && pt.x < px + g_panel_w && pt.y >= py && pt.y < py + g_panel_h);
}

static int resize_margin(void) { return S(8); }

static int in_resize_zone(int lx, int ly)
{
    if (!g_cfg.resize_enabled) return 0;
    int m = resize_margin();
    if (is_top()) return (ly > g_panel_h - m) ? 1 : 0;   /* 顶部模式下边调高 */
    int right_edge = (wcscmp(g_cfg.dock_position, L"left") == 0) ? (lx < m) : (lx > g_panel_w - m);
    int bottom_edge = (ly > g_panel_h - m);
    int inner_edge = (wcscmp(g_cfg.dock_position, L"left") == 0) ? (lx < m) : (lx > g_panel_w - m);
    (void)right_edge;
    return bottom_edge || inner_edge;
}

static int hit_test(POINT pt)
{
    int lx = 0, ly = 0;
    if (!pt_in_panel(pt, &lx, &ly)) return HIT_NONE;
    if (!g_expanded || g_animating) return HIT_NONE;

    if (in_resize_zone(lx, ly)) return 5000;

    /* tabbar */
    if (ly < tabbar_h()) {
        int cy = tabbar_h() / 2;
        int iconbox = S(15);
        int bw = S(36), bh = S(32), bstep = S(38), bx0 = S(6);
        for (int i = 0; i < TAB_COUNT; i++) {
            int x = bx0 + i * bstep;
            if (lx >= x && lx < x + bw && ly >= cy - bh / 2 && ly < cy + bh / 2)
                return HIT_TAB_APP + i;
        }
        int btn = S(32);
        int hidex = g_panel_w - S(12) - btn / 2;
        int setx = hidex - btn - S(8);
        if (lx >= hidex - btn / 2 && lx < hidex + btn / 2 &&
            ly >= cy - btn / 2 && ly < cy + btn / 2) return HIT_BTN_HIDE;
        if (lx >= setx - btn / 2 && lx < setx + btn / 2 &&
            ly >= cy - btn / 2 && ly < cy + btn / 2) return HIT_BTN_SET;
        return HIT_NONE;
    }

    Layout L = layout_calc();
    if (g_tab == TAB_APPS) {
        if (g_bulk) {
            int by = tabbar_h() + S(2);
            int bh = bulk_bar_h();
            if (ly >= by && ly < by + bh) {
                int cnt = g_bulk_confirm ? 2 : 3;
                for (int k = 0; k < cnt; k++) {
                    int x0, y0, x1, y1;
                    bulk_btn_rect(k, &x0, &y0, &x1, &y1);
                    if (lx >= x0 && lx < x1 && ly >= y0 && ly < y1) {
                        if (k == 0) return HIT_BULK_DEL;
                        if (k == 1) return g_bulk_confirm ? HIT_BULK_BACK : HIT_BULK_CANCEL;
                        return HIT_BULK_ALL;
                    }
                }
                return HIT_NONE;
            }
      /* 了态下，条不响应勾选，避免*/
            if (g_bulk_confirm) return HIT_NONE;
        }
        int n = disp_count();
        for (int i = 0; i < n; i++) {
            int x, y, w, h;
            item_rect(i, L, &x, &y, &w, &h);
            if (lx >= x && lx < x + w && ly >= y && ly < y + h) {
                if (g_bulk) return (i < BULK_MAX) ? HIT_BULK_ITEM + i : HIT_NONE;
                return i;
            }
        }
        return HIT_NONE;
    }

    if (g_tab == TAB_SYS) {
        int pad = S(g_cfg.padding);
        int y = tabbar_h() + S(4) + tools_title_h() + 6 * sys_row_h() + S(9);
        int x0 = pad, x1 = g_panel_w - pad;
        if (lx >= x0 && lx < x1 && ly >= y && ly < y + tools_btn_h())
            return HIT_SYS_TASKMGR;
        return HIT_NONE;
    }

  /* 便签页：顶部按钮练+ 铺满的正文卡片*/
    {
        int sx = lx + g_sh, sy = ly + g_sh;
        for (int i = 0; i < 4; i++) {
            RECT r = note_tool_btn(i);
            if (sx >= r.left && sx < r.right && sy >= r.top && sy < r.bottom) {
                if (i == 3) return HIT_NOTE_NEW;
                if (i == 2) return HIT_NOTE_NEXT;
                if (!g_sel_note) return HIT_NONE;
                if (i == 0) return HIT_NOTE_DEL;
                return HIT_NOTE_PREV;
            }
        }
    }
    {
        RECT card;
        note_body_rect(&card);
        int sx = lx + g_sh, sy = ly + g_sh;
        if (sx >= card.left && sx < card.right && sy >= card.top && sy < card.bottom)
            return HIT_NOTE_BODY;
    }
    {   /* 顶部标题：点一下就改名（资源管理器 F2 效果！*/
        RECT bd = note_tool_btn(0);
        int sx = lx + g_sh, sy = ly + g_sh;
        if (g_sel_note && sx >= S(g_cfg.padding) && sx < bd.left - S(6) &&
            sy >= bd.top && sy < bd.bottom)
            return HIT_NOTE_TITLE;
    }
    return HIT_NONE;
}

/* ---------------- 条目动作 ---------------- */
static void resolve_path2(const wchar_t* in, wchar_t* out, int cap)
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

/* 目标是不是浏览器：返回对应的进程名（chrome.exe / msedge.exe ...！*/
static int browser_exe_of(const wchar_t* full, wchar_t* out, int cap)
{
    const wchar_t* b = full;
    for (const wchar_t* s = full; *s; s++) if (*s == L'\\' || *s == L'/') b = s + 1;
    wchar_t nm[128];
    wcsncpy(nm, b, 127); nm[127] = 0;
    wchar_t* dot = wcsrchr(nm, L'.');
    if (dot) *dot = 0;                       /* 去掉 .lnk / .exe */
    for (int i = 0; nm[i]; i++) if (nm[i] >= L'A' && nm[i] <= L'Z') nm[i] = (wchar_t)(nm[i] + 32);

    const wchar_t* exe = NULL;
    if (wcsstr(nm, L"chrome")) exe = L"chrome.exe";
    else if (wcsstr(nm, L"msedge") || wcsstr(nm, L"microsoft edge") || wcscmp(nm, L"edge") == 0) exe = L"msedge.exe";
    else if (wcsstr(nm, L"firefox")) exe = L"firefox.exe";
    else if (wcsstr(nm, L"brave")) exe = L"brave.exe";
    else if (wcsstr(nm, L"opera")) exe = L"opera.exe";
    if (!exe) return 0;
    wcsncpy(out, exe, cap - 1); out[cap - 1] = 0;
    return 1;
}

static int proc_running(const wchar_t* exe)
{
    HANDLE ss = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (ss == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe;
    memset(&pe, 0, sizeof(pe));
    pe.dwSize = sizeof(pe);
    int found = 0;
    if (Process32FirstW(ss, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exe) == 0) { found = 1; break; }
        } while (Process32NextW(ss, &pe));
    }
    CloseHandle(ss);
    return found;
}

typedef struct { const wchar_t* exe; HWND best; } FindWndCtx;

static BOOL CALLBACK find_browser_wnd(HWND h, LPARAM lp)
{
    FindWndCtx* f = (FindWndCtx*)lp;
    if (!IsWindowVisible(h)) return TRUE;
    if (GetWindow(h, GW_OWNER) != NULL) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    wchar_t cls[64];
    cls[0] = 0;
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"Chrome_WidgetWin_1") != 0 && wcscmp(cls, L"Chrome_WidgetWin_2") != 0)
        return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return TRUE;
    HANDLE ph = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!ph) return TRUE;
    wchar_t pn[MAX_PATH];
    pn[0] = 0;
    DWORD n = GetModuleFileNameExW(ph, NULL, pn, MAX_PATH);
    CloseHandle(ph);
    if (!n) return TRUE;
    const wchar_t* b = wcsrchr(pn, L'\\');
    b = b ? b + 1 : pn;
    if (_wcsicmp(b, f->exe) != 0) return TRUE;
    f->best = h;
    return FALSE;
}

/* 已有浏览器窗口就切过去，不再重复开新的 */
static int activate_exe_window(const wchar_t* exe)
{
    FindWndCtx f;
    f.exe = exe;
    f.best = NULL;
    EnumWindows(find_browser_wnd, (LPARAM)&f);
    if (!f.best) return 0;
    if (IsIconic(f.best)) ShowWindow(f.best, SW_RESTORE);
    SetForegroundWindow(f.best);
    return 1;
}

static void launch_path(const wchar_t* p)
{
    if (!p || !p[0]) return;
    wchar_t full[APP_PATH_CAP];
    resolve_path2(p, full, APP_PATH_CAP);

    /* 防抖：同一目标 800ms 内只执行一次，避免一次点击被轮询/菜单重入放大成连开 */
    static wchar_t last[APP_PATH_CAP];
    static DWORD last_tick;
    DWORD now = GetTickCount();
    if (last[0] && _wcsicmp(last, full) == 0 && (now - last_tick) < 800) {
        dbg_log("launch skip dup %s", u8(full));
        return;
    }
    wcsncpy(last, full, APP_PATH_CAP - 1);
    last[APP_PATH_CAP - 1] = 0;
    last_tick = now;

    /* 浏览器已在跑：只激活已有窗口，不再新开 */
    wchar_t bexe[64];
    if (browser_exe_of(full, bexe, 64) && proc_running(bexe)) {
        if (activate_exe_window(bexe)) {
            dbg_log("launch activate %s (already running)", u8(bexe));
            return;
        }
    }

    dbg_log("launch %s", u8(full));
    HINSTANCE r = ShellExecuteW(NULL, L"open", full, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) dbg_log("launch fail %d", (int)(INT_PTR)r);
}

static void save_cfg(void)
{
    if (!config_save(&g_cfg, g_cfg_path)) dbg_log("config_save FAIL");
}

static void stamp_now(wchar_t* out, int cap)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snwprintf(out, cap - 1, L"%04d-%02d-%02d %02d:%02d",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    out[cap - 1] = 0;
}

static void edit_note(AppItem* it);
static void rename_item_at(int di);
static void add_note_item(void);
static void add_group_item(void);

static void place_expanded(void);

static void switch_tab(int t)
{
    dbg_log("switch_tab %d", t);
    if (g_tab == t) return;
    g_tab = t;
    g_scroll = 0;
    g_note_scroll = 0;
    g_body_scroll = 0;
    if (g_note_edit_owner) note_edit_flush();   /* 切页只落盘，回到便签页继续编辑 */
    if (g_bulk) {
        g_bulk = 0;
        memset(g_bulk_sel, 0, sizeof(g_bulk_sel));
        g_bulk_confirm = 0;
    }
    if (t == TAB_NOTES) {
        collect_notes();
        if (!g_sel_note && g_note_count > 0) g_sel_note = g_notes[0];
        g_body_scroll = 0;
    }
    if (t == TAB_SYS && g_sys_evt) SetEvent(g_sys_evt);   /* 让后台线程立刻补采一欠*/
    g_hover = HIT_NONE;
    if (g_expanded && !g_animating) place_expanded();
    render();
    blit();
}

/* 标题栏设置旁 >：返回。分组内退出分组；便签页回应用页；其余页面无返回目标 */
static void do_back(void)
{
    if (g_in_group && g_group_item) {
        leave_group();
        collect_notes();
        dbg_log("back leave_group");
        render();
        blit();
        return;
    }
    if (g_tab == TAB_NOTES) {
        if (g_note_edit_owner) note_edit_commit();
        switch_tab(TAB_APPS);
        dbg_log("back from notes");
        return;
    }
    render();
    blit();
}

static void activate_hit(int hit)
{
    if (hit == HIT_BULK_CANCEL) { bulk_exit(); return; }
    if (hit == HIT_BULK_BACK) { g_bulk_confirm = 0; render(); blit(); return; }
    if (hit == HIT_BULK_ALL) {
        int n = disp_count();
        int all = (bulk_sel_count() >= n && n > 0);
        for (int i = 0; i < BULK_MAX; i++)
            g_bulk_sel[i] = (i < n && !all) ? 1 : 0;
        render();
        blit();
        return;
    }
    if (hit == HIT_BULK_DEL) {
        if (!g_bulk_confirm) {
            if (bulk_sel_count() < 1) return;
            g_bulk_confirm = 1;
            render();
            blit();
        } else {
            bulk_apply();
        }
        return;
    }
    if (hit >= HIT_BULK_ITEM && hit < HIT_BULK_ITEM + BULK_MAX) {
        int i = hit - HIT_BULK_ITEM;
        if (i >= 0 && i < BULK_MAX && i < disp_count()) {
            g_bulk_sel[i] = g_bulk_sel[i] ? 0 : 1;
            render();
            blit();
        }
        return;
    }

    if (hit >= HIT_NOTE_ITEM && hit < HIT_NOTE_ITEM + 1000) {
        int i = hit - HIT_NOTE_ITEM;
        if (i >= 0 && i < g_note_count) {
            if (g_note_edit_owner && g_note_edit_owner != g_notes[i]) note_edit_commit();
            g_sel_note = g_notes[i];
            g_body_scroll = 0;
            render();
            blit();
      /* 点列表项即进入文编辑，省一次点击，避免"点了没反片空的错*/
            edit_note(g_sel_note);
        }
        return;
    }

    if (g_tab == TAB_APPS) {
        if (hit < 0 || hit >= 1000) return;
        AppItem* it = disp_item(hit);
        if (!it) return;   /* 空白格不再退出分组，只有标题栏 > 才退出 */
        if (it->kind == KIND_GROUP) { enter_group(it); render(); blit(); return; }
        if (it->kind == KIND_NOTE) {
            g_sel_note = it;
            switch_tab(TAB_NOTES);
            render();
            blit();
            return;
        }
        launch_path(it->path);
    }
}

/* ---------------- 便内嵌编辑（文区就地编辑，不再弹外部窗口---------------- */
static void note_edit_style(void)
{
    COLORREF bg = note_card_bg();
    if (bg != g_edit_bg || !g_edit_brush) {
        g_edit_bg = bg;
        if (g_edit_brush) { DeleteObject(g_edit_brush); g_edit_brush = NULL; }
        g_edit_brush = CreateSolidBrush(bg);
    }
    if (!g_edit_font || g_edit_font_px != note_text_px()) {
        int fpx = note_text_px();   /* 与查看同一字号，不再大小跳叁*/
        g_edit_font_px = fpx;
        if (g_edit_font) { DeleteObject(g_edit_font); g_edit_font = NULL; }
        g_edit_font = CreateFontW(-fpx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    }
}

static void note_edit_position(void)
{
    if (!g_note_host) return;
    RECT rc;
    note_body_rect(&rc);
    int pad = S(7);
    int ew = (rc.right - rc.left) - pad * 2;      /* 与查看态折行宽度完全一臀*/
    int eh = (rc.bottom - rc.top) - pad * 2;
    if (ew < S(60) || eh < S(40)) return;
    /* 宿主只覆盖卡片内 1px，避免把卡片圆角描边和圆角外的面板背景糊成方址*/
    int x = g_x + rc.left + 1;
    int y = g_y + rc.top + 1;
    int w = (rc.right - rc.left) - 2;
    int h = (rc.bottom - rc.top) - 2;
    static RECT last;
    if (x == last.left && y == last.top && w == last.right && h == last.bottom) return;
    last.left = x; last.top = y; last.right = w; last.bottom = h;
    SetWindowPos(g_note_host, HWND_TOPMOST, x, y, (rc.right - rc.left) - 2,
                 (rc.bottom - rc.top) - 2, SWP_NOACTIVATE);
    {   /* 宿主窗口本身裁成圆角，和查看态卡片圆角一致，不出现直角方址*/
        HRGN rg = CreateRoundRectRgn(0, 0, (rc.right - rc.left) - 1,
                                     (rc.bottom - rc.top) - 1, S(12), S(12));
        if (rg) SetWindowRgn(g_note_host, rg, TRUE);
    }
    if (g_note_edit)
        MoveWindow(g_note_edit, pad - 1, pad - 1, ew, eh, TRUE);
}

static void note_edit_flush(void)
{
    if (!g_note_host) return;
    if (g_note_edit_owner && g_note_edit && IsWindowVisible(g_note_host)) {
        wchar_t* buf = (wchar_t*)calloc(APP_NOTE_CAP, sizeof(wchar_t));
        if (buf) {
            if (g_note_ph) buf[0] = 0;   /* 占位提示不算正文 */
            else GetWindowTextW(g_note_edit, buf, APP_NOTE_CAP);
            note_normalize_text(buf, APP_NOTE_CAP);   /* 换行统一 + 去掉结尾空行，保证下次查看与编辑一臀*/
            const wchar_t* old = g_note_edit_owner->note ? g_note_edit_owner->note : L"";
            if (wcscmp(buf, old) != 0) {
                size_t n = wcslen(buf);
                wchar_t* nb = (wchar_t*)malloc(sizeof(wchar_t) * (n + 1));
                if (nb) {
                    wcscpy(nb, buf);
                    if (g_note_edit_owner->note) free(g_note_edit_owner->note);
                    g_note_edit_owner->note = nb;
                    stamp_now(g_note_edit_owner->note_time, 32);
                    save_cfg();
                    dbg_log("note saved %s", u8(g_note_edit_owner->name));
                }
            }
            free(buf);
        }
    }
}

/* 真正退出编辑：先落盘，再清状态与隐藏 */
static void note_edit_commit(void)
{
    if (!g_note_host) return;
    note_edit_flush();
    g_note_edit_owner = NULL;
    g_note_ph = 0;
    ShowWindow(g_note_host, SW_HIDE);
    note_release_keyboard();
    g_need_repaint = 1;   /* leaving edit mode must repaint the body at once */
}

/* 地把焦点交给（本进程主窗口是 NOACTIVATE，需挂靠前台线程*/
static void force_focus(HWND h)
{
    if (!h) return;
    HWND fg = GetForegroundWindow();
    DWORD fgt = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    DWORD me = GetCurrentThreadId();
    int att = (fgt && fgt != me);
    if (att) AttachThreadInput(fgt, me, TRUE);
    ShowWindow(h, SW_SHOW);
    BringWindowToTop(h);
    SetForegroundWindow(h);
    SetActiveWindow(h);
    if (att) AttachThreadInput(fgt, me, FALSE);
    if (GetForegroundWindow() != h) {
    /* 前台锁未解除：模拟一次 Alt 键，再次尝试（Win32 常见兜底，不打扰输入） */
        keybd_event(VK_MENU, 0, KEYEVENTF_EXTENDEDKEY, 0);
        keybd_event(VK_MENU, 0, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, 0);
        if (att) AttachThreadInput(fgt, me, TRUE);
        SetForegroundWindow(h);
        SetActiveWindow(h);
        if (att) AttachThreadInput(fgt, me, FALSE);
    }
    if (GetForegroundWindow() != h) {
    /* 后兜底：SwitchToThisWindow 不受前台锁限制，能拿到键*/
        typedef void (WINAPI *PSTW)(HWND, BOOL);
        HMODULE u = GetModuleHandleW(L"user32.dll");
        PSTW p = u ? (PSTW)(void*)GetProcAddress(u, "SwitchToThisWindow") : NULL;
        if (p) p(h, TRUE);
    }
}

/* 便签 EDIT 子类化：占位提示态下，任何输允点击先清掉提示文字，避免提示被当成正文*/
static LRESULT CALLBACK note_edit_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (g_note_ph) {
        int wipe = 0;
        if (m == WM_CHAR && wp >= 32) wipe = 1;
        else if (m == WM_KEYDOWN && (wp == VK_BACK || wp == VK_DELETE || wp == VK_RETURN)) wipe = 1;
        else if (m == WM_PASTE || m == WM_CUT || m == WM_CLEAR) wipe = 1;
        else if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) wipe = 1;
        if (wipe) {
            g_note_ph = 0;
            SetWindowTextW(h, L"");
            InvalidateRect(h, NULL, TRUE);
        }
    }
    if (g_note_edit_old) return CallWindowProcW(g_note_edit_old, h, m, wp, lp);
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK note_host_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
    case WM_SETFOCUS:
    case WM_LBUTTONDOWN:
    /* 焦点兜底：浮层一旦激击，焦点必须落在 EDIT 上，避免"能看见却打不了字" */
        if (g_note_edit && IsWindow(g_note_edit)) SetFocus(g_note_edit);
        if (m == WM_LBUTTONDOWN) return 0;
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
    /* 与文卡片同色，外加圈强调色描边：进入编辑状态一眼可见，不再"点了像空 */
        HBRUSH b = CreateSolidBrush(note_card_bg());
        FillRect(dc, &rc, b);
        DeleteObject(b);
        {
            HBRUSH fb = CreateSolidBrush(note_card_bg());
            HPEN   pn = CreatePen(PS_SOLID, 1, g_w11_accent);
            HGDIOBJ ob = SelectObject(dc, fb);
            HGDIOBJ op = SelectObject(dc, pn);
            HGDIOBJ obk = SelectObject(dc, GetStockObject(NULL_BRUSH));
            RoundRect(dc, 0, 0, rc.right, rc.bottom, S(10), S(10));
            SelectObject(dc, obk);
            SelectObject(dc, op);
            SelectObject(dc, ob);
            DeleteObject(pn);
            DeleteObject(fb);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        note_edit_style();
        SetBkMode(dc, OPAQUE);
        {
            COLORREF t = w11_text(), b = note_card_bg();
            if (g_note_ph)   /* 占位提示：中间灰，和正文区分 */
                SetTextColor(dc, RGB((GetRValue(t) + GetRValue(b)) / 2,
                                     (GetGValue(t) + GetGValue(b)) / 2,
                                     (GetBValue(t) + GetBValue(b)) / 2));
            else   /* 与查看态同一混色（查看态正文是 alpha=228 混合），
                      否则编辑时字会突然变亮变粗，看着像字体变了" */
                SetTextColor(dc, RGB((GetRValue(t) * 228 + GetRValue(b) * 27) / 255,
                                     (GetGValue(t) * 228 + GetGValue(b) * 27) / 255,
                                     (GetBValue(t) * 228 + GetBValue(b) * 27) / 255));
        }
        SetBkColor(dc, note_card_bg());
        return (LRESULT)g_edit_brush;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void note_edit_open(AppItem* it)
{
    if (!it) return;
    if (g_note_host && g_note_edit_owner == it && IsWindowVisible(g_note_host)) {
        force_focus(g_note_host);
        SetFocus(g_note_edit);
        return;
    }
    if (g_note_edit_owner) note_edit_commit();
    note_edit_style();

    if (!g_note_host) {
        static int reg = 0;
        if (!reg) {
            WNDCLASSEXW wc;
            memset(&wc, 0, sizeof(wc));
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = note_host_proc;
            wc.hInstance = GetModuleHandleW(NULL);
            wc.hCursor = LoadCursorW(NULL, IDC_IBEAM);
            wc.lpszClassName = L"EdgeDockNoteHost";
            RegisterClassExW(&wc);
            reg = 1;
        }
        g_note_host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                      L"EdgeDockNoteHost", L"", WS_POPUP,
                                      0, 0, 10, 10, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!g_note_host) { dbg_log("note host fail %lu", GetLastError()); return; }
        g_note_edit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL |
            ES_WANTRETURN | ES_NOHIDESEL,
            0, 0, 10, 10, g_note_host, (HMENU)5001, GetModuleHandleW(NULL), NULL);
        if (!g_note_edit) { dbg_log("note edit fail %lu", GetLastError()); return; }
        g_note_edit_old = (WNDPROC)(void*)SetWindowLongPtrW(g_note_edit, GWLP_WNDPROC,
                                                            (LONG_PTR)note_edit_proc);
        SendMessageW(g_note_edit, WM_SETFONT, (WPARAM)g_edit_font, TRUE);
        SendMessageW(g_note_edit, EM_SETLIMITTEXT, (WPARAM)(APP_NOTE_CAP - 1), 0);
    /* 左右边距归零：文字起点与查看态严格对齐（查看态由卡片内边跃S(7) 控制！*/
        SendMessageW(g_note_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                     MAKELPARAM(0, 0));
    }
    {
        const wchar_t* body = (it->note && it->note[0]) ? it->note : L"";
        if (body[0]) {
            g_note_ph = 0;
            /* 灌进 EDIT 前先做一次换行规范化（\n -> \r\n，去掉结尾空行）！               EDIT 控件不认单个 \n，不统一就会出现"查看有分段、编辑挤一片 */
            {
                size_t n = wcslen(body);
                wchar_t* tmp = (wchar_t*)malloc(sizeof(wchar_t) * (n * 2 + 2));
                if (tmp) {
                    wcscpy(tmp, body);
                    note_normalize_text(tmp, n * 2 + 2);
                    SetWindowTextW(g_note_edit, tmp);
                    {   /* DBG: 校验灌进 EDIT 的文本换行是否已统一 */
                        int lf = 0, crlf = 0;
                        for (const wchar_t* q = tmp; *q; q++) {
                            if (*q == L'\n') { lf++; if (q > tmp && q[-1] == L'\r') crlf++; }
                        }
                        dbg_log("edit open norm len=%d lf=%d crlf=%d", (int)wcslen(tmp), lf, crlf);
                    }
                    free(tmp);
                } else {
                    SetWindowTextW(g_note_edit, body);
                }
            }
        } else {
      /* 空便签：多行 EDIT 不支持EM_SETCUEBANNER，这里自绘占位提示，避免点开一片空癌*/
            g_note_ph = 1;
            SetWindowTextW(g_note_edit, L"在这里输入便签内容…");
        }
    }
    SendMessageW(g_note_edit, WM_SETFONT, (WPARAM)g_edit_font, TRUE);   /* 字号可能已随设置变化 */
    g_note_edit_owner = it;
    note_edit_position();
    force_focus(g_note_host);
    SetFocus(g_note_edit);
    if (g_note_ph) {
  /* 占位态：全选，首个输入字符直接替换提示文字 */
        SendMessageW(g_note_edit, EM_SETSEL, 0, -1);
    } else {
  /* 光标按点击位置落点：点在文字上就落在该字符前，点在空白处则落到文末　     绝不全选（全选后首键输入会替换原文，表现戈点击就空癌！*/
        int len = GetWindowTextLengthW(g_note_edit);
        int idx = len;
        POINT cp;
        if (GetCursorPos(&cp)) {
            POINT ep = cp;
            MapWindowPoints(NULL, g_note_edit, &ep, 1);
            RECT ec;
            GetClientRect(g_note_edit, &ec);
            if (PtInRect(&ec, ep)) {
                LRESULT cr = SendMessageW(g_note_edit, EM_CHARFROMPOS, 0,
                                          MAKELPARAM(ep.x, ep.y));
                int ci = (int)LOWORD(cr);
                if (ci >= 0 && ci <= len) idx = ci;
            }
        }
        SendMessageW(g_note_edit, EM_SETSEL, (WPARAM)idx, (LPARAM)idx);
  /* 关键：打开时把视口锁在顶部，与查看态首行逐像素对齐　     以前这里 EM_SCROLLCARET 会滚到文末，而文末往往是空行，
     于是"点开一片空癌；输入后 ES_AUTOVSCROLL 会自然跟随光栅*/
        SendMessageW(g_note_edit, WM_VSCROLL, SB_TOP, 0);
        SendMessageW(g_note_edit, WM_HSCROLL, SB_LEFT, 0);
    }
    InvalidateRect(g_note_edit, NULL, TRUE);
    render();
    blit();
}

/* 兼旧调用点：改为打面板内嵌编较*/
static void edit_note(AppItem* it)
{
    note_edit_open(it);
}

/* ---------------- 原地命名 / 重命名（资源管理器式内联编辑，不另开窗口！---------------- */
static void name_edit_close(int commit);

static COLORREF name_box_bg(void) { return note_card_bg(); }

static int name_edit_font_px_of(void)
{
    return (g_nm_mode == 1) ? ed_text_font_px(10) : text_font_px();
}

static HFONT name_edit_font(void)
{
    int fpx = name_edit_font_px_of();
    if (fpx < 10) fpx = 10;
    if (!g_nm_font || g_nm_font_px != fpx) {
        g_nm_font_px = fpx;
        if (g_nm_font) { DeleteObject(g_nm_font); g_nm_font = NULL; }
        g_nm_font = CreateFontW(-fpx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    }
    return g_nm_font;
}

/* 命名框贴到名字原位：应用页贴在条目文字上，便签页贴在顶部标题一*/
static void name_edit_position(void)
{
    if (!g_nm_host) return;
    Layout L = layout_calc();
    int sx, sy, sw, sh;
    if (g_nm_mode == 1) {
        RECT bd = note_tool_btn(0);
        int x0 = L.pad;
        int x1 = (bd.left - g_sh) - S(8);
        if (x1 < x0 + S(70)) x1 = x0 + S(70);
        sx = g_x + g_sh + x0;
        sw = x1 - x0;
        sy = g_y + g_sh + L.ay;
        sh = ed_text_font_px(10) + S(8);
    } else {
        int x, y, w, h;
        if (g_nm_di < 0) return;
        item_rect(g_nm_di, L, &x, &y, &w, &h);
        sx = g_x + g_sh + x - L.gap / 2;
        sw = w + L.gap;
        sy = g_y + g_sh + y + L.cell + S(1);
        sh = (L.text_h > S(20)) ? L.text_h : S(20);
    }
    if (sw < S(48)) sw = S(48);
    if (sh < S(18)) sh = S(18);
    static RECT last;
    if (sx == last.left && sy == last.top && sw == last.right && sh == last.bottom) return;
    last.left = sx; last.top = sy; last.right = sw; last.bottom = sh;
    SetWindowPos(g_nm_host, HWND_TOPMOST, sx, sy, sw, sh, SWP_NOACTIVATE);
    if (g_nm_edit) MoveWindow(g_nm_edit, 0, 0, sw, sh, TRUE);
    if (g_nm_edit) SendMessageW(g_nm_edit, WM_SETFONT, (WPARAM)name_edit_font(), TRUE);
}

static LRESULT CALLBACK name_edit_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_KEYDOWN) {
        if (wp == VK_RETURN) { name_edit_close(1); return 0; }
        if (wp == VK_ESCAPE) { name_edit_close(0); return 0; }
    }
    if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_TAB)) return 0;
    return CallWindowProcW(g_nm_old, h, m, wp, lp);
}

static LRESULT CALLBACK name_host_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        /* 点到别处即提交，与资源管理器一臀*/
        if (LOWORD(wp) == WA_INACTIVE && !g_nm_closing) name_edit_close(1);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH b = CreateSolidBrush(name_box_bg());
        FillRect(dc, &rc, b);
        DeleteObject(b);
        HPEN pn = CreatePen(PS_SOLID, 1, g_w11_accent);
        HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        HGDIOBJ op = SelectObject(dc, pn);
        RoundRect(dc, 0, 0, rc.right, rc.bottom, S(6), S(6));
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pn);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        if (!g_nm_brush) g_nm_brush = CreateSolidBrush(name_box_bg());
        SetBkMode(dc, OPAQUE);
        SetTextColor(dc, w11_text());
        SetBkColor(dc, name_box_bg());
        return (LRESULT)g_nm_brush;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void name_edit_close(int commit)
{
    if (!g_nm_host || g_nm_closing || !g_nm_owner) return;
    g_nm_closing = 1;

    AppItem* it = g_nm_owner;
    int is_new = g_nm_is_new;
    wchar_t buf[APP_NAME_CAP];
    buf[0] = 0;
    if (g_nm_edit) GetWindowTextW(g_nm_edit, buf, APP_NAME_CAP);

    /* 去掉首尾空白 */
    {
        wchar_t* s = buf;
        while (*s == L' ' || *s == L'\t' || *s == 0x3000) s++;
        wchar_t* e = s + wcslen(s);
        while (e > s && (e[-1] == L' ' || e[-1] == L'\t' || e[-1] == 0x3000)) e--;
        *e = 0;
        if (s != buf) memmove(buf, s, ((size_t)(e - s) + 1) * sizeof(wchar_t));
    }

    g_nm_owner = NULL;
    g_nm_di = -1;
    g_nm_is_new = 0;
    ShowWindow(g_nm_host, SW_HIDE);

    int changed = 0;
    if (commit) {
        if (buf[0]) {
            if (wcscmp(buf, it->name) != 0) {
                wcsncpy(it->name, buf, APP_NAME_CAP - 1);
                it->name[APP_NAME_CAP - 1] = 0;
                changed = 1;
            }
        } else if (!it->name[0]) {
            /* 不命名就落默认名，和 Windows 新建文件夹一臀*/
            wcscpy(it->name, it->kind == KIND_NOTE ? L"新便签"
                           : (it->kind == KIND_GROUP ? L"新分组" : L"新项目"));
            changed = 1;
        }
    } else if (is_new && !it->name[0]) {
        wcscpy(it->name, it->kind == KIND_NOTE ? L"新便签"
                       : (it->kind == KIND_GROUP ? L"新分组" : L"新项目"));
        changed = 1;
    }

    if (changed) {
        if (it->kind == KIND_NOTE) collect_notes();
        save_cfg();
        dbg_log("name -> %s", u8(it->name));
    }
    g_nm_closing = 0;
    render();
    blit();
}

static void name_edit_begin(AppItem* it, int mode, int di, int is_new)
{
    if (!it) return;
    if (g_note_edit_owner) note_edit_commit();
    if (g_nm_host && g_nm_owner) name_edit_close(1);

    g_nm_owner = it;
    g_nm_mode = mode;
    g_nm_di = di;
    g_nm_is_new = is_new;

    if (!g_nm_host) {
        static int reg = 0;
        if (!reg) {
            WNDCLASSEXW wc;
            memset(&wc, 0, sizeof(wc));
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = name_host_proc;
            wc.hInstance = GetModuleHandleW(NULL);
            wc.hCursor = LoadCursorW(NULL, IDC_IBEAM);
            wc.lpszClassName = L"EdgeDockNameHost";
            RegisterClassExW(&wc);
            reg = 1;
        }
        g_nm_host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"EdgeDockNameHost", L"",
                                    WS_POPUP, 0, 0, 80, 20, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!g_nm_host) { dbg_log("name host fail %lu", GetLastError()); return; }
        g_nm_edit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_CENTER | ES_NOHIDESEL,
            0, 0, 80, 20, g_nm_host, (HMENU)6001, GetModuleHandleW(NULL), NULL);
        if (!g_nm_edit) { dbg_log("name edit fail %lu", GetLastError()); return; }
        g_nm_old = (WNDPROC)SetWindowLongPtrW(g_nm_edit, GWLP_WNDPROC, (LONG_PTR)name_edit_proc);
        SendMessageW(g_nm_edit, EM_SETLIMITTEXT, (WPARAM)(APP_NAME_CAP - 1), 0);
        SendMessageW(g_nm_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                     MAKELPARAM(S(2), S(2)));
    }
    SendMessageW(g_nm_edit, WM_SETFONT, (WPARAM)name_edit_font(), TRUE);
    SetWindowTextW(g_nm_edit, it->name[0] ? it->name : L"");
    name_edit_position();
    ShowWindow(g_nm_host, SW_SHOW);
    force_focus(g_nm_host);
    SetFocus(g_nm_edit);
    SendMessageW(g_nm_edit, EM_SETSEL, 0, -1);
    render();
    blit();
}

static void name_edit_sync(void)
{
    if (!g_nm_host || !g_nm_owner) return;
    int ok = g_expanded && !g_animating &&
             ((g_nm_mode == 1 && g_tab == TAB_NOTES) || (g_nm_mode == 0 && g_tab == TAB_APPS));
    if (!ok) { name_edit_close(1); return; }
    name_edit_position();
}

static void rename_item_at(int di)
{
    name_edit_begin(disp_item(di), 0, di, 0);
}

/* 便签新建/改名：直接盖在便签页顶部标题位置 */
static void rename_note_title(int is_new)
{
    if (!g_sel_note) return;
    name_edit_begin(g_sel_note, 1, -1, is_new);
}

/* 便签切换：dir=-1 上一条，+1 下一条，环形 */
static void note_step(int dir)
{
    if (g_note_count <= 0) return;
    int cur = -1;
    for (int i = 0; i < g_note_count; i++) if (g_notes[i] == g_sel_note) { cur = i; break; }
    if (cur < 0) cur = 0;
    int nx = cur + dir;
    if (nx < 0) nx = g_note_count - 1;
    if (nx >= g_note_count) nx = 0;
    if (g_note_edit_owner) note_edit_commit();
    g_sel_note = g_notes[nx];
    g_body_scroll = 0;
    dbg_log("note step %d -> %d/%d", dir, nx, g_note_count);
    render();
    blit();
}

/* 删除当前便签（二次确认后彻底移除并保存） */
static void delete_note_now(AppItem* it)
{
    if (!it) return;
    wchar_t nm[APP_NAME_CAP];
    wcsncpy(nm, it->name[0] ? it->name : L"新便签", APP_NAME_CAP - 1);
    nm[APP_NAME_CAP - 1] = 0;
    wchar_t msg[512];
    _snwprintf(msg, 511, L"删除便签「%s」？\n\n删除后无法恢复。", nm);
    msg[511] = 0;
    if (MessageBoxW(g_hwnd, msg, L"删除便签", MB_YESNO | MB_ICONWARNING | MB_TOPMOST) != IDYES)
        return;

    note_edit_commit();

    int idx = -1;
    for (int i = 0; i < g_cfg.app_count; i++) if (&g_cfg.apps[i] == it) { idx = i; break; }
    if (idx < 0) {
        /* 分组内子项不在这里删，避免破坏分组结极*/
        dbg_log("note del: grouped note, skip");
        return;
    }

    if (it->note) { free(it->note); it->note = NULL; }
    for (int i = idx; i < g_cfg.app_count - 1; i++) g_cfg.apps[i] = g_cfg.apps[i + 1];
    g_cfg.app_count--;
    memset(&g_cfg.apps[g_cfg.app_count], 0, sizeof(AppItem));
    save_cfg();
    g_sel_note = NULL;
    collect_notes();
    if (g_note_count > 0) g_sel_note = g_notes[0];
    g_body_scroll = 0;
    dbg_log("note deleted, left=%d", g_note_count);
    render();
    blit();
}

static int container_add_raw(const wchar_t* name, const wchar_t* path, int kind);

static void add_note_item(void)
{
  /* 新建便签一律落在「当前容器」：分组内就进这个分组，不跑到分组外面 */
    int in_grp = (g_in_group && g_group_item) ? 1 : 0;
    AppItem* gsave = in_grp ? g_group_item : NULL;
    AppItem* base = in_grp ? g_group_item->children : g_cfg.apps;
    int base_n = in_grp ? g_group_item->child_count : g_cfg.app_count;

  /* 防呆：当前容器已存在空白「新便签」时直接复用它，避免堆出多条重复项 */
    for (int i = 0; i < base_n; i++) {
        AppItem* it = &base[i];
        if (it->kind != KIND_NOTE) continue;
        if (wcscmp(it->name, L"新便签")) continue;
        if (it->note && it->note[0]) continue;
        reset_view();
        if (gsave) enter_group(gsave);
        collect_notes();
        g_sel_note = it;
        g_tab = TAB_NOTES;
        g_body_scroll = 0;
        render();
        blit();
        rename_note_title(1);   /* 新建即可命名，不命名保留默认名 */
        return;
    }

    if (base_n >= MAX_APPS) {
        MessageBoxW(g_hwnd, L"条目数量已达上限", L"EdgeDock", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }
    if (!container_add_raw(L"新便签", NULL, KIND_NOTE)) return;

    AppItem* ni = NULL;
    if (in_grp && g_group_item && g_group_item->child_count > 0)
        ni = &g_group_item->children[g_group_item->child_count - 1];
    else if (!in_grp && g_cfg.app_count > 0)
        ni = &g_cfg.apps[g_cfg.app_count - 1];
    if (!ni) return;
    stamp_now(ni->note_time, 32);

    reset_view();
    if (gsave) enter_group(gsave);
    collect_notes();
    g_sel_note = ni;
    g_tab = TAB_NOTES;
    g_body_scroll = 0;
    save_cfg();
    render();
    blit();
    dbg_log("note added, in_group=%d count=%d", in_grp,
            in_grp && gsave ? gsave->child_count : g_cfg.app_count);
    rename_note_title(1);   /* 新建即可命名，不命名保留默认名 */
}

/* 新建分组：与 Windows 新建文件夹一样，先建出默认名条目，再在原位进入命名 */
static void add_group_item(void)
{
    int in_grp = (g_in_group && g_group_item) ? 1 : 0;
    AppItem* gsave = in_grp ? g_group_item : NULL;
    int base_n = in_grp ? g_group_item->child_count : g_cfg.app_count;

    if (base_n >= MAX_APPS) {
        MessageBoxW(g_hwnd, L"条目数量已达上限", L"EdgeDock",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }
    if (!container_add_raw(L"新分组", NULL, KIND_GROUP)) return;

    AppItem* ni = NULL;
    if (in_grp && g_group_item && g_group_item->child_count > 0)
        ni = &g_group_item->children[g_group_item->child_count - 1];
    else if (!in_grp && g_cfg.app_count > 0)
        ni = &g_cfg.apps[g_cfg.app_count - 1];
    if (!ni) return;

    reset_view();
    if (gsave) enter_group(gsave);
    g_tab = TAB_APPS;
    ed_icon_cache_clear();

    int di = -1;
    for (int i = 0; i < g_view_count; i++) {
        if (&g_view[i] == ni) { di = i; break; }
    }
    if (di < 0) {
        save_cfg();
        render();
        blit();
        return;
    }

    /* 新条目在最末，先滚到可见区，命名框才不会落到面板外 */
    {
        Layout L = layout_calc();
        int row = di / L.cols;
        int need = L.ay + (row + 1) * L.item_h - L.gap - apps_view_h(L);
        if (need > 0) g_scroll = need;
        int maxs = apps_scroll_max();
        if (g_scroll > maxs) g_scroll = maxs;
        if (g_scroll < 0) g_scroll = 0;
    }
    save_cfg();
    render();
    blit();
    dbg_log("group added, in_group=%d count=%d", in_grp, g_view_count);
    name_edit_begin(ni, 0, di, 1);   /* 建完立即原地命名：回车提交、Esc 保留默认名 */
}

/* ---------------- 添加图标 / 分组管理 ---------------- */

/* 在当前主菜单（或当前分组内）追加一项（只改数据，不刷新界面） */
static int container_add_raw(const wchar_t* name, const wchar_t* path, int kind)
{
    AppItem** slot;
    int* cnt;
    if (g_in_group && g_group_item) {
        slot = &g_group_item->children;
        cnt = &g_group_item->child_count;
    } else {
        slot = &g_cfg.apps;
        cnt = &g_cfg.app_count;
    }
    int n = *cnt;
    if (n >= MAX_APPS) return 0;
    AppItem* na = (AppItem*)realloc(*slot, sizeof(AppItem) * (n + 1));
    if (!na) return 0;
    *slot = na;
    memset(&na[n], 0, sizeof(AppItem));
    if (name) {
        wcsncpy(na[n].name, name, APP_NAME_CAP - 1);
        na[n].name[APP_NAME_CAP - 1] = 0;
    }
    if (path) {
        wcsncpy(na[n].path, path, APP_PATH_CAP - 1);
        na[n].path[APP_PATH_CAP - 1] = 0;
    }
    na[n].kind = kind;
    *cnt = n + 1;
    return 1;
}

/* 条目增删后的统一刷新：重建视图、清图标缓存、保存并重绘 */
static void after_items_changed(void)
{
    int grp = g_in_group ? 1 : 0;
    AppItem* gsave = g_group_item;
    reset_view();
    ed_icon_cache_clear();
    if (grp && gsave) enter_group(gsave);
    save_cfg();
    render();
    blit();
}

/* 在当前主菜单（或当前分组内）追加一项 */
static void container_add(const wchar_t* name, const wchar_t* path, int kind)
{
    if (!container_add_raw(name, path, kind)) {
        MessageBoxW(g_hwnd, L"条目数量已达上限", L"EdgeDock",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }
    after_items_changed();
    dbg_log("add item kind=%d now=%d", kind,
            (g_in_group && g_group_item) ? g_group_item->child_count : g_cfg.app_count);
}

/* 由文件路径取默显示名（去目录与扩展名！*/
static void name_from_path(const wchar_t* path, wchar_t* out, int cap)
{
    const wchar_t* base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    wcsncpy(out, base, cap - 1);
    out[cap - 1] = 0;
    wchar_t* dot = wcsrchr(out, L'.');
    if (dot && dot != out) *dot = 0;
    if (!out[0]) wcsncpy(out, L"新条目", cap - 1);
}

/* ---------------- 桌面图标多选选择器 ---------------- */
#define PK_LIST_ID 2101
#define PK_ID_ALL  2102
#define PK_ID_SRCH 2103
#define PK_ID_OK   2104
#define PK_ID_CANC 2105
#define PK_MAX     512
#define WM_PK_RESULT (WM_APP + 40)
#define WM_PK_DONE   (WM_APP + 41)

static HWND     g_pk_wnd, g_pk_list, g_pk_srch;
static int      g_pk_done, g_pk_ok, g_pk_cw, g_pk_ch;
static int*     g_pk_sel;
static int      g_pk_n;
static int      g_pk_vis;                       /* 过滤后可见行数 */
static int      g_pk_map[PK_MAX];               /* 列表行 -> 原始下标 */
static wchar_t  g_pk_kw[64];                    /* 搜索关键字（小写化） */
static const wchar_t* g_pk_title = L"从桌面添加图标";
static wchar_t (*g_pk_names)[APP_NAME_CAP];
static HFONT    g_pk_font;
static WNDPROC  g_pk_list_old;

/* 不区分大小写的子串查找 */
static const wchar_t* pk_wcsistr(const wchar_t* hay, const wchar_t* nee)
{
    if (!nee || !nee[0]) return hay;
    for (const wchar_t* p = hay; *p; p++) {
        const wchar_t* a = p;
        const wchar_t* b = nee;
        while (*a && *b) {
            wchar_t ca = (*a >= L'A' && *a <= L'Z') ? (wchar_t)(*a + 32) : *a;
            if (ca != *b) break;
            a++; b++;
        }
        if (!*b) return p;
    }
    return NULL;
}

/* 勾选状态只维护在 g_pk_sel 里，不依赖 ListBox 自身的选择态 */
static int pk_sel_count(void)
{
    int c = 0;
    if (!g_pk_sel) return 0;
    for (int i = 0; i < g_pk_n; i++) if (g_pk_sel[i]) c++;
    return c;
}

static void pk_sync_all_btn(void);
static void pk_rebuild(void);

/* 可见行（过滤后）中已勾选的数量 */
static int pk_vis_sel_count(void)
{
    int c = 0;
    if (!g_pk_sel) return 0;
    for (int i = 0; i < g_pk_vis; i++) {
        int s = g_pk_map[i];
        if (s >= 0 && s < g_pk_n && g_pk_sel[s]) c++;
    }
    return c;
}

static void pk_finish(int ok)
{
    if (g_pk_done) return;
    g_pk_ok = ok ? 1 : 0;
    g_pk_done = 1;
    if (g_pk_wnd) DestroyWindow(g_pk_wnd);
}

/* 同步「全选 / 取消全选」切换按钮的文案 */
static void pk_sync_all_btn(void)
{
    int c = pk_vis_sel_count();
    HWND b = g_pk_wnd ? GetDlgItem(g_pk_wnd, PK_ID_ALL) : NULL;
    if (b) SetWindowTextW(b, (g_pk_vis > 0 && c >= g_pk_vis) ? L"取消全选" : L"全选");
    if (g_pk_list) InvalidateRect(g_pk_list, NULL, FALSE);
}

/* 按当前搜索关键字重建列表，并记录行号到原始下标的映射 */
static void pk_rebuild(void)
{
    if (!g_pk_list) return;
    SendMessageW(g_pk_list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_pk_list, LB_RESETCONTENT, 0, 0);
    g_pk_vis = 0;
    for (int i = 0; i < g_pk_n && g_pk_vis < PK_MAX; i++) {
        if (g_pk_kw[0] && !pk_wcsistr(g_pk_names[i], g_pk_kw)) continue;
        g_pk_map[g_pk_vis] = i;
        SendMessageW(g_pk_list, LB_ADDSTRING, 0, (LPARAM)g_pk_names[i]);
        g_pk_vis++;
    }
    SendMessageW(g_pk_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_pk_list, NULL, TRUE);
    pk_sync_all_btn();
}

/* 列表行自绘：勾选框 + 名称 */
static void pk_draw_row(const DRAWITEMSTRUCT* di)
{
    if (!di) return;
    int row = (int)di->itemID;
    int idx = (row >= 0 && row < g_pk_vis) ? g_pk_map[row] : -1;
    int chosen = (g_pk_sel && idx >= 0 && idx < g_pk_n && g_pk_sel[idx]) ? 1 : 0;
    RECT rc = di->rcItem;

    HBRUSH bg = CreateSolidBrush(chosen ? RGB(0xEE, 0xF4, 0xEC) : RGB(0xFF, 0xFF, 0xFF));
    FillRect(di->hDC, &rc, bg);
    DeleteObject(bg);

    int bs = S(15);
    RECT cb;
    cb.left = rc.left + S(10);
    cb.top = (rc.top + rc.bottom - bs) / 2;
    cb.right = cb.left + bs;
    cb.bottom = cb.top + bs;

    HBRUSH fb = CreateSolidBrush(chosen ? RGB(0x26, 0x7E, 0x05) : RGB(0xFF, 0xFF, 0xFF));
    HPEN bp = CreatePen(PS_SOLID, 1, chosen ? RGB(0x26, 0x7E, 0x05) : RGB(0xA8, 0xA8, 0xA8));
    HGDIOBJ ob = SelectObject(di->hDC, fb);
    HGDIOBJ op = SelectObject(di->hDC, bp);
    Rectangle(di->hDC, cb.left, cb.top, cb.right, cb.bottom);
    SelectObject(di->hDC, ob);
    SelectObject(di->hDC, op);
    DeleteObject(fb);
    DeleteObject(bp);

    if (chosen) {
        HPEN cp = CreatePen(PS_SOLID, S(2), RGB(0xFF, 0xFF, 0xFF));
        HGDIOBJ o2 = SelectObject(di->hDC, cp);
        int x0 = cb.left + S(3), y0 = cb.top + S(8);
        int x1 = cb.left + S(6), y1 = cb.bottom - S(4);
        int x2 = cb.right - S(3), y2 = cb.top + S(4);
        MoveToEx(di->hDC, x0, y0, NULL);
        LineTo(di->hDC, x1, y1);
        LineTo(di->hDC, x2, y2);
        SelectObject(di->hDC, o2);
        DeleteObject(cp);
    }

    wchar_t txt[APP_NAME_CAP];
    txt[0] = 0;
    SendMessageW(di->hwndItem, LB_GETTEXT, (WPARAM)di->itemID, (LPARAM)txt);
    txt[APP_NAME_CAP - 1] = 0;

    RECT tr = rc;
    tr.left = cb.right + S(10);
    tr.right -= S(8);
    SetBkMode(di->hDC, TRANSPARENT);
    SetTextColor(di->hDC, RGB(0x1A, 0x1A, 0x1A));
    HGDIOBJ of = SelectObject(di->hDC, g_pk_font);
    DrawTextW(di->hDC, txt, -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(di->hDC, of);

    if (di->itemState & ODS_FOCUS) {
        RECT f = rc;
        f.left += S(4);
        f.right -= S(4);
        DrawFocusRect(di->hDC, &f);
    }
}

static DWORD g_pk_last_tick;
static int   g_pk_last_idx = -1;

static LRESULT CALLBACK pk_list_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_GETDLGCODE) return DLGC_WANTALLKEYS | DLGC_WANTCHARS;

    if (msg == WM_KEYDOWN) {
   /* Ctrl 组合键一律不参与选择（不再有 Ctrl+A），避免列表被跳选 */
        if (GetKeyState(VK_CONTROL) & 0x8000) return 0;
        if (wp == VK_SPACE) {
            int c = (int)SendMessageW(h, LB_GETCARETINDEX, 0, 0);
            int real = (c >= 0 && c < g_pk_vis) ? g_pk_map[c] : -1;
            if (real >= 0 && real < g_pk_n && g_pk_sel) {
                g_pk_sel[real] = g_pk_sel[real] ? 0 : 1;
                pk_sync_all_btn();
            }
            return 0;
        }
        if (wp == VK_RETURN) {
            PostMessageW(g_pk_wnd, WM_PK_RESULT, 1, 0);
            return 0;
        }
        if (wp == VK_ESCAPE) {
            PostMessageW(g_pk_wnd, WM_PK_RESULT, 0, 0);
            return 0;
        }
    }

    if (msg == WM_LBUTTONDOWN) {
   /* 单击整行 = 切换该行勾选；双击 = 勾上并直接添加 */
        int x = (int)(short)LOWORD(lp), y = (int)(short)HIWORD(lp);
        LRESULT r = SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(x, y));
        int row = (int)LOWORD(r);
        int idx = (row >= 0 && row < g_pk_vis) ? g_pk_map[row] : -1;
        SetFocus(h);
        if (HIWORD(r) == 0 && idx >= 0 && idx < g_pk_n && g_pk_sel) {
            DWORD now = GetTickCount();
            if (idx == g_pk_last_idx && (now - g_pk_last_tick) < 400) {
                g_pk_last_idx = -1;
                g_pk_sel[idx] = 1;
                PostMessageW(g_pk_wnd, WM_PK_RESULT, 1, 0);
                return 0;
            }
            g_pk_last_idx = idx;
            g_pk_last_tick = now;
            g_pk_sel[idx] = g_pk_sel[idx] ? 0 : 1;
            SendMessageW(h, LB_SETCARETINDEX, (WPARAM)idx, 0);
            pk_sync_all_btn();
        }
        return 0;
    }
    if (msg == WM_LBUTTONDBLCLK) return 0;

    return CallWindowProcW(g_pk_list_old, h, msg, wp, lp);
}

static LRESULT CALLBACK pk_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        int pad = S(12);
        int bh = S(28);
        if (!g_pk_font) {
            g_pk_font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        }
        int top = pad + S(24);
        g_pk_srch = CreateWindowExW(0, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL |
                                    WS_BORDER,
                                    pad, top, g_pk_cw - pad * 2, S(26),
                                    h, (HMENU)(INT_PTR)PK_ID_SRCH, NULL, NULL);
        if (g_pk_srch) {
            SendMessageW(g_pk_srch, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索名称…");
            if (g_pk_font) SendMessageW(g_pk_srch, WM_SETFONT, (WPARAM)g_pk_font, TRUE);
        }
        int ltop = top + S(26) + S(8);
        g_pk_list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                    LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY |
                                    LBS_NOINTEGRALHEIGHT,
                                    pad, ltop, g_pk_cw - pad * 2,
                                    g_pk_ch - ltop - pad - bh - S(8),
                                    h, (HMENU)(INT_PTR)PK_LIST_ID, NULL, NULL);
        if (g_pk_font) SendMessageW(g_pk_list, WM_SETFONT, (WPARAM)g_pk_font, TRUE);
        g_pk_list_old = (WNDPROC)SetWindowLongPtrW(g_pk_list, GWLP_WNDPROC, (LONG_PTR)pk_list_proc);
        pk_rebuild();

        int by = g_pk_ch - pad - bh;
        int bw = S(80);
        HWND ball = CreateWindowExW(0, L"BUTTON", L"全选", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                    pad, by, S(96), bh, h, (HMENU)(INT_PTR)PK_ID_ALL, NULL, NULL);
        HWND bok = CreateWindowExW(0, L"BUTTON", L"添加", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                                   BS_DEFPUSHBUTTON, g_pk_cw - pad - bw, by, bw, bh, h,
                                   (HMENU)(INT_PTR)PK_ID_OK, NULL, NULL);
        HWND bcanc = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                     g_pk_cw - pad - bw * 2 - S(8), by, bw, bh, h,
                                     (HMENU)(INT_PTR)PK_ID_CANC, NULL, NULL);
        if (g_pk_font) {
            SendMessageW(ball, WM_SETFONT, (WPARAM)g_pk_font, TRUE);
            SendMessageW(bok, WM_SETFONT, (WPARAM)g_pk_font, TRUE);
            SendMessageW(bcanc, WM_SETFONT, (WPARAM)g_pk_font, TRUE);
        }
        pk_sync_all_btn();
        SetFocus(g_pk_list);
        return 0;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT* ms = (MEASUREITEMSTRUCT*)lp;
        if (ms && ms->CtlID == PK_LIST_ID) {
            ms->itemHeight = S(30);
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lp;
        if (di && di->CtlID == PK_LIST_ID && di->itemID != (UINT)-1) {
            pk_draw_row(di);
            return TRUE;
        }
        break;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLOREDIT: {
        HDC sdc = (HDC)wp;
        SetTextColor(sdc, RGB(0x1A, 0x1A, 0x1A));
        SetBkColor(sdc, RGB(0xFF, 0xFF, 0xFF));
        return (LRESULT)GetStockObject(WHITE_BRUSH);
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH wb = CreateSolidBrush(RGB(0xFF, 0xFF, 0xFF));
        FillRect(dc, &rc, wb);
        DeleteObject(wb);
        if (g_pk_font) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(0x66, 0x66, 0x66));
            HGDIOBJ of = SelectObject(dc, g_pk_font);
            RECT tr;
            tr.left = S(12);
            tr.top = S(10);
            tr.right = rc.right - S(12);
            tr.bottom = S(10) + S(22);
            DrawTextW(dc, L"点行勾选（可多选），再按空格可取消，Enter 添加", -1, &tr,
                      DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            SelectObject(dc, of);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PK_RESULT:
        pk_finish((int)wp);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (id == PK_ID_ALL) {
            int all = (g_pk_vis > 0 && pk_vis_sel_count() >= g_pk_vis);
            if (g_pk_sel) {
                for (int i = 0; i < g_pk_vis; i++) {
                    int s = g_pk_map[i];
                    if (s >= 0 && s < g_pk_n) g_pk_sel[s] = all ? 0 : 1;
                }
            }
            pk_sync_all_btn();
            return 0;
        }
        if (id == PK_ID_SRCH && code == EN_CHANGE) {
            wchar_t buf[64];
            GetWindowTextW(g_pk_srch, buf, 64);
            for (int i = 0; i < 63 && buf[i]; i++)
                if (buf[i] >= L'A' && buf[i] <= L'Z') buf[i] = (wchar_t)(buf[i] + 32);
            wcsncpy(g_pk_kw, buf, 63);
            g_pk_kw[63] = 0;
            pk_rebuild();
            return 0;
        }
        if (id == PK_ID_OK) {
            if (pk_sel_count() < 1) return 0;
            pk_finish(1);
            return 0;
        }
        if (id == PK_ID_CANC) { pk_finish(0); return 0; }
        (void)code;
        (void)g_pk_list;
        break;
    }
    case WM_CLOSE:
        pk_finish(0);
        return 0;
    case WM_DESTROY:
        PostMessageW(h, WM_PK_DONE, 0, 0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* 模态多选：返回 1 已确认（sel 有效），0 取消 */
static int pick_desktop_multi(wchar_t (*names)[APP_NAME_CAP],
                              wchar_t (*paths)[APP_PATH_CAP],
                              int n, int* sel)
{
    static int registered;
    (void)paths;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = pk_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
        wc.lpszClassName = L"EdgeDockPickMul";
        RegisterClassExW(&wc);
        registered = 1;
    }

    g_pk_done = 0;
    g_pk_ok = 0;
    g_pk_sel = sel;
    g_pk_n = n;
    g_pk_names = names;
    g_pk_kw[0] = 0;
    g_pk_vis = 0;

    int cw = S(440);
    int chh = S(520);
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (cw < 360) cw = 380;
    if (cw > sw - S(20)) cw = sw - S(20);
    if (chh > sh - S(80)) chh = sh - S(80);
    if (chh < S(260)) chh = S(260);
    g_pk_cw = cw;
    g_pk_ch = chh;

    RECT rc = { 0, 0, cw, chh };
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&rc, st, FALSE);
    int tw = rc.right - rc.left, th = rc.bottom - rc.top;

    POINT pt;
    GetCursorPos(&pt);
    int x = pt.x - tw / 2, y = pt.y - th / 2;
    if (x + tw > sw) x = sw - tw - 8;
    if (y + th > sh) y = sh - th - 8;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    wchar_t title[160];
    _snwprintf(title, 159, L"%ls（共 %d 个）", g_pk_title ? g_pk_title : L"选择条目", n);
    title[159] = 0;

    g_pk_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"EdgeDockPickMul", title,
                               st, x, y, tw, th, g_hwnd, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_pk_wnd) {
        g_pk_sel = NULL;
        g_pk_names = NULL;
        return 0;
    }

    ShowWindow(g_pk_wnd, SW_SHOW);
    SetForegroundWindow(g_pk_wnd);
    if (g_pk_list) SetFocus(g_pk_list);

    MSG msg;
    while (!g_pk_done) {
        if (GetMessageW(&msg, NULL, 0, 0) <= 0) break;
        if (msg.message == WM_PK_DONE) break;
        if (IsDialogMessageW(g_pk_wnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    MSG peek;
    while (PeekMessageW(&peek, NULL, WM_PK_DONE, WM_PK_DONE, PM_REMOVE)) {}

    if (g_pk_wnd && IsWindow(g_pk_wnd)) DestroyWindow(g_pk_wnd);
    g_pk_wnd = NULL;
    g_pk_list = NULL;
    g_pk_srch = NULL;
    g_pk_sel = NULL;
    g_pk_names = NULL;
    g_pk_n = 0;
    g_pk_vis = 0;
    g_pk_kw[0] = 0;
    return g_pk_ok;
}

/* 选择/ 文件加入面板 */
static void add_app_dialog(void)
{
    wchar_t file[APP_PATH_CAP];
    file[0] = 0;
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"程序或快捷方式\0*.exe;*.lnk;*.url;*.bat;*.cmd;*.msc;*.ps1\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = APP_PATH_CAP;
    ofn.lpstrTitle = L"选择要加入面板的程序或文件";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;

    wchar_t name[APP_NAME_CAP];
    name_from_path(file, name, APP_NAME_CAP);
    container_add(name, file, KIND_APP);
}

#define DESK_MAX 128

/* 扫描一个桌面目录里的快捷方式（按完整路径去重） */
static int scan_desk(const wchar_t* dir, wchar_t (*names)[APP_NAME_CAP],
                     wchar_t (*paths)[APP_PATH_CAP], int n, int cap)
{
    wchar_t pat[MAX_PATH];
    _snwprintf(pat, MAX_PATH - 8, L"%ls\\*.lnk", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return n;
    do {
        if (n >= cap) break;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        wchar_t full[APP_PATH_CAP];
        _snwprintf(full, APP_PATH_CAP - 4, L"%ls\\%ls", dir, fd.cFileName);
        full[APP_PATH_CAP - 1] = 0;
        int dup = 0;
        for (int i = 0; i < n; i++) {
            if (wcscmp(paths[i], full) == 0) { dup = 1; break; }
        }
        if (dup) continue;
        name_from_path(fd.cFileName, names[n], APP_NAME_CAP);
        wcsncpy(paths[n], full, APP_PATH_CAP - 1);
        paths[n][APP_PATH_CAP - 1] = 0;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

/* 从桌面添加图标：多选 + 全选 */
static void add_from_desktop(void)
{
    wchar_t desk[MAX_PATH];
    if (!SHGetSpecialFolderPathW(NULL, desk, CSIDL_DESKTOPDIRECTORY, FALSE)) return;

    static wchar_t names[DESK_MAX][APP_NAME_CAP];
    static wchar_t paths[DESK_MAX][APP_PATH_CAP];
    static int sel[DESK_MAX];

    int n = scan_desk(desk, names, paths, 0, DESK_MAX);
    wchar_t pub[MAX_PATH];
    if (SHGetSpecialFolderPathW(NULL, pub, CSIDL_COMMON_DESKTOPDIRECTORY, FALSE))
        n = scan_desk(pub, names, paths, n, DESK_MAX);

    if (n == 0) {
        MessageBoxW(g_hwnd, L"桌面上没有找到快捷方式", L"EdgeDock",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }

    memset(sel, 0, sizeof(sel));
    if (!pick_desktop_multi(names, paths, n, sel)) return;

    int want = 0, added = 0;
    for (int i = 0; i < n; i++) {
        if (!sel[i]) continue;
        want++;
        if (container_add_raw(names[i], paths[i], KIND_APP)) added++;
    }
    if (added > 0) {
        after_items_changed();
        dbg_log("desktop multi add %d/%d", added, want);
    } else if (want > 0) {
        MessageBoxW(g_hwnd, L"条目数量已达上限，未添加任何条目", L"EdgeDock",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
    }
}

/* ---------------- 系统默认应用：开始菜单 + 系统管理工具 ---------------- */

#define MENU_MAX 400

static int menu_name_exists(wchar_t (*names)[APP_NAME_CAP], int n, const wchar_t* nm)
{
    for (int i = 0; i < n; i++) if (_wcsicmp(names[i], nm) == 0) return 1;
    return 0;
}

static int menu_path_exists(wchar_t (*paths)[APP_PATH_CAP], int n, const wchar_t* p)
{
    for (int i = 0; i < n; i++) if (_wcsicmp(paths[i], p) == 0) return 1;
    return 0;
}

/* 当前添加目标容器里是否已有同名项 */
static int target_has_item(const wchar_t* name)
{
    if (g_in_group && g_group_item) {
        for (int i = 0; i < g_group_item->child_count; i++)
            if (_wcsicmp(g_group_item->children[i].name, name) == 0) return 1;
    } else {
        for (int i = 0; i < g_cfg.app_count; i++)
            if (_wcsicmp(g_cfg.apps[i].name, name) == 0) return 1;
    }
    return 0;
}

/* 开始菜单里帮助页、官网、购买链接这类项不作为应用列出 */
static const wchar_t* k_menu_skip[] = {
    L"help", L"readme", L"homepage", L"website", L"manual", L"buy now", L"purchase",
    L"release notes", L"documentation", L"support online", L"uninstall", L"unins",
    L"帮助", L"说明", L"官网", L"购买", L"卸载", L"许可", L"发行说明"
};

static int menu_skip_name(const wchar_t* nm)
{
    wchar_t low[APP_NAME_CAP];
    int i = 0;
    for (; nm[i] && i < APP_NAME_CAP - 1; i++) {
        wchar_t c = nm[i];
        low[i] = (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    }
    low[i] = 0;
    int cnt = (int)(sizeof(k_menu_skip) / sizeof(k_menu_skip[0]));
    for (int k = 0; k < cnt; k++) {
        if (wcsstr(low, k_menu_skip[k])) return 1;
    }
    return 0;
}

/* 递归扫描开始菜单：收集 .lnk（按名称与完整路径去重，跳过卸载项） */
static int scan_menu_dir(const wchar_t* dir, wchar_t (*names)[APP_NAME_CAP],
                         wchar_t (*paths)[APP_PATH_CAP], int n, int cap, int depth)
{
    if (depth > 8 || n >= cap) return n;

    WIN32_FIND_DATAW fd;
    wchar_t pat[APP_PATH_CAP];

    /* 第一遍：本层的快捷方式 */
    _snwprintf(pat, APP_PATH_CAP - 8, L"%ls\\*.lnk", dir);
    pat[APP_PATH_CAP - 1] = 0;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (n >= cap) break;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            wchar_t nm[APP_NAME_CAP];
            name_from_path(fd.cFileName, nm, APP_NAME_CAP);
            if (!nm[0]) continue;
            if (menu_skip_name(nm)) continue;
            wchar_t full[APP_PATH_CAP];
            _snwprintf(full, APP_PATH_CAP - 4, L"%ls\\%ls", dir, fd.cFileName);
            full[APP_PATH_CAP - 1] = 0;
            if (menu_name_exists(names, n, nm) || menu_path_exists(paths, n, full)) continue;
            wcsncpy(names[n], nm, APP_NAME_CAP - 1);
            names[n][APP_NAME_CAP - 1] = 0;
            wcsncpy(paths[n], full, APP_PATH_CAP - 1);
            paths[n][APP_PATH_CAP - 1] = 0;
            n++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    /* 第二遍：递归子目录 */
    _snwprintf(pat, APP_PATH_CAP - 8, L"%ls\\*", dir);
    pat[APP_PATH_CAP - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (n >= cap) break;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            wchar_t sub[MAX_PATH];
            _snwprintf(sub, MAX_PATH - 4, L"%ls\\%ls", dir, fd.cFileName);
            sub[MAX_PATH - 1] = 0;
            n = scan_menu_dir(sub, names, paths, n, cap, depth + 1);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return n;
}

/* 系统自带管理工具（开始菜单里未必有，按名称去重后补充） */
typedef struct { const wchar_t* name; const wchar_t* exe; } SysTool;

static const SysTool k_sys_tools[] = {
    { L"任务管理器",        L"taskmgr.exe" },
    { L"控制面板",          L"control.exe" },
    { L"命令提示符",        L"cmd.exe" },
    { L"Windows PowerShell", L"powershell.exe" },
    { L"远程桌面连接",      L"mstsc.exe" },
    { L"注册表编辑器",      L"regedit.exe" },
    { L"系统配置",          L"msconfig.exe" },
    { L"系统信息",          L"msinfo32.exe" },
    { L"资源监视器",        L"resmon.exe" },
    { L"DirectX 诊断工具",  L"dxdiag.exe" },
    { L"磁盘清理",          L"cleanmgr.exe" },
    { L"字符映射表",        L"charmap.exe" },
    { L"屏幕键盘",          L"osk.exe" },
    { L"放大镜",            L"magnify.exe" },
    { L"讲述人",            L"narrator.exe" },
    { L"服务",              L"services.msc" },
    { L"设备管理器",        L"devmgmt.msc" },
    { L"磁盘管理",          L"diskmgmt.msc" },
    { L"事件查看器",        L"eventvwr.msc" },
    { L"计算机管理",        L"compmgmt.msc" },
    { L"任务计划程序",      L"taskschd.msc" },
    { L"性能监视器",        L"perfmon.msc" },
    { L"本地组策略编辑器",  L"gpedit.msc" },
    { L"本地安全策略",      L"secpol.msc" },
    { L"程序和功能",        L"appwiz.cpl" },
    { L"电源选项",          L"powercfg.cpl" },
    { L"网络连接",          L"ncpa.cpl" },
    { L"系统属性",          L"sysdm.cpl" },
    { L"计算器",            L"calc.exe" },
    { L"记事本",            L"notepad.exe" },
    { L"画图",              L"mspaint.exe" },
    { L"截图工具",          L"snippingtool.exe" },
    { L"写字板",            L"write.exe" },
    { L"文件资源管理器",    L"explorer.exe" }
};

static int add_sys_tools(wchar_t (*names)[APP_NAME_CAP], wchar_t (*paths)[APP_PATH_CAP],
                         int n, int cap)
{
    wchar_t sysdir[MAX_PATH];
    if (!GetSystemDirectoryW(sysdir, MAX_PATH)) return n;
    int cnt = (int)(sizeof(k_sys_tools) / sizeof(k_sys_tools[0]));
    for (int i = 0; i < cnt && n < cap; i++) {
        wchar_t full[APP_PATH_CAP];
        _snwprintf(full, APP_PATH_CAP - 4, L"%ls\\%ls", sysdir, k_sys_tools[i].exe);
        full[APP_PATH_CAP - 1] = 0;
        DWORD at = GetFileAttributesW(full);
        if (at == INVALID_FILE_ATTRIBUTES || (at & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (menu_name_exists(names, n, k_sys_tools[i].name)) continue;
        if (menu_path_exists(paths, n, full)) continue;
        wcsncpy(names[n], k_sys_tools[i].name, APP_NAME_CAP - 1);
        names[n][APP_NAME_CAP - 1] = 0;
        wcsncpy(paths[n], full, APP_PATH_CAP - 1);
        paths[n][APP_PATH_CAP - 1] = 0;
        n++;
    }
    return n;
}

/* 列表按名称排序，查找更顺手 */
static void menu_sort(wchar_t (*names)[APP_NAME_CAP], wchar_t (*paths)[APP_PATH_CAP], int n)
{
    for (int i = 0; i < n - 1; i++) {
        int k = i;
        for (int j = i + 1; j < n; j++) {
            if (_wcsicmp(names[j], names[k]) < 0) k = j;
        }
        if (k != i) {
            wchar_t tn[APP_NAME_CAP];
            wchar_t tp[APP_PATH_CAP];
            memcpy(tn, names[i], sizeof(tn));
            memcpy(tp, paths[i], sizeof(tp));
            memcpy(names[i], names[k], sizeof(tn));
            memcpy(paths[i], paths[k], sizeof(tp));
            memcpy(names[k], tn, sizeof(tn));
            memcpy(paths[k], tp, sizeof(tp));
        }
    }
}

/* 右键：添加系统默认应用（可单选，可多选） */
static void add_from_system_apps(void)
{
    static wchar_t names[MENU_MAX][APP_NAME_CAP];
    static wchar_t paths[MENU_MAX][APP_PATH_CAP];
    static int sel[MENU_MAX];

    int n = 0;
    wchar_t dir[MAX_PATH];
    if (SHGetSpecialFolderPathW(NULL, dir, CSIDL_PROGRAMS, FALSE))
        n = scan_menu_dir(dir, names, paths, n, MENU_MAX, 0);
    if (SHGetSpecialFolderPathW(NULL, dir, CSIDL_COMMON_PROGRAMS, FALSE))
        n = scan_menu_dir(dir, names, paths, n, MENU_MAX, 0);
    n = add_sys_tools(names, paths, n, MENU_MAX);

    if (n <= 0) {
        MessageBoxW(g_hwnd, L"没有找到可添加的系统应用", L"EdgeDock",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }

    menu_sort(names, paths, n);
    memset(sel, 0, sizeof(sel));

    g_pk_title = L"添加系统默认应用";
    int ok = pick_desktop_multi(names, paths, n, sel);
    g_pk_title = L"从桌面添加图标";
    if (!ok) return;

    int want = 0, added = 0, skip = 0;
    for (int i = 0; i < n; i++) {
        if (!sel[i]) continue;
        want++;
        if (target_has_item(names[i])) { skip++; continue; }
        if (container_add_raw(names[i], paths[i], KIND_APP)) added++;
    }
    if (added > 0) {
        after_items_changed();
        dbg_log("sysmenu add %d/%d skip=%d", added, want, skip);
    }
    int over = want - skip - added;
    if (skip > 0 || over > 0) {
        wchar_t msg[256];
        msg[0] = 0;
        if (added <= 0 && over > 0)
            _snwprintf(msg, 255, L"条目数量已达上限，未添加任何条目");
        else if (added <= 0)
            _snwprintf(msg, 255, L"所选 %d 项都已在面板中，未重复添加", skip);
        else
            _snwprintf(msg, 255, L"已添加 %d 项，%d 项已存在跳过，%d 项超出数量上限", added, skip, over > 0 ? over : 0);
        msg[255] = 0;
        MessageBoxW(g_hwnd, msg, L"EdgeDock", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
    }
}

/* 修改条目图标：从 ico / exe / dll / 图片 取图 */
static void change_icon_dialog(AppItem* it)
{
    if (!it) return;
    static wchar_t file[APP_PATH_CAP];
    file[0] = 0;
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"图标或程序\0*.ico;*.exe;*.dll;*.png;*.bmp;*.jpg;*.jpeg\0"
                      L"图标文件 (*.ico)\0*.ico\0"
                      L"程序与图标库 (*.exe;*.dll)\0*.exe;*.dll\0"
                      L"图片 (*.png;*.bmp;*.jpg)\0*.png;*.bmp;*.jpg\0"
                      L"所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = APP_PATH_CAP;
    ofn.lpstrTitle = L"选择图标来源（ico / exe / dll / 图片）";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;

    wcsncpy(it->icon, file, APP_PATH_CAP - 1);
    it->icon[APP_PATH_CAP - 1] = 0;
    ed_icon_cache_clear();
    save_cfg();
    render();
    blit();
    dbg_log("icon set: %ls", it->icon);
}

/* 恢复为条目自身（程序/文件）的默认图标 */
static void reset_icon(AppItem* it)
{
    if (!it || !it->icon[0]) return;
    it->icon[0] = 0;
    ed_icon_cache_clear();
    save_cfg();
    render();
    blit();
    dbg_log("icon reset");
}

/* 反向：把面板里的条目在面刀lnk 方式 */
static void make_desktop_shortcut(AppItem* it)
{
    if (!it) return;
    wchar_t full[APP_PATH_CAP];
    full[0] = 0;
    if (it->path[0]) resolve_path2(it->path, full, APP_PATH_CAP);
    if (!full[0]) {
        MessageBoxW(g_hwnd, L"这个条目没有可指向的路径（分组或空便签）", L"EdgeDock",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }
    wchar_t desk[MAX_PATH];
    if (!SHGetSpecialFolderPathW(NULL, desk, CSIDL_DESKTOPDIRECTORY, FALSE)) return;

    wchar_t safe[APP_NAME_CAP];
    wcsncpy(safe, it->name[0] ? it->name : L"EdgeDock", APP_NAME_CAP - 1);
    safe[APP_NAME_CAP - 1] = 0;
    for (wchar_t* p = safe; *p; p++)
        if (wcschr(L"\\/:*?\"<>|", *p)) *p = L'_';

    wchar_t lnk[MAX_PATH];
    _snwprintf(lnk, MAX_PATH - 8, L"%ls\\%ls.lnk", desk, safe);

    IShellLinkW* sl = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IShellLinkW, (void**)&sl)) || !sl) {
        MessageBoxW(g_hwnd, L"创建快捷方式失败（COM 未初始化）", L"EdgeDock",
                    MB_OK | MB_ICONWARNING | MB_TOPMOST);
        return;
    }
    sl->lpVtbl->SetPath(sl, full);
    IPersistFile* pf = NULL;
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void**)&pf)) && pf) {
        pf->lpVtbl->Save(pf, lnk, TRUE);
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
    dbg_log("shortcut -> %s", u8(lnk));
}

/* 删除当前容器里的某个条目（写config.json*/
static void delete_item_at(int di)
{
    AppItem* it = disp_item(di);
    if (!it) return;
    wchar_t msg[512];
    _snwprintf(msg, 511, L"确定要从面板删除「%.100s」？\n删除会立即写入 config.json", it->name);
    msg[511] = 0;
    if (MessageBoxW(g_hwnd, msg, L"删除条目", MB_YESNO | MB_ICONWARNING | MB_TOPMOST) != IDYES) return;

    AppItem** slot;
    int* cnt;
    if (g_in_group && g_group_item) {
        slot = &g_group_item->children;
        cnt = &g_group_item->child_count;
    } else {
        slot = &g_cfg.apps;
        cnt = &g_cfg.app_count;
    }
    int n = *cnt;
    AppItem* a = *slot;
    if (it->note) { free(it->note); it->note = NULL; }
    for (int i = di; i < n - 1; i++) a[i] = a[i + 1];
    (*cnt)--;
    if (*cnt <= 0) {
        free(a);
        *slot = NULL;
    }

    int grp = g_in_group ? 1 : 0;
    AppItem* gsave = g_group_item;
    reset_view();
    ed_icon_cache_clear();
    collect_notes();
    if (grp && gsave) enter_group(gsave);
    save_cfg();
    render();
    blit();
    dbg_log("delete item %d left=%d", di, *cnt);
}

/* ---------------- 批量删除 ---------------- */
static void bulk_enter(void)
{
    g_bulk = 1;
    memset(g_bulk_sel, 0, sizeof(g_bulk_sel));
    g_bulk_confirm = 0;
    g_hover = HIT_NONE;
    g_scroll = 0;
    if (g_expanded && !g_animating) place_expanded();
    render();
    blit();
    dbg_log("bulk enter");
}

static void bulk_exit(void)
{
    g_bulk = 0;
    memset(g_bulk_sel, 0, sizeof(g_bulk_sel));
    g_bulk_confirm = 0;
    g_hover = HIT_NONE;
    if (g_expanded && !g_animating) place_expanded();
    render();
    blit();
    dbg_log("bulk exit");
}

static void bulk_apply(void)
{
    int n = disp_count();
    int sel_n = bulk_sel_count();
    g_bulk_confirm = 0;
  /* 了已在工具条上完成，这里直接执行，避免弹出阻式诀*/
    if (sel_n < 1) { render(); blit(); return; }

    AppItem** slot;
    int* cntp;
    if (g_in_group && g_group_item) {
        slot = &g_group_item->children;
        cntp = &g_group_item->child_count;
    } else {
        slot = &g_cfg.apps;
        cntp = &g_cfg.app_count;
    }
  /* 分组内的返回入口已上移到标题栏、不占格，视图索引与容器索引一一对应 */
    AppItem* a = *slot;
    int c = *cntp;
    int w = 0;
    for (int i = 0; i < c; i++) {
        int vi = i;
        int drop = (vi < n && vi < BULK_MAX) ? g_bulk_sel[vi] : 0;
        if (drop) {
            dbg_log("bulk del %s", u8(a[i].name));
            if (a[i].note) { free(a[i].note); a[i].note = NULL; }
        } else {
            if (w != i) a[w] = a[i];
            w++;
        }
    }
    *cntp = w;
    if (w <= 0) {
        free(a);
        *slot = NULL;
    }

    int grp = g_in_group ? 1 : 0;
    AppItem* gsave = g_group_item;
    g_bulk = 0;
    memset(g_bulk_sel, 0, sizeof(g_bulk_sel));
    g_bulk_confirm = 0;
    reset_view();
    ed_icon_cache_clear();
    collect_notes();
    if (grp && gsave) enter_group(gsave);
    save_cfg();
    if (g_expanded && !g_animating) place_expanded();
    render();
    blit();
    dbg_log("bulk deleted %d left=%d", sel_n, *cntp);
}

static void reorder_view(int from, int to)
{
    if (from < 0 || to < 0 || from >= g_view_count || to >= g_view_count) return;
    if (from == to) return;
    AppItem tmp = g_view[from];
    if (from < to) for (int i = from; i < to; i++) g_view[i] = g_view[i + 1];
    else for (int i = from; i > to; i--) g_view[i] = g_view[i - 1];
    g_view[to] = tmp;
    save_cfg();
    dbg_log("reorder %d->%d", from, to);
}

static void on_settings_saved(void)
{
    ed_icon_cache_clear();
    if (g_bg_px) { free(g_bg_px); g_bg_px = NULL; g_bg_w = g_bg_h = 0; }
    if (g_acr_px) { free(g_acr_px); g_acr_px = NULL; g_acr_w = g_acr_h = 0; }
    SetWindowPos(g_hwnd, g_cfg.topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    collect_notes();
    w11_theme_init();
    if (g_expanded) { grab_acrylic(1); place_expanded(); }
    else place_hidden();
    render();
    blit();
    dbg_log("settings applied");
}

/* ---------------- 右键菜单 ---------------- */
static void show_menu(void)
{
    POINT pt;
    GetCursorPos(&pt);
    int lx = 0, ly = 0;
    int inPanel = pt_in_panel(pt, &lx, &ly);
    int hit = inPanel ? hit_test(pt) : HIT_NONE;
    int itemIdx = (hit >= 0 && hit < 1000) ? hit : -1;
    AppItem* mi = (itemIdx >= 0) ? disp_item(itemIdx) : NULL;

    HMENU m = CreatePopupMenu();
    int bulk_item = (g_tab == TAB_APPS && disp_count() > 0);
    if (bulk_item) {
    /* 批量删除放到菜单项，右键随手就能*/
        AppendMenuW(m, MF_STRING, 35, L"多选删除…");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    if (g_in_group) {
        AppendMenuW(m, MF_STRING, 3, L"返回主菜单");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    if (mi) {
        if (mi->kind == KIND_NOTE) AppendMenuW(m, MF_STRING, 12, L"编辑便签…");
        AppendMenuW(m, MF_STRING, 11, L"重命名…");
        AppendMenuW(m, MF_STRING, 36, L"修改图标…");
        if (mi->icon[0]) AppendMenuW(m, MF_STRING, 37, L"恢复默认图标");
        if (mi->path[0]) AppendMenuW(m, MF_STRING, 20, L"打开所在位置");
        if (mi->path[0]) AppendMenuW(m, MF_STRING, 33, L"在桌面创建快捷方式");
        AppendMenuW(m, MF_STRING, 34, L"删除此条目…");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(m, MF_STRING, 30, g_in_group ? L"添加程序/文件到此分组…" : L"添加程序/文件到面板…");
    AppendMenuW(m, MF_STRING, 31, g_in_group ? L"从桌面添加到此分组…" : L"从桌面添加图标…");
    AppendMenuW(m, MF_STRING, 38, g_in_group ? L"添加系统默认应用到此分组…" : L"添加系统默认应用…");
    AppendMenuW(m, MF_STRING, 32, L"新建分组");
    AppendMenuW(m, MF_STRING, 13, L"新建便签");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, 10, L"设置…");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (g_cfg.resize_enabled ? MF_CHECKED : 0), 14, L"拖拽边缘调整尺寸");
    AppendMenuW(m, MF_STRING, 15, wcscmp(g_cfg.dock_position, L"left") == 0 ? L"移动到右侧" : L"移动到左侧");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, 1, L"重新加载配置");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, 2, L"退净EdgeDock");

    SetForegroundWindow(g_hwnd);
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(m);

    if (cmd == 1) {
        wchar_t gname[APP_NAME_CAP] = L"";
        if (g_in_group && g_group_item) {
            wcsncpy(gname, g_group_item->name, APP_NAME_CAP - 1);
            gname[APP_NAME_CAP - 1] = 0;
        }
        config_load(&g_cfg, g_cfg_path);
        w11_theme_init();
        ed_icon_cache_clear();
        if (g_bg_px) { free(g_bg_px); g_bg_px = NULL; g_bg_w = g_bg_h = 0; }
        if (g_acr_px) { free(g_acr_px); g_acr_px = NULL; g_acr_w = g_acr_h = 0; }
        reset_view();
        if (gname[0]) {   /* 重载后按名称找回原分组，不把用户踢回主菜单 */
            for (int i = 0; i < g_cfg.app_count; i++) {
                if (g_cfg.apps[i].kind == KIND_GROUP && wcscmp(g_cfg.apps[i].name, gname) == 0) {
                    enter_group(&g_cfg.apps[i]);
                    break;
                }
            }
        }
        collect_notes();
        dbg_log("reload apps=%d", g_cfg.app_count);
        if (g_expanded) place_expanded();
        else place_hidden();
        render();
        blit();
    } else if (cmd == 2) {
        DestroyWindow(g_hwnd);
    } else if (cmd == 3) {
        leave_group();
        render();
        blit();
    } else if (cmd == 10) {
        settings_open(g_hwnd, &g_cfg, g_cfg_path, on_settings_saved);
    } else if (cmd == 11) {
        rename_item_at(itemIdx);
    } else if (cmd == 12) {
        if (mi) edit_note(mi);
    } else if (cmd == 13) {
        add_note_item();
    } else if (cmd == 30) {
        add_app_dialog();
    } else if (cmd == 31) {
        add_from_desktop();
    } else if (cmd == 38) {
        add_from_system_apps();
    } else if (cmd == 35) {
        bulk_enter();
    } else if (cmd == 32) {
        add_group_item();
    } else if (cmd == 36) {
        change_icon_dialog(mi);
    } else if (cmd == 37) {
        reset_icon(mi);
    } else if (cmd == 33) {
        make_desktop_shortcut(mi);
    } else if (cmd == 34) {
        if (itemIdx >= 0) delete_item_at(itemIdx);
    } else if (cmd == 14) {
        g_cfg.resize_enabled = g_cfg.resize_enabled ? 0 : 1;
        save_cfg();
    } else if (cmd == 15) {
        if (wcscmp(g_cfg.dock_position, L"left") == 0) wcscpy(g_cfg.dock_position, L"right");
        else wcscpy(g_cfg.dock_position, L"left");
        save_cfg();
        if (g_expanded) {
            grab_acrylic(1);
            place_expanded();
        } else {
            place_hidden();
        }
        render();
        blit();
        SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else if (cmd == 20) {
        if (mi && mi->path[0]) {
            wchar_t full[APP_PATH_CAP];
            resolve_path2(mi->path, full, APP_PATH_CAP);
            wchar_t args[APP_PATH_CAP + 32];
            _snwprintf(args, APP_PATH_CAP + 30, L"/select,\"%ls\"", full);
            ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
        }
    }
}

/* ---------------- 全屏遁---------------- */
typedef HRESULT (WINAPI *PFN_SHQueryUserNotificationState)(int*);

static int fullscreen_active(void)
{
    static PFN_SHQueryUserNotificationState pfn = NULL;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        HMODULE h = LoadLibraryW(L"shell32.dll");
        if (h) pfn = (PFN_SHQueryUserNotificationState)GetProcAddress(h, "SHQueryUserNotificationState");
    }
    if (pfn) {
        int st = 0;
        if (SUCCEEDED(pfn(&st))) {
            if (st == 2 || st == 3 || st == 4) return 1;  /* BUSY / D3D全屏 / 演示模式 */
        }
    }
    return 0;
}

static int fg_maxed(void)
{
    HWND fg = GetForegroundWindow();
    if (!fg || fg == g_hwnd) return 0;
    WINDOWPLACEMENT wp;
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(fg, &wp) || wp.showCmd != SW_SHOWMAXIMIZED) return 0;
    HMONITOR m = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (!m || !GetMonitorInfoW(m, &mi)) return 0;
    RECT rc;
    GetWindowRect(fg, &rc);
    if (rc.left <= mi.rcMonitor.left && rc.top <= mi.rcMonitor.top &&
        rc.right >= mi.rcMonitor.right && rc.bottom >= mi.rcMonitor.bottom) return 1;
    return 0;
}

static void max_state_poll(void)
{
  /* 完全隐藏模式：最大化时整藏，恢后回来（PixelPerch 式避让） */
    if (g_cfg.hide_on_max) {
        int maxed = fg_maxed();
        if (maxed && !g_expanded && !g_animating && !g_hidden_by_max) {
            ShowWindow(g_hwnd, SW_HIDE);
            g_hidden_by_max = 1;
            dbg_log("hide for maximized");
        } else if (!maxed && g_hidden_by_max) {
            SetWindowPos(g_hwnd, g_cfg.topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                         0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
            g_hidden_by_max = 0;
            dbg_log("restore from maximized");
        }
        if (g_thin_mode) g_thin_mode = 0;
        return;
    }

    if (!g_cfg.thin_on_max) {
        if (g_thin_mode) { g_thin_mode = 0; if (!g_expanded && !g_animating) { place_hidden(); render(); blit(); } }
        return;
    }
    int maxed = fg_maxed();
    if (maxed != g_thin_mode) {
        g_thin_mode = maxed;
        dbg_log("thin_mode %d", g_thin_mode);
        if (!g_expanded && !g_animating) {
            place_hidden();
            render();
            blit();
        }
    }
}

static void tick_proc(void)
{
    {
        wchar_t flag[MAX_PATH];
        if (GetModuleFileNameW(NULL, flag, MAX_PATH)) {
            wchar_t* ss = wcsrchr(flag, L'\\');
            if (ss) {
                wcscpy(ss + 1, L"dump.flag");
                if (GetFileAttributesW(flag) != INVALID_FILE_ATTRIBUTES) {
                    render();
                    blit();
                }
            }
        }
    }
    /* 收起条不再显示时间，无需按分钟重绘 */
    /* 系统页采样已移到后台线程（GPU 皂PDH 查询会阻塞，同步采样时会卡死点击），
       这里只等 worker 皂WM_APP+SYS_REFRESH 通知重绘，不再在主线程采样　*/
    max_state_poll();
    int fs = fullscreen_active();
    if (fs && !g_hidden_by_fs && !g_expanded && !g_hidden_by_max) {
        ShowWindow(g_hwnd, SW_HIDE);
        g_hidden_by_fs = 1;
        dbg_log("hide for fullscreen");
    } else if (!fs && g_hidden_by_fs && !g_hidden_by_max) {
        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
        g_hidden_by_fs = 0;
        dbg_log("restore from fullscreen");
    }
}

/* ---------------- 鼠标? ---------------- */
static void monitor_fill(HMONITOR hm)
{
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (hm && GetMonitorInfoW(hm, &mi)) {
        g_mon_x = mi.rcMonitor.left;
        g_mon_y = mi.rcMonitor.top;
        g_mon_w = mi.rcMonitor.right - mi.rcMonitor.left;
        g_mon_h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    }
}

/* 依据面板当前落点刷新显示器信不再跟随鼠标，避免位跳） */
static void update_monitor(void)
{
    RECT r;
    r.left = g_x + g_sh;
    r.top = g_y + g_sh;
    r.right = r.left + (g_w > 4 ? g_w : 4);
    r.bottom = r.top + (g_h > 4 ? g_h : 4);
    monitor_fill(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST));
}

/* 时固定落在主显示器边缘，不跟随鼠标所在屏 */
static void update_monitor_boot(void)
{
    POINT z;
    z.x = 0;
    z.y = 0;
    monitor_fill(MonitorFromPoint(z, MONITOR_DEFAULTTOPRIMARY));
}

static void poll_body(void)
{
    POINT pt;
    GetCursorPos(&pt);
    DWORD now = GetTickCount();
    {
        static int cnt = 0;
        if ((cnt++ % 40) == 0)
            dbg_log("poll pt=%ld,%ld exp=%d anim=%d win=%d,%d %dx%d panel=%dx%d",
                    (long)pt.x, (long)pt.y, g_expanded, g_animating,
                    g_x, g_y, g_w, g_h, g_panel_w, g_panel_h);
    }

    SHORT lk = GetAsyncKeyState(VK_LBUTTON);
    int lbtn = (lk & 0x8000) ? 1 : 0;
  /* 0x0001：自上次以来按下边沿，能捕获单击不丢按压 */
    int ltap = (lk & 0x0001) ? 1 : 0;
    int rbtn_now = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 1 : 0;
    static int rbtn_prev = 0;

    int lx = 0, ly = 0;
    int inPanel = pt_in_panel(pt, &lx, &ly);

  /* 便编辑打开时：ESC 收笔，且不因鼠标离开面板而收起面*/
    int note_ed = (g_note_host && g_note_edit_owner && IsWindowVisible(g_note_host));
    int name_ed = (g_nm_host && g_nm_owner && IsWindowVisible(g_nm_host));
    int editing = note_ed || name_ed;
    if (note_ed && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        note_edit_commit();
        render();
        blit();
        editing = 0;
    }

  /* 右键：只在面板已展开且指针落在面板内时响*/
    if (rbtn_now && !rbtn_prev) {
    /* 先把边沿推进，防TrackPopupMenu 模期TIMER 重入导致菜单层层堆叠 */
        rbtn_prev = rbtn_now;
        if (g_expanded && !g_animating && inPanel) {
            dbg_log("rclick exp=%d anim=%d in=%d pt=%ld,%ld win=%d,%d %dx%d",
                    g_expanded, g_animating, inPanel, (long)pt.x, (long)pt.y,
                    g_x, g_y, g_w, g_h);
            show_menu();
            g_lbtn_prev = lbtn;
            return;
        }
    }
    rbtn_prev = rbtn_now;

  /* */
    if (!g_animating && g_expanded) {
        int hv = inPanel ? hit_test(pt) : HIT_NONE;
        if (hv == 5000) hv = HIT_NONE;
        if (hv != g_hover) {
            g_hover = hv;
            render();
            blit();
        }
    }

    /* 左键按下 */
    if (lbtn && !g_lbtn_prev) {
        g_down_pt = pt;
        g_pressed = inPanel ? hit_test(pt) : HIT_NONE;
        /* 编辑态：落在便签浮层上的点击甄EDIT 自己吃掉，主面板不再重复分发，避免反复抢焦点 */
        if (g_note_host && IsWindowVisible(g_note_host)) {
            RECT hr;
            GetWindowRect(g_note_host, &hr);
            if (pt.x >= hr.left && pt.x < hr.right && pt.y >= hr.top && pt.y < hr.bottom)
                g_pressed = -2;
        }
        /* 命名框上的点击也归它自己处理 */
        if (g_nm_host && IsWindowVisible(g_nm_host)) {
            RECT hr;
            GetWindowRect(g_nm_host, &hr);
            if (pt.x >= hr.left && pt.x < hr.right && pt.y >= hr.top && pt.y < hr.bottom)
                g_pressed = -2;
        }
        /* 主面板是 NOACTIVATE，点别处收不到失焦，这里手动提交，行为对齐资源管理器 */
        if (g_pressed != -2 && g_nm_host && g_nm_owner && IsWindowVisible(g_nm_host))
            name_edit_close(1);
        g_drag_active = 0;
        g_resize_active = 0;
        g_zone = 0;
        if (g_pressed == 5000) {
            g_resize_active = 1;
            g_resize_w0 = g_cfg.dock_width;
            g_resize_h0 = g_cfg.dock_height;
        } else if (g_pressed >= 0 && g_pressed < 1000) {
            g_zone = 1;
            g_drag_from = g_pressed;
        }
    }

  /* 拖动*/
    if (lbtn && g_resize_active) {
        int dxs = pt.x - g_down_pt.x;
        int dys = pt.y - g_down_pt.y;
        if (wcscmp(g_cfg.dock_position, L"left") == 0) dxs = -dxs;
        int nw = g_resize_w0 + (int)(dxs / g_dpi + 0.5);
        int nh = g_resize_h0 + (int)(dys / g_dpi + 0.5);
        if (nw < 160) nw = 160;
        if (nw > g_mon_w - S(40)) nw = g_mon_w - S(40);
        if (nh < 220) nh = 220;
        if (nh > g_mon_h - S(40)) nh = g_mon_h - S(40);
        if (nw != g_cfg.dock_width || nh != g_cfg.dock_height) {
            g_cfg.dock_width = nw;
            g_cfg.dock_height = nh;
            place_expanded();
        }
    } else if (lbtn && g_zone == 1) {
        int dxp = abs(pt.x - g_down_pt.x), dyp = abs(pt.y - g_down_pt.y);
        if (!g_drag_active && (dxp > S(6) || dyp > S(6))) {
            g_drag_active = 1;
            g_drag_target = g_drag_from;
        }
        if (g_drag_active) {
            int hv = inPanel ? hit_test(pt) : HIT_NONE;
            int nt = (hv >= 0 && hv < 1000) ? hv : g_drag_target;
            if (nt != g_drag_target) {
                g_drag_target = nt;
                render();
                blit();
            }
        }
    }

  /* 左键 */
    if (!lbtn && g_lbtn_prev) {
        if (g_resize_active) {
            g_resize_active = 0;
            save_cfg();
            dbg_log("resize %dx%d", g_cfg.dock_width, g_cfg.dock_height);
        } else if (g_drag_active) {
            int from = g_drag_from, to = g_drag_target;
            g_drag_active = 0;
            /* 主面板与分组内都允许拖动交换位置 */
            if (from >= 0 && to >= 0 && from != to) reorder_view(from, to);
            render();
            blit();
        } else if (inPanel && g_pressed >= 0) {
            int hit = hit_test(pt);
            dbg_log("click hit=%d pressed=%d", hit, g_pressed);
            if (hit == g_pressed || g_pressed == hit) {
                if (hit >= HIT_TAB_APP && hit < HIT_TAB_APP + TAB_COUNT)
                    switch_tab(hit - HIT_TAB_APP);
                else if (hit == HIT_BTN_SET) {
                    /* 打开设置时面板保持展开：钉佃+ 清收起倒计旁*/
                    g_pinned = 1;
                    g_pin_by_settings = 1;
                    g_hide_deadline = 0;
                    settings_open(g_hwnd, &g_cfg, g_cfg_path, on_settings_saved);
                }
                else if (hit == HIT_BTN_HIDE) do_back();   /* 标题栏 > 改为返回（原收起已去掉） */
                else if (hit == HIT_NOTE_NEW) add_note_item();
                else if (hit == HIT_NOTE_PREV) note_step(-1);
                else if (hit == HIT_NOTE_NEXT) note_step(1);
                else if (hit == HIT_NOTE_DEL) delete_note_now(g_sel_note);
                else if (hit == HIT_NOTE_TITLE) rename_note_title(0);
                else if (hit == HIT_NOTE_BODY) {
          /* 中便时点正文，自动条，避允点了没反 */
                    if (!g_sel_note && g_note_count > 0) { g_sel_note = g_notes[0]; g_body_scroll = 0; }
                    if (g_sel_note) edit_note(g_sel_note);
                    else render(), blit();
                } else if (hit == HIT_SYS_TASKMGR) {
                    ShellExecuteW(NULL, L"open", L"taskmgr.exe", NULL, NULL, SW_SHOWNORMAL);
                } else if (hit == HIT_NONE) {
                    /* 便签页点空白不收起，避免正写着字面板突然缩赁*/
                    if (g_cfg.click_blank_shrink && g_tab != TAB_NOTES) start_shrink();
                } else activate_hit(hit);
            }
        } else if (inPanel && g_note_edit_owner && g_pressed != -2) {
            /* click on blank area inside panel while editing: commit and repaint */
            note_edit_commit();
            render();
            blit();
        } else if (!inPanel && g_expanded) {
            /* 正在编辑便签 / 设置窗口开着时，鼠标离开也不收起 */
            if (editing || settings_alive()) {
                g_hide_deadline = 0;
            } else if (g_cfg.click_blank_shrink) {
                g_pinned = 0;
                start_shrink();
            }
        }
        g_pressed = HIT_NONE;
        g_zone = 0;
    }
    g_lbtn_prev = lbtn;

    if (g_animating) return;

    if (g_expanded) {
        if (g_pin_by_settings && !settings_alive()) { g_pinned = 0; g_pin_by_settings = 0; }
        /* 按住左键（拖动图标排序 / 拖边缘改尺寸）期间绝不允许自动收起，否则拖动会被打断 */
        if (inPanel || g_pinned || editing || settings_alive() || lbtn || g_zone) g_hide_deadline = 0;
        else {
            if (!g_hide_deadline) g_hide_deadline = now + (DWORD)g_cfg.hide_delay_ms;
            else if (now >= g_hide_deadline) { g_hide_deadline = 0; start_shrink(); }
        }
        return;
    }

    /* 收起态：只在收起条自身范围内算命中，屏幕边缘其余位置不再触发 */
    int atEdge, inSpan;
    int pad = S(8);
    if (is_top()) {
        atEdge = (pt.y <= g_mon_y + S(3));
        inSpan = (pt.x >= g_x - pad && pt.x < g_x + g_w + pad);
    } else {
        if (wcscmp(g_cfg.dock_position, L"left") == 0) atEdge = (pt.x <= g_mon_x + S(3));
        else atEdge = (pt.x >= g_mon_x + g_mon_w - S(3));
        inSpan = (pt.y >= g_y - pad && pt.y < g_y + g_h + pad);
    }
    int wake = inPanel || (atEdge && inSpan);

    int click_mode = (wcscmp(g_cfg.wake_mode, L"click") == 0);
    if (!click_mode) {
        if (wake) {
            if (!g_show_deadline) g_show_deadline = now + (DWORD)g_cfg.show_delay_ms;
            else if (now >= g_show_deadline) { g_show_deadline = 0; start_expand(); }
        } else {
            g_show_deadline = 0;
        }
    } else {
        g_show_deadline = 0;
    /* 点击唤醒：点囊或贴边区域即展，并钉住直到点击面板*/
        if (wake && (ltap || (lbtn && !g_lbtn_prev))) {
            g_pinned = 1;
            start_expand();
        }
    }
}

/* 防重入：TrackPopupMenu / 设置等模态循环期门TIMER 仍会被派发，
   重入会让一次点击被当成多次（表现为点一下开一堆浏览器！*/
static void poll_proc(void)
{
    static int in_poll = 0;
    if (in_poll) return;
    in_poll = 1;
    poll_body();
    in_poll = 0;
}
/* ---------------- 窗口过程 ---------------- */
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_LBUTTONDOWN: {
    /* 点击唤醒：无论悬停还击模式，点中收起条都立即展开 */
        if (!g_expanded && !g_animating) {
            g_show_deadline = 0;
            if (wcscmp(g_cfg.wake_mode, L"click") == 0) g_pinned = 1;
            start_expand();
            return 0;
        }
    /* 面板空白处：单击一律放行（不改任何状态），双击才退出（收起） */
        if (g_expanded && !g_animating && !g_bulk && g_tab != TAB_NOTES) {
            POINT pt;
            GetCursorPos(&pt);
            int lx = 0, ly = 0;
            if (pt_in_panel(pt, &lx, &ly) && hit_test(pt) == HIT_NONE) {
                static DWORD blank_t = 0;
                static POINT blank_p;
                DWORD now = GetTickCount();
                int dbl = (blank_t && now - blank_t < 450 &&
                           abs(pt.x - blank_p.x) < S(8) && abs(pt.y - blank_p.y) < S(8));
                blank_t = dbl ? 0 : now;
                blank_p = pt;
                if (dbl) { start_shrink(); return 0; }   /* 双击空白 = 退出面板 */
                break;                                    /* 单击空白：不接管，交给轮询照常处理 */
            }
        }
        break;
    }

    case WM_RBUTTONDOWN:
        if (!g_expanded && !g_animating) {
            g_show_deadline = 0;
            if (wcscmp(g_cfg.wake_mode, L"click") == 0) g_pinned = 1;
            start_expand();
            return 0;
        }
        break;

    case WM_SYS_REFRESH:
        if (g_expanded && !g_animating && g_tab == TAB_SYS) {
            render();
            blit();
        }
        return 0;

    case WM_HOTKEY:
        if ((int)wp == HOTKEY_ID) {
            if (g_expanded || (g_animating && g_anim_dir > 0)) {
                start_shrink();
            } else if (!g_animating) {
                if (g_hidden_by_max) {
                    SetWindowPos(g_hwnd, g_cfg.topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
                    g_hidden_by_max = 0;
                }
                g_pinned = 1;
                start_expand();
                dbg_log("hotkey expand");
            }
        }
        return 0;

    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        note_edit_style();
        SetTextColor(dc, w11_text());
        SetBkColor(dc, g_edit_bg);
        return (LRESULT)g_edit_brush;
    }

    case WM_TIMER:
        if (wp == TIMER_ANIM) anim_tick();
        else if (wp == TIMER_POLL) poll_proc();
        else if (wp == TIMER_TICK) tick_proc();
        return 0;

    case WM_MOUSEWHEEL: {
        POINT pt;
        GetCursorPos(&pt);
        int lx = 0, ly = 0;
        if (!pt_in_panel(pt, &lx, &ly) || !g_expanded || g_animating) return 0;
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int step = (delta > 0) ? -1 : 1;
        Layout L = layout_calc();

        if (g_tab == TAB_APPS) {
            int maxs = apps_scroll_max();
            g_scroll += step * (L.item_h / 2);
            if (g_scroll > maxs) g_scroll = maxs;
            if (g_scroll < 0) g_scroll = 0;
        } else if (g_tab == TAB_NOTES) {
            /* 便签页：滚轮在卡片这个模块内滚动正文 */
            if (!g_note_edit_owner) {
                g_body_scroll += step * S(40);
                if (g_body_scroll < 0) g_body_scroll = 0;
            }
        } else {
            g_note_scroll += step * note_row_h();
            if (g_note_scroll < 0) g_note_scroll = 0;
        }
        render();
        blit();
        return 0;
    }

    case WM_DPICHANGED: {
        double nd = (double)HIWORD(wp) / 96.0;
        if (nd > 0.5 && nd < 5.0 && nd != g_dpi) {
            g_dpi = nd;
            ed_set_dpi(nd);
            sync_shadow();
            ed_icon_cache_clear();
            if (g_bg_px) { free(g_bg_px); g_bg_px = NULL; g_bg_w = g_bg_h = 0; }
            if (g_acr_px) { free(g_acr_px); g_acr_px = NULL; g_acr_w = g_acr_h = 0; }
            update_monitor();
            grab_acrylic(1);
            if (g_expanded) place_expanded();
            else place_hidden();
        }
        return 0;
    }

    case WM_DISPLAYCHANGE:
        update_monitor();
        if (g_expanded) place_expanded();
        else place_hidden();
        return 0;

    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED: {
    /* 系统浅色/深色或强调色变化时刷新 Win11 主题（theme=auto 时才真正跟随） */
        w11_theme_init();
        if (g_note_edit) {
            note_edit_style();
            InvalidateRect(g_note_edit, NULL, TRUE);
        }
        render();
        blit();
        return 0;
    }

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_ANIM);
        KillTimer(hwnd, TIMER_POLL);
        KillTimer(hwnd, TIMER_TICK);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---------------- 入口 ---------------- */
static void enable_dpi_awareness(void)
{
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (!u) u = LoadLibraryW(L"user32.dll");
    if (u) {
        BOOL (WINAPI *pf)(HANDLE) =
            (BOOL (WINAPI *)(HANDLE))GetProcAddress(u, "SetProcessDpiAwarenessContext");
        if (pf && pf((HANDLE)-4)) return;          /* PER_MONITOR_AWARE_V2 */
    }
    {
        HMODULE s = LoadLibraryW(L"shcore.dll");
        if (s) {
            HRESULT (WINAPI *p)(int) =
                (HRESULT (WINAPI *)(int))GetProcAddress(s, "SetProcessDpiAwareness");
            if (p && p(2) == S_OK) return;         /* PROCESS_PER_MONITOR_DPI_AWARE */
        }
    }
    SetProcessDPIAware();
}

static double system_dpi(void)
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
    int d2 = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    if (d2 < 96) d2 = 96;
    return (double)d2 / 96.0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmd, int show)
{
    (void)hPrev; (void)cmd; (void)show;

  /* v1.0：声Per-Monitor V2 DPI 感知
    此前进程明感知，系统会把整个分层窗口位图按缩放率放大
   导致胶囊与文字出现模糊和锯齿；声明后 DIB 直接按物理像素绘制 */
    enable_dpi_awareness();

  /* 日志：启动截*/
    {
        wchar_t p[MAX_PATH];
        if (GetModuleFileNameW(NULL, p, MAX_PATH)) {
            wchar_t* s = wcsrchr(p, L'\\');
            if (s) {
                wcscpy(s + 1, L"dbg.log");
                FILE* f = _wfopen(p, L"w");
                if (f) { fwprintf(f, L"EdgeDock v0.8 start\n"); fclose(f); }
            }
        }
    }

    g_dpi = system_dpi();
    ed_set_dpi(g_dpi);
    g_sh = S(12);

  /* 配置：固定在 exe 同目录 config.json；同目录没有时才沿用旧版 E:\EdgeDock\config.json */
    GetModuleFileNameW(NULL, g_cfg_path, MAX_PATH);
    {
        wchar_t* s = wcsrchr(g_cfg_path, L'\\');
        if (s) wcscpy(s + 1, L"config.json");
    }
    int cfg_existed = (GetFileAttributesW(g_cfg_path) != INVALID_FILE_ATTRIBUTES);
    if (!cfg_existed &&
        GetFileAttributesW(L"E:\\EdgeDock\\config.json") != INVALID_FILE_ATTRIBUTES) {
        wcscpy(g_cfg_path, L"E:\\EdgeDock\\config.json");
        cfg_existed = 1;
    }

    config_defaults(&g_cfg);
    config_load(&g_cfg, g_cfg_path);
    if (!cfg_existed) {
        /* 首次运行/换环境：同目录没有 config.json，立即按默认值生成一份 */
        if (!config_save(&g_cfg, g_cfg_path)) dbg_log("cfg create FAIL %s", u8(g_cfg_path));
    }
    w11_theme_init();
    sync_shadow();
    dbg_log("cfg=%s apps=%d pos=%s size=%dx%d alpha=%.2f acrylic=%d bg=%d shadow=%d theme=%s dark=%d",
            u8(g_cfg_path), g_cfg.app_count, u8(g_cfg.dock_position),
            g_cfg.dock_width, g_cfg.dock_height, g_cfg.alpha,
            g_cfg.acrylic, g_cfg.bg_image[0] ? 1 : 0, g_cfg.shadow,
            u8(w11_theme_name()), g_w11_dark);

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, (LPCWSTR)MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hIconSm = LoadIconW(hInst, (LPCWSTR)MAKEINTRESOURCEW(1));
    if (!wc.hIconSm) wc.hIconSm = LoadIconW(NULL, IDI_APPLICATION);
    wc.lpszClassName = CLS_NAME;
    if (!RegisterClassExW(&wc)) {
        dbg_log("RegisterClass fail %lu", GetLastError());
        return 0;
    }

    update_monitor_boot();

    g_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        CLS_NAME, L"EdgeDock", WS_POPUP, 0, 0, 1, 1, NULL, NULL, hInst, NULL);
    if (!g_hwnd) {
        dbg_log("CreateWindow fail %lu", GetLastError());
        return 0;
    }

    g_memdc = CreateCompatibleDC(NULL);

    reset_view();
    collect_notes();

    g_tab = TAB_APPS;
    g_expanded = 0;
    g_animating = 0;
  /* 先齐当前前台是否最大化，避免开位置/形再跳一*/
    if (g_cfg.thin_on_max && !g_cfg.hide_on_max) g_thin_mode = fg_maxed();
    place_hidden();
    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    render();
    blit();

    if (g_cfg.hotkey_enabled) {
        if (!RegisterHotKey(g_hwnd, HOTKEY_ID, MOD_CONTROL | MOD_ALT, 'D'))
            dbg_log("RegisterHotKey fail %lu", GetLastError());
        else
            dbg_log("hotkey Ctrl+Alt+D on");
    }

    SetTimer(g_hwnd, TIMER_POLL, 30, NULL);
    SetTimer(g_hwnd, TIMER_TICK, 700, NULL);
    sys_worker_start();

    dbg_log("ready mon=%d,%d %dx%d sh=%d", g_mon_x, g_mon_y, g_mon_w, g_mon_h, g_sh);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_cfg.hotkey_enabled) UnregisterHotKey(g_hwnd, HOTKEY_ID);
    dbg_log("exit");
    CoUninitialize();
    return 0;
}

