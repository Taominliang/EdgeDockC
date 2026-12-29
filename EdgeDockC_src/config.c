/* EdgeDock C 版 —— config.json 读取（精简 JSON 解析，只读不写，绝不改动用户原配置） */
#include "edock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

COLORREF edock_parse_color(const wchar_t* s, COLORREF def)
{
    if (!s) return def;
    while (*s == L' ' || *s == L'\t') s++;
    if (*s == L'#') s++;
    unsigned int v = 0; int n = 0;
    while (n < 6) {
        wchar_t ch = *s++;
        int d;
        if (ch >= L'0' && ch <= L'9') d = ch - L'0';
        else if (ch >= L'a' && ch <= L'f') d = ch - L'a' + 10;
        else if (ch >= L'A' && ch <= L'F') d = ch - L'A' + 10;
        else return def;
        v = (v << 4) | (unsigned)d;
        n++;
    }
    return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

void config_defaults(Config* c)
{
    memset(c, 0, sizeof(*c));
    wcscpy(c->dock_position, L"right");
    c->hidden_width = 6;
    c->pill_len = 132;
    c->pill_pos = 50;
    c->show_delay_ms = 150;
    c->hide_delay_ms = 500;
    c->dock_width = 280;
    c->dock_height = 420;
    c->columns = 4;
    c->padding = 10;
    c->spacing = 8;
    c->bg_color = RGB(0x1e, 0x1e, 0x2e);
    c->hidden_color = RGB(0x3a, 0x3a, 0x4a);
    c->pill_time_color = 0;             /* 0 = 自动反色 */
    c->text_color = RGB(0xff, 0xff, 0xff);
    c->hover_color = RGB(0x4a, 0x4a, 0x6a);
    c->text_size = 9;
    c->show_text = 1;
    c->corner_radius = 20;
    c->icon_size = 0;
    c->icon_margin = 10;
    c->icon_corner = 0;
    c->click_blank_shrink = 1;
    c->alpha = 0.75;
    wcscpy(c->wake_mode, L"hover");
    c->topmost = 1;
    c->start_hidden = 1;
    c->bg_image[0] = 0;
    c->acrylic = 0;
    c->resize_enabled = 0;
    c->pill_clock = 1;
    c->pill_clock_width = 54;
    c->panel_clock = 1;
    c->shadow = 0;
    c->theme = 0;
    c->thin_on_max = 1;
    c->hide_on_max = 0;
    c->hotkey_enabled = 1;
    c->extra_count = 0;
    c->app_count = 0;
}

/* ---------- 极简 JSON 游标 ---------- */
typedef struct { const wchar_t* p; } JP;

static void js_ws(JP* j)
{
    while (*j->p == L' ' || *j->p == L'\t' || *j->p == L'\r' || *j->p == L'\n') j->p++;
}

static int js_skip_value(JP* j);

static int js_skip_string(JP* j)
{
    if (*j->p != L'"') return 0;
    j->p++;
    while (*j->p) {
        if (*j->p == L'\\') { j->p++; if (*j->p) j->p++; continue; }
        if (*j->p == L'"') { j->p++; return 1; }
        j->p++;
    }
    return 0;
}

static int js_skip_value(JP* j)
{
    js_ws(j);
    wchar_t ch = *j->p;
    if (ch == L'"') return js_skip_string(j);
    if (ch == L'{' || ch == L'[') {
        wchar_t open = ch, close = (ch == L'{') ? L'}' : L']';
        int depth = 0;
        while (*j->p) {
            if (*j->p == L'"') { if (!js_skip_string(j)) return 0; continue; }
            if (*j->p == open) depth++;
            else if (*j->p == close) {
                depth--;
                j->p++;
                if (depth == 0) return 1;
                continue;
            }
            j->p++;
        }
        return 0;
    }
    /* number / true / false / null */
    while (*j->p && *j->p != L',' && *j->p != L'}' && *j->p != L']' &&
           *j->p != L' ' && *j->p != L'\n' && *j->p != L'\r' && *j->p != L'\t') j->p++;
    return 1;
}

static int js_read_string(JP* j, wchar_t* out, int cap)
{
    js_ws(j);
    if (*j->p != L'"') return 0;
    j->p++;
    int n = 0;
    while (*j->p && *j->p != L'"') {
        wchar_t ch = *j->p++;
        if (ch == L'\\') {
            wchar_t e = *j->p++;
            switch (e) {
            case L'n': ch = L'\n'; break;
            case L't': ch = L'\t'; break;
            case L'r': ch = L'\r'; break;
            case L'b': ch = L'\b'; break;
            case L'f': ch = L'\f'; break;
            case L'u': {
                wchar_t hex[5] = {0};
                int k;
                for (k = 0; k < 4 && *j->p; k++) hex[k] = *j->p++;
                ch = (wchar_t)wcstoul(hex, NULL, 16);
                break;
            }
            case L'"': ch = L'"'; break;
            case L'\\': ch = L'\\'; break;
            case L'/': ch = L'/'; break;
            default: ch = e; break;
            }
        }
        if (n < cap - 1) out[n++] = ch;
    }
    if (*j->p == L'"') j->p++;
    if (cap > 0) out[n] = 0;
    return 1;
}

static int js_read_number(JP* j, double* out)
{
    js_ws(j);
    wchar_t* end = NULL;
    double v = wcstod(j->p, &end);
    if (end == j->p) return 0;
    j->p = end;
    *out = v;
    return 1;
}

static int js_read_bool(JP* j, int* out)
{
    js_ws(j);
    if (wcsncmp(j->p, L"true", 4) == 0) { j->p += 4; *out = 1; return 1; }
    if (wcsncmp(j->p, L"false", 5) == 0) { j->p += 5; *out = 0; return 1; }
    return 0;
}

/* 读取一个字符串值（若类型不符则跳过） */
static void js_member_string(JP* j, wchar_t* out, int cap)
{
    wchar_t tmp[APP_PATH_CAP];
    js_ws(j);
    if (*j->p == L'"') { js_read_string(j, tmp, APP_PATH_CAP); wcsncpy(out, tmp, cap - 1); out[cap - 1] = 0; }
    else js_skip_value(j);
}

static int js_member_int(JP* j)
{
    double d = 0;
    js_ws(j);
    if (*j->p == L'"') { wchar_t tmp[64]; js_read_string(j, tmp, 64); return _wtoi(tmp); }
    if (js_read_number(j, &d)) return (int)d;
    js_skip_value(j);
    return 0;
}

static int js_member_bool(JP* j)
{
    int b = 0;
    js_ws(j);
    if (*j->p == L'"') { wchar_t tmp[64]; js_read_string(j, tmp, 64); return (_wcsicmp(tmp, L"true") == 0); }
    if (!js_read_bool(j, &b)) { js_skip_value(j); return 0; }
    return b;
}

static double js_member_double(JP* j)
{
    double d = 0;
    js_ws(j);
    if (*j->p == L'"') { wchar_t tmp[64]; js_read_string(j, tmp, 64); return wcstod(tmp, NULL); }
    if (!js_read_number(j, &d)) js_skip_value(j);
    return d;
}

static COLORREF js_member_color(JP* j, COLORREF def)
{
    wchar_t tmp[64];
    js_ws(j);
    if (*j->p != L'"') { js_skip_value(j); return def; }
    js_read_string(j, tmp, 64);
    return edock_parse_color(tmp, def);
}

/* 便签正文规范化：
   1) 单个 \n / \r 统一成 \r\n —— 查看态自绘把 \n 当换行，而多行 EDIT 控件只认 \r\n，
      不统一就会"查看有分段、点开编辑全挤成一片"，看着像是字体/排版变了；
   2) 去掉结尾多余空行与行尾空白 —— 以前便签末尾留一串空行，查看态下半屏是空白，
      点空白处进编辑就成了"点哪儿哪儿空白"。 */
void note_normalize_text(wchar_t* s, size_t cap)
{
    if (!s || !s[0] || cap < 4) return;
    size_t n = wcslen(s);
    if (n > cap / 2 - 2) n = cap / 2 - 2;
    wchar_t* t = (wchar_t*)malloc(sizeof(wchar_t) * (n * 2 + 2));
    if (!t) return;
    size_t i = 0, o = 0;
    while (i < n) {
        wchar_t ch = s[i];
        if (ch == L'\r' || ch == L'\n') {
            t[o++] = L'\r';
            t[o++] = L'\n';
            if (ch == L'\r' && i + 1 < n && s[i + 1] == L'\n') i++;
            i++;
        } else {
            t[o++] = ch;
            i++;
        }
    }
    while (o > 0) {
        wchar_t ch = t[o - 1];
        if (ch == L'\r' || ch == L'\n' || ch == L' ' || ch == L'\t') o--;
        else break;
    }
    t[o] = 0;
    if (o + 1 <= cap) memcpy(s, t, sizeof(wchar_t) * (o + 1));
    free(t);
}

/* 解析 apps / items 数组（支持 group 嵌套、note 文本、dir 目录） */
static AppItem* parse_items(JP* j, int* out_count)
{
    *out_count = 0;
    js_ws(j);
    if (*j->p != L'[') { js_skip_value(j); return NULL; }

    j->p++;
    AppItem* arr = NULL;
    int cap = 0, cnt = 0;

    for (;;) {
        js_ws(j);
        if (*j->p == 0) break;
        if (*j->p == L']') { j->p++; break; }
        if (*j->p == L',') { j->p++; continue; }
        if (*j->p != L'{') { js_skip_value(j); continue; }

        if (cnt >= cap) {
            int nc = cap ? cap * 2 : 16;
            AppItem* na = (AppItem*)realloc(arr, sizeof(AppItem) * (size_t)nc);
            if (!na) { js_skip_value(j); continue; }
            memset(na + cap, 0, sizeof(AppItem) * (size_t)(nc - cap));
            arr = na;
            cap = nc;
        }
        AppItem* it = &arr[cnt];
        memset(it, 0, sizeof(*it));

        j->p++; /* 跳过 '{' */
        for (;;) {
            js_ws(j);
            if (*j->p == L'}') { j->p++; break; }
            if (*j->p == L',') { j->p++; continue; }
            if (*j->p == 0) break;

            wchar_t key[128];
            if (!js_read_string(j, key, 128)) { js_skip_value(j); continue; }
            js_ws(j);
            if (*j->p == L':') j->p++;

            if (wcscmp(key, L"name") == 0) {
                js_member_string(j, it->name, APP_NAME_CAP);
            } else if (wcscmp(key, L"path") == 0) {
                js_member_string(j, it->path, APP_PATH_CAP);
            } else if (wcscmp(key, L"icon") == 0) {
                js_member_string(j, it->icon, APP_PATH_CAP);
            } else if (wcscmp(key, L"type") == 0) {
                wchar_t t[32];
                t[0] = 0;
                js_member_string(j, t, 32);
                if (wcscmp(t, L"group") == 0) it->kind = KIND_GROUP;
                else if (wcscmp(t, L"note") == 0) it->kind = KIND_NOTE;
                else if (wcscmp(t, L"dir") == 0) it->kind = KIND_DIR;
                else it->kind = KIND_APP;
            } else if (wcscmp(key, L"items") == 0) {
                int n = 0;
                AppItem* kids = parse_items(j, &n);
                it->children = kids;
                it->child_count = n;
                if (it->kind == KIND_APP && n > 0) it->kind = KIND_GROUP;
            } else if (wcscmp(key, L"text") == 0) {
                js_ws(j);
                if (*j->p == L'"') {
                    wchar_t* big = (wchar_t*)malloc(sizeof(wchar_t) * APP_NOTE_CAP);
                    if (big) {
                        big[0] = 0;
                        js_read_string(j, big, APP_NOTE_CAP);
                        note_normalize_text(big, APP_NOTE_CAP);
                        it->note = big;
                    } else {
                        js_skip_value(j);
                    }
                } else {
                    js_skip_value(j);
                }
            } else if (wcscmp(key, L"time") == 0) {
                js_member_string(j, it->note_time, 32);
            } else {
                js_skip_value(j);
            }
        }

        if (it->name[0]) cnt++;
    }

    *out_count = cnt;
    return arr;
}

void config_load(Config* c, const wchar_t* path)
{
    config_defaults(c);

    FILE* f = _wfopen(path, L"rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 8 * 1024 * 1024) { fclose(f); return; }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = 0;

    /* UTF-8（可能带 BOM）→ 宽字符 */
    const char* src = buf;
    if ((unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) src += 3;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, src, -1, NULL, 0);
    if (wlen <= 0) { free(buf); return; }
    wchar_t* wbuf = (wchar_t*)malloc(sizeof(wchar_t) * (size_t)wlen);
    if (!wbuf) { free(buf); return; }
    MultiByteToWideChar(CP_UTF8, 0, src, -1, wbuf, wlen);
    free(buf);

    JP j = { wbuf };
    js_ws(&j);
    if (*j.p != L'{') { free(wbuf); return; }
    j.p++;
    for (;;) {
        js_ws(&j);
        if (*j.p == 0 || *j.p == L'}') break;
        if (*j.p == L',') { j.p++; continue; }
        wchar_t key[128];
        if (!js_read_string(&j, key, 128)) break;
        js_ws(&j);
        if (*j.p == L':') j.p++;

        if (wcscmp(key, L"dock_position") == 0) {
            wchar_t tmp[16];
            js_member_string(&j, tmp, 16);
            if (tmp[0]) wcscpy(c->dock_position, tmp);
        }
        else if (wcscmp(key, L"wake_mode") == 0) {
            wchar_t tmp[16];
            js_member_string(&j, tmp, 16);
            if (tmp[0]) wcscpy(c->wake_mode, tmp);
        }
        else if (wcscmp(key, L"hidden_width") == 0) c->hidden_width = js_member_int(&j);
        else if (wcscmp(key, L"pill_len") == 0) c->pill_len = js_member_int(&j);
        else if (wcscmp(key, L"pill_pos") == 0) c->pill_pos = js_member_int(&j);
        else if (wcscmp(key, L"show_delay_ms") == 0) c->show_delay_ms = js_member_int(&j);
        else if (wcscmp(key, L"hide_delay_ms") == 0) c->hide_delay_ms = js_member_int(&j);
        else if (wcscmp(key, L"dock_width") == 0) c->dock_width = js_member_int(&j);
        else if (wcscmp(key, L"dock_height") == 0) c->dock_height = js_member_int(&j);
        else if (wcscmp(key, L"columns") == 0) c->columns = js_member_int(&j);
        else if (wcscmp(key, L"padding") == 0) c->padding = js_member_int(&j);
        else if (wcscmp(key, L"spacing") == 0) c->spacing = js_member_int(&j);
        else if (wcscmp(key, L"bg_color") == 0) c->bg_color = js_member_color(&j, c->bg_color);
        else if (wcscmp(key, L"hidden_color") == 0) c->hidden_color = js_member_color(&j, c->hidden_color);
        else if (wcscmp(key, L"pill_time_color") == 0) c->pill_time_color = js_member_color(&j, c->pill_time_color);
        else if (wcscmp(key, L"text_color") == 0) c->text_color = js_member_color(&j, c->text_color);
        else if (wcscmp(key, L"hover_color") == 0) c->hover_color = js_member_color(&j, c->hover_color);
        else if (wcscmp(key, L"text_size") == 0) c->text_size = js_member_int(&j);
        else if (wcscmp(key, L"show_text") == 0) c->show_text = js_member_bool(&j);
        else if (wcscmp(key, L"corner_radius") == 0) c->corner_radius = js_member_int(&j);
        else if (wcscmp(key, L"icon_size") == 0) c->icon_size = js_member_int(&j);
        else if (wcscmp(key, L"icon_margin") == 0) c->icon_margin = js_member_int(&j);
        else if (wcscmp(key, L"icon_corner") == 0) c->icon_corner = js_member_bool(&j);
        else if (wcscmp(key, L"click_blank_shrink") == 0) c->click_blank_shrink = js_member_bool(&j);
        else if (wcscmp(key, L"alpha") == 0) c->alpha = js_member_double(&j);
        else if (wcscmp(key, L"topmost") == 0) c->topmost = js_member_bool(&j);
        else if (wcscmp(key, L"start_hidden") == 0) c->start_hidden = js_member_bool(&j);
        else if (wcscmp(key, L"bg_image") == 0) {
            wchar_t tmp[APP_PATH_CAP];
            tmp[0] = 0;
            js_member_string(&j, tmp, APP_PATH_CAP);
            wcscpy(c->bg_image, tmp);
        }
        else if (wcscmp(key, L"acrylic") == 0) c->acrylic = js_member_bool(&j);
        else if (wcscmp(key, L"resize_enabled") == 0) c->resize_enabled = js_member_bool(&j);
    else if (wcscmp(key, L"pill_clock") == 0) c->pill_clock = js_member_bool(&j);
    else if (wcscmp(key, L"pill_clock_width") == 0) c->pill_clock_width = js_member_int(&j);
    else if (wcscmp(key, L"panel_clock") == 0) c->panel_clock = js_member_bool(&j);
    else if (wcscmp(key, L"shadow") == 0) c->shadow = js_member_bool(&j);
    else if (wcscmp(key, L"thin_on_max") == 0) c->thin_on_max = js_member_bool(&j);
    else if (wcscmp(key, L"hide_on_max") == 0) c->hide_on_max = js_member_bool(&j);
    else if (wcscmp(key, L"hotkey_enabled") == 0) c->hotkey_enabled = js_member_bool(&j);
        else if (wcscmp(key, L"theme") == 0) {
            wchar_t tmp[16];
            tmp[0] = 0;
            js_member_string(&j, tmp, 16);
            if (wcscmp(tmp, L"light") == 0) c->theme = 1;
            else if (wcscmp(tmp, L"dark") == 0) c->theme = 2;
            else if (wcscmp(tmp, L"classic") == 0) c->theme = 3;
            else c->theme = 0;
        }
        else if (wcscmp(key, L"apps") == 0) {
            int n = 0;
            AppItem* arr = parse_items(&j, &n);
            c->apps = arr;
            c->app_count = n;
        }
        else {
            /* 不认识：原文保留，写回时原样输出 */
            js_ws(&j);
            const wchar_t* vs = j.p;
            js_skip_value(&j);
            const wchar_t* ve = j.p;
            if (c->extra_count < MAX_EXTRA && ve > vs) {
                int k = c->extra_count;
                wcsncpy(c->extra_keys[k], key, EXTRA_KEY_CAP - 1);
                c->extra_keys[k][EXTRA_KEY_CAP - 1] = 0;
                size_t len = (size_t)(ve - vs);
                wchar_t* raw = (wchar_t*)malloc(sizeof(wchar_t) * (len + 1));
                if (raw) {
                    memcpy(raw, vs, sizeof(wchar_t) * len);
                    raw[len] = 0;
                    c->extra_raw[k] = raw;
                    c->extra_count++;
                }
            }
        }
    }
    free(wbuf);

    /* 参数清洗 */
    if (c->columns < 1) c->columns = 1;
    if (c->columns > 12) c->columns = 12;
    if (c->alpha < 0.1) c->alpha = 0.1;
    if (c->alpha > 1.0) c->alpha = 1.0;
    if (c->hidden_width < 1) c->hidden_width = 1;
    if (c->pill_len < 40) c->pill_len = 40;
    if (c->pill_len > 800) c->pill_len = 800;
    if (c->pill_pos < 0) c->pill_pos = 0;
    if (c->pill_pos > 100) c->pill_pos = 100;
    if (c->dock_width < 100) c->dock_width = 100;
    if (c->dock_height < 100) c->dock_height = 100;
}

/* ================= 写回 ================= */
void edock_color_to_str(COLORREF c, wchar_t* out, int cap)
{
    _snwprintf(out, cap - 1, L"#%02x%02x%02x",
               GetRValue(c), GetGValue(c), GetBValue(c));
    out[cap - 1] = 0;
}

typedef struct { wchar_t* p; size_t len, cap; } WB;

static int wb_grow(WB* b, size_t need)
{
    if (b->len + need + 2 <= b->cap) return 1;
    size_t nc = b->cap ? b->cap * 2 : 4096;
    while (nc < b->len + need + 2) nc *= 2;
    wchar_t* np = (wchar_t*)realloc(b->p, sizeof(wchar_t) * nc);
    if (!np) return 0;
    b->p = np;
    b->cap = nc;
    return 1;
}

static void wb_add(WB* b, const wchar_t* s)
{
    size_t n = wcslen(s);
    if (!wb_grow(b, n)) return;
    memcpy(b->p + b->len, s, sizeof(wchar_t) * n);
    b->len += n;
    b->p[b->len] = 0;
}

static void wb_addch(WB* b, wchar_t ch)
{
    if (!wb_grow(b, 1)) return;
    b->p[b->len++] = ch;
    b->p[b->len] = 0;
}

static void wb_indent(WB* b, int n)
{
    for (int i = 0; i < n; i++) wb_addch(b, L' ');
}

/* JSON 字符串（转义 " \ 与控制字符） */
static void wb_json_str(WB* b, const wchar_t* s)
{
    wb_addch(b, L'"');
    for (const wchar_t* q = s; *q; q++) {
        wchar_t ch = *q;
        if (ch == L'"') wb_add(b, L"\\\"");
        else if (ch == L'\\') wb_add(b, L"\\\\");
        else if (ch == L'\n') wb_add(b, L"\\n");
        else if (ch == L'\r') wb_add(b, L"\\r");
        else if (ch == L'\t') wb_add(b, L"\\t");
        else if (ch < 0x20) {
            wchar_t tmp[8];
            _snwprintf(tmp, 7, L"\\u%04x", (unsigned)ch);
            wb_add(b, tmp);
        } else wb_addch(b, ch);
    }
    wb_addch(b, L'"');
}

static void wb_json_int(WB* b, int v)
{
    wchar_t tmp[32];
    _snwprintf(tmp, 31, L"%d", v);
    wb_add(b, tmp);
}

static void wb_json_double(WB* b, double v)
{
    wchar_t tmp[32];
    _snwprintf(tmp, 31, L"%.3f", v);
    /* 去掉多余 0 */
    wchar_t* dot = wcschr(tmp, L'.');
    if (dot) {
        wchar_t* e = tmp + wcslen(tmp) - 1;
        while (e > dot && *e == L'0') *e-- = 0;
        if (e == dot) *e = 0;
    }
    wb_add(b, tmp);
}

static void wb_color(WB* b, COLORREF c)
{
    wchar_t tmp[16];
    edock_color_to_str(c, tmp, 16);
    wb_json_str(b, tmp);
}

/* 输出 items 数组 */
static void out_items(WB* b, AppItem* arr, int n, int lv, int* first)
{
    int ind = lv * 2;
    wb_indent(b, ind);
    wb_add(b, L"[\n");
    for (int i = 0; i < n; i++) {
        AppItem* it = &arr[i];
        int i2 = ind + 2;
        wb_indent(b, i2);
        wb_add(b, L"{\n");
        wb_indent(b, i2 + 2);
        wb_add(b, L"\"name\": ");
        wb_json_str(b, it->name);
        if (it->icon[0]) {
            wb_add(b, L",\n");
            wb_indent(b, i2 + 2);
            wb_add(b, L"\"icon\": ");
            wb_json_str(b, it->icon);
        }
        if (it->kind == KIND_GROUP) {
            wb_add(b, L",\n");
            wb_indent(b, i2 + 2);
            wb_add(b, L"\"type\": \"group\",\n");
            wb_indent(b, i2 + 2);
            wb_add(b, L"\"items\": ");
            int f = 0;
            out_items(b, it->children, it->child_count, lv + 1, &f);
            wb_add(b, L"\n");
        } else if (it->kind == KIND_NOTE) {
            wb_add(b, L",\n");
            wb_indent(b, i2 + 2);
            wb_add(b, L"\"type\": \"note\",\n");
            wb_indent(b, i2 + 2);
            wb_add(b, L"\"text\": ");
            wb_json_str(b, it->note ? it->note : L"");
            if (it->note_time[0]) {
                wb_add(b, L",\n");
                wb_indent(b, i2 + 2);
                wb_add(b, L"\"time\": ");
                wb_json_str(b, it->note_time);
            }
            wb_add(b, L"\n");
        } else {
            if (it->path[0]) {
                wb_add(b, L",\n");
                wb_indent(b, i2 + 2);
                wb_add(b, L"\"path\": ");
                wb_json_str(b, it->path);
            }
            if (it->kind == KIND_DIR) {
                wb_add(b, L",\n");
                wb_indent(b, i2 + 2);
                wb_add(b, L"\"type\": \"dir\"");
            }
            wb_add(b, L"\n");
        }
        wb_indent(b, i2);
        wb_add(b, (i == n - 1) ? L"}\n" : L"},\n");
    }
    wb_indent(b, ind);
    wb_addch(b, L']');
    if (first) *first = 0;
}

static int is_known_key(const wchar_t* k)
{
    static const wchar_t* known[] = {
        L"dock_position", L"wake_mode", L"hidden_width", L"show_delay_ms",
        L"hide_delay_ms", L"dock_width", L"dock_height", L"columns",
        L"padding", L"spacing", L"bg_color", L"hidden_color", L"text_color",
        L"hover_color", L"text_size", L"show_text", L"corner_radius",
        L"icon_size", L"icon_margin", L"icon_corner", L"click_blank_shrink",
        L"alpha", L"topmost", L"start_hidden", L"bg_image", L"acrylic",
        L"resize_enabled", L"pill_clock", L"pill_clock_width", L"thin_on_max",
        L"hide_on_max", L"hotkey_enabled", L"panel_clock", L"shadow",
        L"theme", L"pill_len", L"pill_pos", L"pill_time_color",
        L"apps", NULL
    };
    for (int i = 0; known[i]; i++)
        if (wcscmp(known[i], k) == 0) return 1;
    return 0;
}

#define KV_STR(wk, field) do { \
        wb_indent(&b, 2); wb_add(&b, L"\"" wk L"\": "); wb_json_str(&b, field); \
        wb_add(&b, L",\n"); } while (0)
#define KV_INT(wk, val) do { \
        wb_indent(&b, 2); wb_add(&b, L"\"" wk L"\": "); wb_json_int(&b, val); \
        wb_add(&b, L",\n"); } while (0)
