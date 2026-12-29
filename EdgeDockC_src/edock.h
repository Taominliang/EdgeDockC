/* EdgeDock C 版 —— 公共定义 */
#ifndef EDOCK_H
#define EDOCK_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <stdint.h>

#define MAX_APPS      512
#define APP_NAME_CAP  128
#define APP_PATH_CAP  1024
#define APP_NOTE_CAP  8192
#define MAX_EXTRA     32
#define EXTRA_KEY_CAP 64

/* 条目类型 */
#define KIND_APP    0
#define KIND_GROUP  1
#define KIND_NOTE   2
#define KIND_DIR    3

typedef struct AppItem {
    wchar_t name[APP_NAME_CAP];
    wchar_t path[APP_PATH_CAP];
    wchar_t icon[APP_PATH_CAP];
    int     kind;
    struct AppItem* children;   /* KIND_GROUP 的子项（malloc，进程内不释放） */
    int     child_count;
    wchar_t* note;              /* KIND_NOTE 的内容（malloc） */
    wchar_t note_time[32];
} AppItem;

/* 便签正文规范化：统一 \r\n 换行（EDIT 控件不认单个 \n）并去掉结尾多余空行 */
void note_normalize_text(wchar_t* s, size_t cap);

typedef struct {
    wchar_t  dock_position[16];
    int      hidden_width, show_delay_ms, hide_delay_ms;
    int      dock_width, dock_height, columns, padding, spacing;
    COLORREF bg_color, hidden_color, text_color, hover_color;
    COLORREF pill_time_color;          /* 胶囊时间文字色：0=按底色自动反色 */
    int      text_size, show_text, corner_radius;
    int      icon_size, icon_margin, icon_corner, click_blank_shrink;
    wchar_t  wake_mode[16];
    double   alpha;
    int      topmost, start_hidden;
    wchar_t  bg_image[APP_PATH_CAP];   /* 背景图片路径，空为无 */
    int      acrylic;                  /* 抓屏模糊（假亚克力） */
    int      resize_enabled;           /* 允许拖拽调整尺寸 */
    int      pill_clock;               /* 收起态胶囊显示时钟 */
    int      pill_clock_width;         /* 胶囊时钟宽度（逻辑 px） */
    int      panel_clock;              /* 展开面板顶栏显示时钟 */
    int      shadow;                   /* 面板外侧柔和阴影 */
    int      thin_on_max;              /* 最大化窗口时缩成细线 */
    int      hide_on_max;              /* 最大化窗口时完全隐藏（优先于细线） */
    int      hotkey_enabled;           /* Ctrl+Alt+D 全局热键呼出/收起 */
    int      pill_len;                 /* 收起条长度（逻辑 px） */
    int      pill_pos;                 /* 收起条垂直位置：屏幕高度百分比 0..100 */
    int      theme;                    /* 0=跟随系统 1=浅色 2=深色 3=经典(自定义配色) */
    AppItem* apps;
    int      app_count;

    /* 本程序不认识的配置键，原样保留以便写回时不丢配置 */
    int      extra_count;
    wchar_t  extra_keys[MAX_EXTRA][EXTRA_KEY_CAP];
    wchar_t* extra_raw[MAX_EXTRA];
} Config;

#ifdef __cplusplus
extern "C" {
#endif

void     config_defaults(Config* c);
void     config_load(Config* c, const wchar_t* path);
int      config_save(Config* c, const wchar_t* path);
COLORREF edock_parse_color(const wchar_t* s, COLORREF def);
void     edock_color_to_str(COLORREF c, wchar_t* out, int cap);

/* 开机自启（HKCU Run） */
int      autostart_get(void);
void     autostart_set(int on, const wchar_t* exe_path);

/* 设置面板：保存后回调 on_saved */
void     settings_open(HWND owner, Config* cfg, const wchar_t* cfg_path, void (*on_saved)(void));
int      settings_alive(void);

/* 就地文本编辑：返回 1 保存，0 取消 */
int      inline_edit(HWND owner, const wchar_t* title, wchar_t* buf, int cap,
                     int multiline, int x, int y, int w, int h);

/* 背景图：WIC 解码为预乘 ARGB 原始像素（缩放由调用方完成） */
uint32_t* bg_load_pixels2(const wchar_t* path, int* ow, int* oh);
/* 抓屏并模糊（假亚克力），返回预乘 RGB、alpha=255 的缓冲 */
uint32_t* bg_grab_blur(int x, int y, int w, int h, int radius);

/* ---------------- 绘制原语（draw.c） ---------------- */
void      ed_set_dpi(double dpi);
void      ed_set_clip_top(int y);   /* 内容区顶部裁剪线，0 = 取消 */
int       ed_sc(int v);                 /* DPI 缩放 */
int       ed_text_font_px(int pt);      /* 磅值 -> 像素 */
int       ed_text_width(const wchar_t* s, int fontpx);
void      ed_fill_round(uint32_t* px, int W, int H,
                        double x0, double y0, double x1, double y1,
                        double r, uint32_t color);
/* 只画圆角矩形外侧 width 宽的环（用于外阴影 / 内描边） */
void      ed_stroke_round(uint32_t* px, int W, int H,
                          double x0, double y0, double x1, double y1,
                          double r, double width, uint32_t color, int inside);
void      ed_blend_bitmap(uint32_t* dst, int W, int H,
                          const uint32_t* src, int sw, int sh,
                          int dx, int dy, int radius);
int       ed_draw_text(uint32_t* dst, int W, int H,
                       int cx, int top, int maxw,
                       const wchar_t* s, int fontpx, uint32_t color);
/* 量取文字可见墨迹框（相对 em 框顶部），用于字形真居中 */
int       ed_text_ink(const wchar_t* s, int fontpx, int* ink_top, int* ink_h);
/* 只量不画：折行后的内容总高度 */
int       ed_text_wrap_h(const wchar_t* s, int fontpx, int maxw, int linegap);
/* 自动换行，返回实际绘制高度 */
int       ed_draw_text_wrap(uint32_t* dst, int W, int H,
                            int x, int top, int maxw, int maxh,
                            const wchar_t* s, int fontpx, uint32_t color, int linegap);
uint32_t* ed_resize_premul(const uint32_t* src, int sw, int sh, int dw, int dh);
/* 取图标（带缓存），失败返回 NULL；*w/*h 回填尺寸 */
uint32_t* ed_get_icon(AppItem* app, int want, int* w, int* h);

#ifdef __cplusplus
}
#endif

#endif /* EDOCK_H */
