// Luna Encoder (C++) - images (ouvrir / enregistrer / coller) avec WIC, la partie image de Windows.
#pragma once
#include "common.h"
#include "encoder.h"
#include <commdlg.h>
#include <shellapi.h>
#include <wincodec.h>

inline IWICImagingFactory* g_wic = nullptr;

template <class I> inline void safe_release(I*& p) { if (p) { p->Release(); p = nullptr; } }

inline bool load_image_file(const std::wstring& path, Img& out) {
    if (!g_wic) return false;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapSource* conv = nullptr;
    bool ok = false;
    if (SUCCEEDED(g_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, fr, &conv))) {
        UINT w = 0, h = 0;
        conv->GetSize(&w, &h);
        if (w > 0 && h > 0 && w <= 20000 && h <= 20000) {
            out.w = (int)w;
            out.h = (int)h;
            out.px.resize((size_t)w * h * 4);
            ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)out.px.size(), out.px.data()));
        }
    }
    safe_release(conv);
    safe_release(fr);
    safe_release(dec);
    return ok;
}

inline bool save_png(const std::wstring& path, const Img& im) {
    if (!g_wic) return false;
    IWICStream* st = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* fe = nullptr;
    IPropertyBag2* props = nullptr;
    bool ok = false;
    std::vector<uint8_t> bgra(im.px.size());
    for (size_t i = 0; i < im.px.size(); i += 4) {
        bgra[i] = im.px[i + 2]; bgra[i + 1] = im.px[i + 1]; bgra[i + 2] = im.px[i]; bgra[i + 3] = im.px[i + 3];
    }
    if (SUCCEEDED(g_wic->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(g_wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(enc->CreateNewFrame(&fe, &props)) && SUCCEEDED(fe->Initialize(props)) && SUCCEEDED(fe->SetSize(im.w, im.h))) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        if (SUCCEEDED(fe->SetPixelFormat(&fmt)) && SUCCEEDED(fe->WritePixels(im.h, im.w * 4, (UINT)bgra.size(), bgra.data())) &&
            SUCCEEDED(fe->Commit()) && SUCCEEDED(enc->Commit()))
            ok = true;
    }
    safe_release(props);
    safe_release(fe);
    safe_release(enc);
    safe_release(st);
    return ok;
}

// image collee (capture d'ecran, image copiee) ou fichier copie dans l'explorateur
inline bool clipboard_image(Img& out, std::wstring& fileOut) {
    fileOut.clear();
    if (!OpenClipboard(nullptr)) return false;
    bool ok = false;
    if (IsClipboardFormatAvailable(CF_HDROP)) {
        HDROP hd = (HDROP)GetClipboardData(CF_HDROP);
        wchar_t p[MAX_PATH];
        if (hd && DragQueryFileW(hd, 0, p, MAX_PATH)) fileOut = p;
    } else if (IsClipboardFormatAvailable(CF_DIB)) {
        HANDLE h = GetClipboardData(CF_DIB);
        const uint8_t* base = h ? (const uint8_t*)GlobalLock(h) : nullptr;
        if (base) {
            const BITMAPINFOHEADER* bi = (const BITMAPINFOHEADER*)base;
            int w = bi->biWidth, hh = bi->biHeight, bpp = bi->biBitCount;
            bool topDown = hh < 0;
            if (hh < 0) hh = -hh;
            if ((bpp == 32 || bpp == 24) && w > 0 && hh > 0 && (bi->biCompression == BI_RGB || bi->biCompression == BI_BITFIELDS)) {
                size_t off = bi->biSize + (bi->biCompression == BI_BITFIELDS && bi->biSize == sizeof(BITMAPINFOHEADER) ? 12 : 0);
                const uint8_t* bits = base + off;
                size_t stride = ((size_t)w * bpp / 8 + 3) & ~(size_t)3;
                out.w = w;
                out.h = hh;
                out.px.resize((size_t)w * hh * 4);
                bool anyAlpha = false;
                for (int y = 0; y < hh; y++) {
                    const uint8_t* row = bits + stride * (topDown ? y : hh - 1 - y);
                    for (int x = 0; x < w; x++) {
                        const uint8_t* p = row + x * (bpp / 8);
                        uint8_t* q = &out.px[((size_t)y * w + x) * 4];
                        q[0] = p[2]; q[1] = p[1]; q[2] = p[0];
                        q[3] = bpp == 32 ? p[3] : 255;
                        if (bpp == 32 && p[3]) anyAlpha = true;
                    }
                }
                if (bpp == 32 && !anyAlpha)  // beaucoup de captures mettent l'alpha a 0 : on la considere opaque
                    for (size_t i = 3; i < out.px.size(); i += 4) out.px[i] = 255;
                ok = true;
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return ok || !fileOut.empty();
}

inline std::wstring open_dialog(HWND owner, const wchar_t* filter = L"Images\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff\0Tous les fichiers\0*.*\0") {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW of{};
    of.lStructSize = sizeof(of);
    of.hwndOwner = owner;
    of.lpstrFilter = filter;
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&of) ? std::wstring(file) : std::wstring();
}

inline std::wstring save_dialog(HWND owner, const std::wstring& suggested, const wchar_t* filter, const wchar_t* ext) {
    wchar_t file[MAX_PATH];
    wcsncpy_s(file, suggested.c_str(), _TRUNCATE);
    OPENFILENAMEW of{};
    of.lStructSize = sizeof(of);
    of.hwndOwner = owner;
    of.lpstrFilter = filter;
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrDefExt = ext;
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&of) ? std::wstring(file) : std::wstring();
}

inline bool write_file(const std::wstring& path, const std::string& data) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return false;
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    return true;
}

inline bool read_file(const std::wstring& path, std::string& data) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
    char buf[65536];
    size_t n;
    data.clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) data.append(buf, n);
    fclose(f);
    return true;
}