#define KV_BOOL(wk, val) do { \
        wb_indent(&b, 2); wb_add(&b, L"\"" wk L"\": "); wb_add(&b, (val) ? L"true" : L"false"); \
        wb_add(&b, L",\n"); } while (0)
#define KV_COLOR(wk, val) do { \
        wb_indent(&b, 2); wb_add(&b, L"\"" wk L"\": "); wb_color(&b, val); \
        wb_add(&b, L",\n"); } while (0)

/* 确保配置文件所在目录存在（逐级创建，换环境首次运行时自动建目录） */
static void ensure_parent_dir(const wchar_t* path)
{
    wchar_t buf[MAX_PATH * 2];
    wcsncpy(buf, path, MAX_PATH * 2 - 1);
    buf[MAX_PATH * 2 - 1] = 0;
    wchar_t* s = wcsrchr(buf, L'\\');
    if (!s) return;
    *s = 0;
    if (!buf[0]) return;
    if (GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) return;
    wchar_t* p = buf;
    if (p[0] && p[1] == L':') p += 2;      /* 跳过盘符 */
    for (; *p; p++) {
        if (*p == L'\\') { *p = 0; CreateDirectoryW(buf, NULL); *p = L'\\'; }
    }
    CreateDirectoryW(buf, NULL);
}

