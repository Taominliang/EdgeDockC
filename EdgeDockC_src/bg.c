/* EdgeDock C 版 —— 背景图片解码（WIC）与假亚克力抓屏模糊 */
#include "edock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COBJMACROS
#include <wincodec.h>
#include <ole2.h>

/* 返回预乘 ARGB 原始像素（调用者负责缩放），失败返回 NULL */
uint32_t* bg_load_pixels2(const wchar_t* path, int* ow, int* oh)
{
    if (!path || !path[0]) return NULL;
    *ow = 0;
    *oh = 0;

    int need_co = 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (hr == S_OK || hr == S_FALSE) need_co = 1;

    IWICImagingFactory* fac = NULL;
    hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IWICImagingFactory, (void**)&fac);
    if (FAILED(hr) || !fac) { if (need_co) CoUninitialize(); return NULL; }

    IWICBitmapDecoder* dec = NULL;
    IWICBitmapFrameDecode* frame = NULL;
    IWICFormatConverter* conv = NULL;
    uint32_t* out = NULL;

    hr = IWICImagingFactory_CreateDecoderFromFilename(fac, path, NULL, GENERIC_READ,
                                                      WICDecodeMetadataCacheOnDemand, &dec);
    if (SUCCEEDED(hr) && dec)
        hr = IWICBitmapDecoder_GetFrame(dec, 0, &frame);
    if (SUCCEEDED(hr) && frame)
        hr = IWICImagingFactory_CreateFormatConverter(fac, &conv);
    if (SUCCEEDED(hr) && conv) {
        hr = IWICFormatConverter_Initialize(conv, (IWICBitmapSource*)frame,
                                            &GUID_WICPixelFormat32bppPBGRA,
                                            WICBitmapDitherTypeNone, NULL, 0,
                                            WICBitmapPaletteTypeCustom);
    }
    if (SUCCEEDED(hr) && conv) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(IWICBitmapSource_GetSize((IWICBitmapSource*)conv, &w, &h)) && w > 0 && h > 0) {
            size_t bytes = (size_t)w * h * 4;
            uint32_t* px = (uint32_t*)malloc(bytes);
            if (px) {
                if (SUCCEEDED(IWICBitmapSource_CopyPixels((IWICBitmapSource*)conv, NULL,
                                                          w * 4, (UINT)bytes, (BYTE*)px))) {
                    out = px;
                    *ow = (int)w;
                    *oh = (int)h;
                } else {
                    free(px);
                }
            }
        }
    }

    if (conv) IWICFormatConverter_Release(conv);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (fac) IWICImagingFactory_Release(fac);
    if (need_co) CoUninitialize();
    return out;
}

static void blur_h(const uint32_t* src, uint32_t* dst, int w, int h, int r)
{
    if (r < 1) r = 1;
    int div = r * 2 + 1;
    for (int y = 0; y < h; y++) {
        const uint32_t* row = src + (size_t)y * w;
        uint32_t* out = dst + (size_t)y * w;
        int sr = 0, sg = 0, sb = 0;
        for (int i = -r; i <= r; i++) {
            int xx = i < 0 ? 0 : (i >= w ? w - 1 : i);
            uint32_t c = row[xx];
            sb += (int)(c & 0xFF);
            sg += (int)((c >> 8) & 0xFF);
            sr += (int)((c >> 16) & 0xFF);
        }
        for (int x = 0; x < w; x++) {
            out[x] = 0xFF000000u | ((uint32_t)(sr / div) << 16) |
                     ((uint32_t)(sg / div) << 8) | (uint32_t)(sb / div);
            int xa = x - r; if (xa < 0) xa = 0;
            int xb = x + r + 1; if (xb >= w) xb = w - 1;
            uint32_t ca = row[xa], cb = row[xb];
            sb += (int)(cb & 0xFF) - (int)(ca & 0xFF);
            sg += (int)((cb >> 8) & 0xFF) - (int)((ca >> 8) & 0xFF);
            sr += (int)((cb >> 16) & 0xFF) - (int)((ca >> 16) & 0xFF);
        }
    }
}

static void blur_v(const uint32_t* src, uint32_t* dst, int w, int h, int r)
{
    if (r < 1) r = 1;
    int div = r * 2 + 1;
    for (int x = 0; x < w; x++) {
        int sr = 0, sg = 0, sb = 0;
        for (int i = -r; i <= r; i++) {
            int yy = i < 0 ? 0 : (i >= h ? h - 1 : i);
            uint32_t c = src[(size_t)yy * w + x];
            sb += (int)(c & 0xFF);
            sg += (int)((c >> 8) & 0xFF);
            sr += (int)((c >> 16) & 0xFF);
        }
        for (int y = 0; y < h; y++) {
            dst[(size_t)y * w + x] = 0xFF000000u | ((uint32_t)(sr / div) << 16) |
                                     ((uint32_t)(sg / div) << 8) | (uint32_t)(sb / div);
            int ya = y - r; if (ya < 0) ya = 0;
            int yb = y + r + 1; if (yb >= h) yb = h - 1;
            uint32_t ca = src[(size_t)ya * w + x], cb = src[(size_t)yb * w + x];
            sb += (int)(cb & 0xFF) - (int)(ca & 0xFF);
            sg += (int)((cb >> 8) & 0xFF) - (int)((ca >> 8) & 0xFF);
            sr += (int)((cb >> 16) & 0xFF) - (int)((ca >> 16) & 0xFF);
        }
    }
}

/* 抓屏并模糊，返回 alpha=255 的缓冲 */
uint32_t* bg_grab_blur(int x, int y, int w, int h, int radius)
{
    if (w < 2 || h < 2) return NULL;

    HDC screen = GetDC(NULL);
    if (!screen) return NULL;
    HDC mem = CreateCompatibleDC(screen);

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = NULL;
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bmp || !bits) {
        DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return NULL;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY);
    SelectObject(mem, old);

    size_t n = (size_t)w * h;
    uint32_t* a = (uint32_t*)malloc(n * 4);
    uint32_t* b = (uint32_t*)malloc(n * 4);
    if (a && b) {
        const uint32_t* src = (const uint32_t*)bits;
        for (size_t i = 0; i < n; i++) a[i] = src[i] | 0xFF000000u;
    }

    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);

    if (!a || !b) { free(a); free(b); return NULL; }

    int r = radius > 0 ? radius : 12;
    blur_h(a, b, w, h, r);
    blur_v(b, a, w, h, r);
    blur_h(a, b, w, h, r / 2 + 1);
    free(a);
    return b;
}
