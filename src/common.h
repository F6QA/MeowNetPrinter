// Luna Encoder (C++) - petites aides communes : langue, texte UTF-8, presse-papiers.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

// 0 = francais, 1 = anglais
inline int g_lang = 0;
inline const char* T(const char* fr, const char* en) { return g_lang == 1 ? en : fr; }

inline std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

inline std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::string strf(const char* f, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}

// un secret dans le fichier config (en hexa) : illisible sur un autre PC ou un autre compte Windows, meme si on partage le fichier
inline std::string secret_lock(const std::string& s) {
    DATA_BLOB in{(DWORD)s.size(), (BYTE*)s.data()}, out{};
    if (s.empty() || !CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string hex;
    for (DWORD i = 0; i < out.cbData; i++) hex += strf("%02x", out.pbData[i]);
    LocalFree(out.pbData);
    return hex;
}
inline std::string secret_open(const std::string& hex) {
    std::string raw;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) raw += (char)strtoul(hex.substr(i, 2).c_str(), nullptr, 16);
    DATA_BLOB in{(DWORD)raw.size(), (BYTE*)raw.data()}, out{};
    if (raw.empty() || !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string s((char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return s;
}

inline bool clipboard_set_text(const std::string& utf8) {
    std::wstring w = widen(utf8);
    for (int i = 0; i < 20 && !OpenClipboard(nullptr); i++) Sleep(30);
    if (!EmptyClipboard()) { CloseClipboard(); return false; }
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!h) { CloseClipboard(); return false; }
    memcpy(GlobalLock(h), w.c_str(), bytes);
    GlobalUnlock(h);
    SetClipboardData(CF_UNICODETEXT, h);
    CloseClipboard();
    return true;
}

inline bool clipboard_get_text(std::string& out) {
    if (!OpenClipboard(nullptr)) return false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    bool ok = false;
    if (h) {
        const wchar_t* p = (const wchar_t*)GlobalLock(h);
        if (p) { out = narrow(p); ok = true; }
        GlobalUnlock(h);
    }
    CloseClipboard();
    return ok;
}

// dossier du .exe (les reglages sont gardes a cote)
inline std::wstring exe_dir() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p;
    size_t k = s.find_last_of(L"\\/");
    return k == std::wstring::npos ? L"." : s.substr(0, k);
}