int config_save(Config* c, const wchar_t* path)
{
    WB b;
    memset(&b, 0, sizeof(b));
    if (!wb_grow(&b, 8192)) return 0;

    wb_add(&b, L"{\n");
    KV_STR("dock_position", c->dock_position);
    KV_STR("wake_mode", c->wake_mode);
    KV_INT("hidden_width", c->hidden_width);
    KV_INT("pill_len", c->pill_len);
    KV_INT("pill_pos", c->pill_pos);
    KV_INT("show_delay_ms", c->show_delay_ms);
    KV_INT("hide_delay_ms", c->hide_delay_ms);
    KV_INT("dock_width", c->dock_width);
    KV_INT("dock_height", c->dock_height);
    KV_INT("columns", c->columns);
    KV_INT("padding", c->padding);
    KV_INT("spacing", c->spacing);
    KV_COLOR("bg_color", c->bg_color);
    KV_COLOR("hidden_color", c->hidden_color);
    KV_COLOR("pill_time_color", c->pill_time_color);
    KV_COLOR("text_color", c->text_color);
    KV_COLOR("hover_color", c->hover_color);
    KV_INT("text_size", c->text_size);
    KV_BOOL("show_text", c->show_text);
    KV_INT("corner_radius", c->corner_radius);
    KV_INT("icon_size", c->icon_size);
    KV_INT("icon_margin", c->icon_margin);
    KV_BOOL("icon_corner", c->icon_corner);
    KV_BOOL("click_blank_shrink", c->click_blank_shrink);
    wb_indent(&b, 2); wb_add(&b, L"\"alpha\": "); wb_json_double(&b, c->alpha); wb_add(&b, L",\n");
    KV_BOOL("topmost", c->topmost);
    KV_BOOL("start_hidden", c->start_hidden);
    KV_STR("bg_image", c->bg_image);
    KV_INT("pill_clock_width", c->pill_clock_width);
    KV_BOOL("acrylic", c->acrylic);
    KV_BOOL("pill_clock", c->pill_clock);
    KV_BOOL("panel_clock", c->panel_clock);
    KV_BOOL("shadow", c->shadow);
    KV_BOOL("thin_on_max", c->thin_on_max);
    KV_BOOL("hide_on_max", c->hide_on_max);
    KV_BOOL("hotkey_enabled", c->hotkey_enabled);
    KV_BOOL("resize_enabled", c->resize_enabled);
    {
        const wchar_t* tn = (c->theme == 1) ? L"light" :
                            (c->theme == 2) ? L"dark" :
                            (c->theme == 3) ? L"classic" : L"auto";
        KV_STR("theme", tn);
    }

    /* 保留的未知键 */
    for (int i = 0; i < c->extra_count; i++) {
        if (!c->extra_raw[i]) continue;
        if (is_known_key(c->extra_keys[i])) continue;
        wb_indent(&b, 2);
        wb_json_str(&b, c->extra_keys[i]);
        wb_add(&b, L": ");
        wb_add(&b, c->extra_raw[i]);
        wb_add(&b, L",\n");
    }

    wb_indent(&b, 2);
    wb_add(&b, L"\"apps\": ");
    int f = 0;
    out_items(&b, c->apps, c->app_count, 2, &f);
    wb_add(&b, L"\n}\n");

    /* 宽字符 → UTF-8（带 BOM） */
    int ulen = WideCharToMultiByte(CP_UTF8, 0, b.p ? b.p : L"", -1, NULL, 0, NULL, NULL);
    if (ulen <= 0) { free(b.p); return 0; }
    char* utf = (char*)malloc((size_t)ulen + 3);
    if (!utf) { free(b.p); return 0; }
    utf[0] = (char)0xEF; utf[1] = (char)0xBB; utf[2] = (char)0xBF;
    WideCharToMultiByte(CP_UTF8, 0, b.p, -1, utf + 3, ulen, NULL, NULL);
    free(b.p);

    size_t total = (size_t)ulen - 1 + 3;   /* 去掉终止 0 */

    wchar_t tmp[MAX_PATH * 2], bak[MAX_PATH * 2];
    _snwprintf(tmp, MAX_PATH * 2 - 1, L"%ls.tmp", path);
    _snwprintf(bak, MAX_PATH * 2 - 1, L"%ls.bak", path);
    tmp[MAX_PATH * 2 - 1] = 0;
    bak[MAX_PATH * 2 - 1] = 0;

    ensure_parent_dir(path);
    CopyFileW(path, bak, FALSE);

    FILE* fp = _wfopen(tmp, L"wb");
    if (!fp) { free(utf); return 0; }
    size_t wr = fwrite(utf, 1, total, fp);
    fclose(fp);
    free(utf);
    if (wr != total) { DeleteFileW(tmp); return 0; }

    if (!MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp);
        return 0;
    }
    return 1;
}

/* ================= 开机自启 ================= */
static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* RUN_NAME = L"EdgeDockC";

int autostart_get(void)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    wchar_t buf[MAX_PATH * 2];
    DWORD sz = sizeof(buf), type = 0;
    LONG r = RegQueryValueExW(k, RUN_NAME, NULL, &type, (LPBYTE)buf, &sz);
    RegCloseKey(k);
    return (r == ERROR_SUCCESS && type == REG_SZ) ? 1 : 0;
}

void autostart_set(int on, const wchar_t* exe_path)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, NULL, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    if (on && exe_path && exe_path[0]) {
        RegSetValueExW(k, RUN_NAME, 0, REG_SZ, (const BYTE*)exe_path,
                       (DWORD)((wcslen(exe_path) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, RUN_NAME);
    }
    RegCloseKey(k);
}
