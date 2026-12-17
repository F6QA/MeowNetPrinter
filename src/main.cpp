// Luna Encoder (C++) - l'appli tout-en-un : encodeur d'image, import des couleurs, aide.
// Interface noir et blanc facon "verre" (Dear ImGui + DirectX 11), avec animations.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "automation.h"
#include "common.h"
#include "encoder.h"
#include "json.h"
#include "platform.h"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h"

#include <d3d11.h>
#include <dwmapi.h>

// version test (compilee avec /DCV2_TEST) : les memes fonctions que la version normale, mais ses propres reglages
// (cv2printer_test.json, last_image_test.png) et son nom ; elle sert a essayer avant de mettre dans la version normale
#ifdef CV2_TEST
static const bool IS_TEST = true;
#else
static const bool IS_TEST = false;
#endif
// le nom du build (a changer a chaque correction) + la date et l'heure de compilation (automatique) : on voit tout de suite si on a la bonne version
static const char* BUILD_NAME = "copy-safe-1";
static const char* BUILD_STAMP = __DATE__ " " __TIME__;
#include <cmath>
#include <deque>
#include <unordered_map>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// ======================================================================== DirectX 11
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_swap = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static UINT g_resizeW = 0, g_resizeH = 0;
static HWND g_hwnd = nullptr;
static float S = 1.f;  // echelle (zoom Windows)
static std::wstring g_droppedFile;

static void create_rtv() {
    ID3D11Texture2D* back = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    g_dev->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
}
static void cleanup_rtv() { safe_release(g_rtv); }

static bool create_device(HWND h) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = h;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (hr != S_OK) return false;
    create_rtv();
    return true;
}

static ID3D11ShaderResourceView* make_texture(const uint8_t* rgba, int w, int h) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA s{rgba, (UINT)w * 4, 0};
    ID3D11Texture2D* t = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&d, &s, &t))) return nullptr;
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = d.Format;
    v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    v.Texture2D.MipLevels = 1;
    ID3D11ShaderResourceView* srv = nullptr;
    g_dev->CreateShaderResourceView(t, &v, &srv);
    t->Release();
    return srv;
}
static ImTextureID tex_id(ID3D11ShaderResourceView* s) { return (ImTextureID)(intptr_t)s; }

// zoom de l'apercu : les cases restent nettes quand on les agrandit (sinon la carte graphique les lisse)
static ID3D11SamplerState* g_sharpSamp = nullptr;
static void cb_sharp_pixels(const ImDrawList*, const ImDrawCmd*) {
    if (!g_sharpSamp) {
        D3D11_SAMPLER_DESC d{};
        d.Filter = D3D11_FILTER_MIN_LINEAR_MAG_MIP_POINT;   // reduite : lissee comme avant ; agrandie : des carres nets
        d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        d.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        g_dev->CreateSamplerState(&d, &g_sharpSamp);
    }
    if (g_sharpSamp) g_ctx->PSSetSamplers(0, 1, &g_sharpSamp);
}

// copie de l'image affichee dans un PNG (sert au test automatique)
static void save_backbuffer(const std::wstring& path) {
    ID3D11Texture2D* back = nullptr;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &st))) {
        g_ctx->CopyResource(st, back);
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
            Img im;
            im.w = (int)d.Width;
            im.h = (int)d.Height;
            im.px.resize((size_t)im.w * im.h * 4);
            for (int y = 0; y < im.h; y++) memcpy(&im.px[(size_t)y * im.w * 4], (uint8_t*)m.pData + (size_t)y * m.RowPitch, (size_t)im.w * 4);
            for (size_t i = 3; i < im.px.size(); i += 4) im.px[i] = 255;
            g_ctx->Unmap(st, 0);
            save_png(path, im);
        }
        st->Release();
    }
    back->Release();
}

// ======================================================================== couleurs et animations
static const ImU32 C_TEXT = IM_COL32(242, 242, 242, 255);
static const ImU32 C_MUTED = IM_COL32(138, 138, 138, 255);
static const ImU32 C_DIM = IM_COL32(90, 90, 90, 255);
static const ImU32 C_LINE = IM_COL32(255, 255, 255, 26);
static const ImU32 C_BAD = IM_COL32(255, 107, 107, 255);
static ImFont* F_BODY = nullptr;   // texte
static ImFont* F_SMALL = nullptr;  // petits titres en majuscules
static ImFont* F_BIG = nullptr;    // grands chiffres
static ImFont* F_TITLE = nullptr;  // titres
static ImFont* F_MONO = nullptr;   // texte du print

static float now() { return (float)ImGui::GetTime(); }
static float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
static float ease_out(float t) { t = clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
static ImU32 with_alpha(ImU32 c, float a) { return (c & 0x00FFFFFF) | ((ImU32)(clamp01(a) * ((c >> 24) & 0xFF)) << 24); }
static ImU32 lerp_col(ImU32 a, ImU32 b, float t) {
    ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImLerp(x, y, clamp01(t)));
}

// une valeur qui glisse doucement vers sa cible (survol des boutons, indicateur du menu...)
static std::unordered_map<ImGuiID, float> g_anim;
static float anim_to(ImGuiID id, float target, float speed = 14.f) {
    auto it = g_anim.find(id);
    if (it == g_anim.end()) { g_anim[id] = target; return target; }
    float dt = ImGui::GetIO().DeltaTime;
    it->second += (target - it->second) * (1 - expf(-speed * dt));
    return it->second;
}
// une couleur qui glisse doucement vers sa cible
static ImU32 anim_col(ImGuiID id, ImU32 target, float speed = 4.f) {
    ImVec4 c = ImGui::ColorConvertU32ToFloat4(target);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(anim_to(id, c.x, speed), anim_to(id + 1, c.y, speed), anim_to(id + 2, c.z, speed), anim_to(id + 3, c.w, speed)));
}

// ressort : va vers la cible, depasse un peu et revient (effet "rebond")
struct Spring { float x, v; };
static std::unordered_map<ImGuiID, Spring> g_spring;
static float spring_to(ImGuiID id, float target, float k = 170.f, float d = 15.f) {
    auto it = g_spring.find(id);
    if (it == g_spring.end()) { g_spring[id] = {target, 0}; return target; }
    float dt = ImMin(ImGui::GetIO().DeltaTime, 1 / 30.f);
    Spring& s = it->second;
    for (int i = 0; i < 4; i++) {
        float h = dt / 4, a = k * (target - s.x) - d * s.v;
        s.v += a * h;
        s.x += s.v * h;
    }
    return s.x;
}
static float ease_out_back(float t) {
    t = clamp01(t);
    const float c1 = 1.70158f, c3 = c1 + 1;
    return 1 + c3 * powf(t - 1, 3) + c1 * powf(t - 1, 2);
}
static float ease_in_out(float t) { t = clamp01(t); return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }
static uint32_t g_rng = 0x2545F491u;
static float frand() { g_rng = g_rng * 1664525u + 1013904223u; return (g_rng >> 8) / 16777216.f; }

// halo lumineux doux (une texture ronde floue, teintee a la demande)
static ID3D11ShaderResourceView* g_glow = nullptr;
static void make_glow() {
    const int N = 128;
    std::vector<uint8_t> px((size_t)N * N * 4);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float u = (x + 0.5f) / N * 2 - 1, v = (y + 0.5f) / N * 2 - 1, r2 = u * u + v * v;
            float a = r2 >= 1 ? 0 : expf(-r2 * 4.2f) * (1 - r2);
            uint8_t* q = &px[((size_t)y * N + x) * 4];
            q[0] = q[1] = q[2] = 255;
            q[3] = (uint8_t)ImClamp((int)(a * 255), 0, 255);
        }
    g_glow = make_texture(px.data(), N, N);
}
static void draw_glow(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    if (!g_glow || ((col >> 24) & 0xFF) == 0) return;
    dl->AddImage(tex_id(g_glow), c - ImVec2(r, r), c + ImVec2(r, r), ImVec2(0, 0), ImVec2(1, 1), col);
}
static void draw_glow(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col) {  // halo etire sur un rectangle
    if (!g_glow || ((col >> 24) & 0xFF) == 0) return;
    dl->AddImage(tex_id(g_glow), a, b, ImVec2(0, 0), ImVec2(1, 1), col);
}

// rectangle en pointilles qui defilent ("fourmis")
static void dashed_rect(ImDrawList* dl, ImVec2 a, ImVec2 b, float dash, float gap, float offset, ImU32 col, float th) {
    ImVec2 pts[5] = {a, ImVec2(b.x, a.y), b, ImVec2(a.x, b.y), a};
    float per = dash + gap, off = fmodf(offset, per), L0 = 0;
    if (off < 0) off += per;
    for (int e = 0; e < 4; e++) {
        ImVec2 p0 = pts[e], p1 = pts[e + 1];
        float len = sqrtf(ImLengthSqr(p1 - p0));
        if (len <= 0) continue;
        ImVec2 dir = (p1 - p0) / len;
        for (float d = -fmodf(L0 + off, per); d < len; d += per) {  // le rythme continue d'un cote a l'autre
            float d0 = ImMax(0.f, d), d1 = ImMin(len, d + dash);
            if (d1 > d0) dl->AddLine(p0 + dir * d0, p0 + dir * d1, col, th);
        }
        L0 += len;
    }
}

// onde qui part du point clique (boutons, menu)
struct Ripple { float t0; ImVec2 p; };
static std::unordered_map<ImGuiID, Ripple> g_ripple;
static void ripple_start(ImGuiID id) { g_ripple[id] = {now(), ImGui::GetIO().MousePos}; }
static void ripple_draw(ImDrawList* dl, ImGuiID id, ImVec2 a, ImVec2 b, ImU32 col) {
    auto it = g_ripple.find(id);
    if (it == g_ripple.end()) return;
    float t = (now() - it->second.t0) / 0.55f;
    if (t >= 1) { g_ripple.erase(it); return; }
    float r = ease_out(t) * ImMax(b.x - a.x, b.y - a.y) * 1.1f;
    dl->PushClipRect(a, b, true);
    dl->AddCircleFilled(it->second.p, r, with_alpha(col, (1 - t) * 0.9f), 40);
    dl->PopClipRect();
}

// reflet qui traverse un bouton quand la souris arrive dessus
struct Hover { bool was = false; float t0 = -10; };
static std::unordered_map<ImGuiID, Hover> g_hover;
static float hover_enter(ImGuiID id, bool hov) {
    Hover& h = g_hover[id];
    if (hov && !h.was) h.t0 = now();
    h.was = hov;
    return now() - h.t0;
}
static void shine(ImDrawList* dl, ImVec2 a, ImVec2 b, float t, ImU32 col) {
    float k = t / 0.65f;
    if (k < 0 || k >= 1) return;
    float bw = (b.y - a.y) * 0.9f, sk = (b.y - a.y) * 0.6f;
    float x = a.x - bw + ease_in_out(k) * (b.x - a.x + 2 * bw + sk);
    dl->PushClipRect(a, b, true);
    dl->AddQuadFilled(ImVec2(x, a.y), ImVec2(x + bw, a.y), ImVec2(x + bw - sk, b.y), ImVec2(x - sk, b.y), with_alpha(col, sinf(k * IM_PI)));
    dl->PopClipRect();
}

// petites particules (etincelles de la tete d'impression)
struct Particle { ImVec2 p, v; ImU32 col; float t0, life, size; };
static std::vector<Particle> g_parts;
static void particle_emit(ImVec2 p, ImU32 col, int n, float speed) {
    for (int i = 0; i < n && g_parts.size() < 600; i++) {
        float ang = -IM_PI / 2 + (frand() - 0.5f) * 2.4f, sp = speed * (0.35f + frand());
        g_parts.push_back({p, ImVec2(cosf(ang), sinf(ang)) * sp, col, now(), 0.45f + frand() * 0.6f, (1.5f + frand() * 2.5f) * S});
    }
}
static void particles_draw(ImDrawList* dl) {
    float dt = ImMin(ImGui::GetIO().DeltaTime, 1 / 20.f);
    for (size_t i = 0; i < g_parts.size();) {
        Particle& q = g_parts[i];
        float age = (now() - q.t0) / q.life;
        if (age >= 1) { q = g_parts.back(); g_parts.pop_back(); continue; }
        q.v.y += 520 * S * dt;
        q.v = q.v * (1 - 1.6f * dt);
        q.p += q.v * dt;
        float s = q.size * (1 - age * 0.6f);
        dl->AddRectFilled(q.p - ImVec2(s, s), q.p + ImVec2(s, s), with_alpha(q.col, 1 - age));
        i++;
    }
}

// ======================================================================== petits morceaux d'interface
static void text_col(ImFont* f, ImU32 col, const char* t) {
    ImGui::PushFont(f);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}
static std::string upper(const char* t) {
    std::string up;
    for (const unsigned char* p = (const unsigned char*)t; *p; p++) {
        if (*p >= 'a' && *p <= 'z') up += (char)(*p - 32);
        else if (*p == 0xC3 && p[1] >= 0xA0 && p[1] <= 0xBE && p[1] != 0xB7) { up += (char)0xC3; up += (char)(p[1] - 0x20); p++; }  // é -> É ...
        else up += (char)*p;
    }
    return up;
}
// titre de section : "01   IMAGE" -> le numero en gris, le mot en blanc
static void heading(const char* t) {
    std::string up = upper(t);
    size_t sp = up.find("   ");
    if (sp != std::string::npos && sp <= 3 && up[0] >= '0' && up[0] <= '9') {
        text_col(F_SMALL, C_DIM, up.substr(0, sp).c_str());
        ImGui::SameLine(0, 12 * S);
        text_col(F_SMALL, C_TEXT, up.substr(sp + 3).c_str());
    } else text_col(F_SMALL, C_TEXT, up.c_str());
}
static void muted(const char* t, float wrap = 0) {
    ImGui::PushStyleColor(ImGuiCol_Text, C_MUTED);
    if (wrap > 0) { ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap); ImGui::TextWrapped("%s", t); ImGui::PopTextWrapPos(); }
    else ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
}

// info-bulle : affichee quand la souris reste sur le dernier element (bouton, reglage)
static void hint(const char* fr, const char* en) { if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T(fr, en)); }

// bouton anime : fond qui s'eclaire au survol, petit enfoncement au clic
static bool button(const char* label, bool primary = false, ImVec2 size = ImVec2(0, 0), bool enabled = true) {
    ImGuiID id = ImGui::GetID(label);
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    ImVec2 sz(size.x > 0 ? size.x : ts.x + 30 * S, size.y > 0 ? size.y : ts.y + 16 * S);
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (!enabled) ImGui::BeginDisabled();
    bool pressed = ImGui::InvisibleButton(label, sz);
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (ImGui::IsItemActivated() && enabled) ripple_start(id);
    if (!enabled) ImGui::EndDisabled();
    float h = anim_to(id, hov && enabled ? 1.f : 0.f);
    float a = spring_to(id + 1, act ? 1.f : 0.f, 420.f, 22.f);  // s'enfonce puis rebondit
    float ht = hover_enter(id, hov && enabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float in = a * 1.8f * S;
    ImVec2 a0 = p + ImVec2(in, in * 0.7f), a1 = p + sz - ImVec2(in, in * 0.7f);
    float r = 8 * S;
    ImU32 fg;
    if (primary) {
        float br = 0.5f + 0.5f * sinf(now() * 2.4f);
        draw_glow(dl, a0 - ImVec2(18, 16) * S, a1 + ImVec2(18, 16) * S, IM_COL32(255, 255, 255, (int)((14 + 10 * br) * (enabled ? 1 : 0) + 50 * h)));
        dl->AddRectFilled(a0, a1, lerp_col(IM_COL32(236, 236, 236, 255), IM_COL32(255, 255, 255, 255), h), r);
        shine(dl, a0, a1, ht, IM_COL32(0, 0, 0, 40));
        ripple_draw(dl, id, a0, a1, IM_COL32(0, 0, 0, 60));
        fg = IM_COL32(0, 0, 0, 255);
    } else {
        if (h > 0.01f) draw_glow(dl, a0 - ImVec2(14, 12) * S, a1 + ImVec2(14, 12) * S, IM_COL32(255, 255, 255, (int)(22 * h)));
        dl->AddRectFilled(a0, a1, lerp_col(IM_COL32(255, 255, 255, 14), IM_COL32(255, 255, 255, 34), h), r);
        shine(dl, a0, a1, ht, IM_COL32(255, 255, 255, 46));
        ripple_draw(dl, id, a0, a1, IM_COL32(255, 255, 255, 70));
        dl->AddRect(a0, a1, lerp_col(IM_COL32(255, 255, 255, 30), IM_COL32(255, 255, 255, 130), h), r);
        fg = C_TEXT;
    }
    if (!enabled) fg = with_alpha(fg, 0.35f);
    dl->AddText(p + (sz - ts) * 0.5f + ImVec2(0, -1.5f * S * h + a * 0.5f * S), fg, label, end);
    return pressed && enabled;
}

// interrupteur anime (rond qui glisse)
static bool toggle(const char* label, bool* v) {
    ImGuiID id = ImGui::GetID(label);
    float hgt = 20 * S, wid = 36 * S;
    ImVec2 p = ImGui::GetCursorScreenPos();
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    bool pressed = ImGui::InvisibleButton(label, ImVec2(wid + 10 * S + ts.x, ImMax(hgt, ts.y)));
    if (pressed) *v = !*v;
    float t = spring_to(id, *v ? 1.f : 0.f, 260.f, 20.f);
    float tc = clamp01(t);
    float h = anim_to(id + 7, ImGui::IsItemHovered() ? 1.f : 0.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float cy = p.y + ImMax(hgt, ts.y) * 0.5f;
    ImVec2 a(p.x, cy - hgt / 2), b(p.x + wid, cy + hgt / 2);
    if (tc > 0.01f) draw_glow(dl, a - ImVec2(12, 10) * S, b + ImVec2(12, 10) * S, IM_COL32(255, 255, 255, (int)(40 * tc)));
    dl->AddRectFilled(a, b, lerp_col(IM_COL32(255, 255, 255, (int)(22 + 20 * h)), IM_COL32(255, 255, 255, 255), tc), hgt / 2);
    // la boule s'etire pendant qu'elle glisse, et rebondit un peu au bout
    float kr = hgt / 2 - 3 * S, stretch = 7 * S * sinf(IM_PI * tc);
    float kx = ImLerp(a.x + hgt / 2, b.x - hgt / 2, t);
    dl->AddRectFilled(ImVec2(kx - kr - stretch / 2, cy - kr), ImVec2(kx + kr + stretch / 2, cy + kr),
                      lerp_col(IM_COL32(170, 170, 170, 255), IM_COL32(0, 0, 0, 255), tc), kr);
    dl->AddText(ImVec2(b.x + 10 * S + 2 * S * h, cy - ts.y / 2), lerp_col(C_TEXT, IM_COL32(255, 255, 255, 255), h), label, end);
    return pressed;
}

// "pastille" pour les tailles 40, 50, 64...
static bool chip(const char* label, bool on, float w) {
    ImGuiID id = ImGui::GetID(label);
    ImVec2 p = ImGui::GetCursorScreenPos(), sz(w, 30 * S);
    bool pressed = ImGui::InvisibleButton(label, sz);
    if (ImGui::IsItemActivated()) ripple_start(id);
    float t = anim_to(id, on ? 1.f : 0.f, 16.f), h = anim_to(id + 3, ImGui::IsItemHovered() ? 1.f : 0.f);
    float pop = spring_to(id + 5, on ? 1.f : 0.f, 300.f, 14.f);  // petit "pop" quand on la choisit
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float grow = (pop - t) * 6 * S;
    ImVec2 q0 = p - ImVec2(grow, grow * 0.5f), q1 = p + sz + ImVec2(grow, grow * 0.5f);
    if (t > 0.01f) draw_glow(dl, q0 - ImVec2(14, 12) * S, q1 + ImVec2(14, 12) * S, IM_COL32(255, 255, 255, (int)(45 * t)));
    dl->AddRectFilled(q0, q1, lerp_col(IM_COL32(255, 255, 255, (int)(12 + 16 * h)), IM_COL32(255, 255, 255, 255), t), 15 * S);
    ripple_draw(dl, id, q0, q1, on ? IM_COL32(0, 0, 0, 50) : IM_COL32(255, 255, 255, 60));
    dl->AddRect(q0, q1, IM_COL32(255, 255, 255, (int)(30 + 60 * h)), 15 * S);
    ImGui::PushFont(F_MONO);
    ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(p + (sz - ts) * 0.5f, lerp_col(C_TEXT, IM_COL32(0, 0, 0, 255), t), label);
    ImGui::PopFont();
    return pressed;
}

// panneau "verre" : fond translucide au-dessus du fond flou, bord fin, reflet en haut
static void glass_rect(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha = 0.72f, float r = 14.f) {
    dl->AddRectFilled(a, b, IM_COL32(14, 14, 14, (int)(alpha * 255)), r * S);
    dl->AddRectFilledMultiColor(a + ImVec2(r * S, 0), ImVec2(b.x - r * S, a.y + 1.5f * S), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 70),
                                IM_COL32(255, 255, 255, 70), IM_COL32(255, 255, 255, 0));
    dl->AddRect(a, b, C_LINE, r * S);
}
static float g_pageT0 = 0;  // debut de la page affichee (pour faire arriver les cartes une par une)
static int g_cardIdx = 0;
static bool card_begin(const char* id, ImVec2 size, float pad = 18.f) {
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 sz(size.x > 0 ? size.x : avail.x + size.x, size.y > 0 ? size.y : avail.y + size.y);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGuiID gid = ImGui::GetID(id);
    // les cartes arrivent les unes apres les autres
    float k = ease_out((now() - g_pageT0 - 0.07f * g_cardIdx++) / 0.45f);
    float al = ImGui::GetStyle().Alpha * k;
    ImVec2 m = ImGui::GetIO().MousePos;
    bool in = ImGui::IsMousePosValid(&m) && m.x >= p.x && m.y >= p.y && m.x < p.x + sz.x && m.y < p.y + sz.y && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    float h = anim_to(gid, in ? 1.f : 0.f, 8.f);
    dl->AddRectFilled(p, p + sz, IM_COL32(255, 255, 255, (int)((9 + 5 * h) * al)), 12 * S);
    if (h > 0.01f) {  // lumiere qui suit la souris
        dl->PushClipRect(p, p + sz, true);
        draw_glow(dl, m, 260 * S, IM_COL32(255, 255, 255, (int)(16 * h * al)));
        dl->PopClipRect();
    }
    // le bord s'allume quand la carte arrive, puis reste discret
    float flash = (1 - k) * k * 4;
    dl->AddRect(p, p + sz, IM_COL32(255, 255, 255, (int)((26 + 30 * h + 90 * flash) * al)), 12 * S);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, al);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad) * S);
    bool open = ImGui::BeginChild(id, sz, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    return open;
}
static void card_end() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// ======================================================================== notifications
struct Toast { std::string text; float t0; };
static std::deque<Toast> g_toasts;
static void toast(const std::string& t) {
    g_toasts.push_back({t, now()});
    while (g_toasts.size() > 4) g_toasts.pop_front();
}
static void draw_toasts() {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    float y = ds.y - 70 * S;
    for (int i = (int)g_toasts.size() - 1; i >= 0; i--) {
        Toast& t = g_toasts[i];
        float age = now() - t.t0;
        float in = ease_out_back(age / 0.5f), out = clamp01((3.6f - age) / 0.4f);
        float a = clamp01(age / 0.2f) * out;
        if (a <= 0) continue;
        ImGui::PushFont(F_BODY);
        ImVec2 ts = ImGui::CalcTextSize(t.text.c_str());
        ImGui::PopFont();
        ImVec2 sz(ts.x + 58 * S, 44 * S);
        ImVec2 p(ds.x - 28 * S - sz.x + (1 - in) * 90 * S + (1 - out) * 30 * S, y - sz.y);
        draw_glow(dl, p - ImVec2(30, 24) * S, p + sz + ImVec2(30, 24) * S, IM_COL32(0, 0, 0, (int)(200 * a)));  // ombre douce
        dl->AddRectFilled(p, p + sz, IM_COL32(22, 22, 22, (int)(240 * a)), 11 * S);
        dl->AddRect(p, p + sz, IM_COL32(255, 255, 255, (int)(55 * a)), 11 * S);
        // pastille qui "respire"
        float pl = 0.5f + 0.5f * sinf(age * 6);
        draw_glow(dl, p + ImVec2(22 * S, sz.y / 2), (12 + 4 * pl) * S, IM_COL32(255, 255, 255, (int)(120 * a)));
        dl->AddCircleFilled(p + ImVec2(22 * S, sz.y / 2), 4 * S, IM_COL32(255, 255, 255, (int)(255 * a)));
        dl->AddText(F_BODY, F_BODY->FontSize, p + ImVec2(38 * S, (sz.y - ts.y) / 2 - 1 * S), IM_COL32(242, 242, 242, (int)(255 * a)), t.text.c_str());
        // barre du temps restant
        float left = clamp01(1 - age / 3.6f);
        dl->AddRectFilled(ImVec2(p.x + 12 * S, p.y + sz.y - 4 * S), ImVec2(p.x + 12 * S + (sz.x - 24 * S) * left, p.y + sz.y - 2.5f * S),
                          IM_COL32(255, 255, 255, (int)(110 * a)), 1 * S);
        y -= (sz.y + 10 * S) * clamp01(age / 0.25f);
    }
    while (!g_toasts.empty() && now() - g_toasts.front().t0 > 4.2f) g_toasts.pop_front();
}

// ======================================================================== fond flou
static ID3D11ShaderResourceView* g_backdrop = nullptr;
static void make_backdrop() {
    const int W = 960, H = 600;
    std::vector<uint8_t> px((size_t)W * H * 4);
    auto blob = [](float x, float y, float cx, float cy, float r) { float dx = x - cx, dy = y - cy; return expf(-(dx * dx + dy * dy) / (2 * r * r)); };
    uint32_t seed = 12345;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float u = (float)x / W, v = (float)y / H;
            float g = 6.f;
            g += 70.f * blob(u, v, 0.12f, 0.08f, 0.26f);
            g += 42.f * blob(u, v, 0.86f, 0.92f, 0.30f);
            g += 26.f * blob(u, v, 0.92f, 0.02f, 0.16f);
            float d = (u - (0.34f - 0.22f * v));  // trait de lumiere en diagonale
            g += 64.f * expf(-(d * d) / (2 * 0.035f * 0.035f)) * (0.6f + 0.4f * (1 - v));
            seed = seed * 1664525u + 1013904223u;
            g += ((seed >> 24) / 255.f - 0.5f) * 9.f;  // grain
            uint8_t c = (uint8_t)ImClamp((int)g, 0, 255);
            uint8_t* q = &px[((size_t)y * W + x) * 4];
            q[0] = q[1] = q[2] = c;
            q[3] = 255;
        }
    g_backdrop = make_texture(px.data(), W, H);
}
static void draw_backdrop() {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    float t = now();
    // le fond bouge tres lentement, comme une lumiere qui respire
    float ox = 0.025f * sinf(t * 0.07f), oy = 0.02f * cosf(t * 0.05f);
    dl->AddImage(tex_id(g_backdrop), ImVec2(0, 0), ds, ImVec2(0.04f + ox, 0.04f + oy), ImVec2(0.96f + ox, 0.96f + oy));
}

// ======================================================================== etat de l'appli
enum Page { P_ENCODER = 0, P_IMPORT, P_HELP };
struct App {
    Page page = P_ENCODER;
    float pageT0 = 0;
    // encodeur
    Img img;
    std::string imgName;
    bool hasImg = false;
    int W = 64, H = 0, K = 9;
    bool white = true, exact = false, dominant = false;
    EncodeResult res;
    bool dirtyEnc = true;
    float encAt = -1;          // quand recalculer
    float encDone = -10;       // pour l'animation de la tete d'impression
    ID3D11ShaderResourceView* preview = nullptr;
    int previewK = 1;
    std::string textPreview;
    std::string calcText;              // le calcul de chaque ligne (4 + 5 + 2 ... = 256)
    bool showCalc = false;             // la case du bas montre le calcul au lieu du texte
    // "Comme le printer" : l'apercu redessine le texte copie, relu comme le printer du jeu, avec les couleurs de l'import
    bool viewPrinter = false;
    ID3D11ShaderResourceView* prTex = nullptr;
    int prW = 0, prH = 0;
    int prDiff = 0, prBad = 0, prCut = 0, prNoColor = 0, prColDiff = 0;  // cases differentes, morceaux illisibles, lignes coupees...
    bool prStop = false, prFromImport = false;
    std::string prKey;                 // couleurs du dernier dessin (on le refait quand l'import change)
    std::vector<int> prCell;           // les cases relues (-1 vide, -2 illisible, sinon marker 0-based)
    std::vector<RGB> prPal;            // les couleurs utilisees pour le dessin (import, ou image si l'import est vide)
    // zoom de l'apercu : molette = zoom sous la souris, glisser = se deplacer, double-clic = image entiere
    float zoom = 1.f;
    ImVec2 zoomOff = ImVec2(0, 0);     // decalage de l'image (pixels ecran) par rapport au centre
    int zoomW = 0, zoomH = 0;          // taille du dessin zoome (une autre taille remet le zoom a 1)
    bool simOn = false;
    float simT0 = 0;
    std::vector<RGB> vivid;    // les couleurs les plus vives de l'image (pour le fond et le logo)
    // texte compresse (444444444 -> :4.9:)
    bool rle = true, rleKeep = false;  // rleKeep : garder la ligne normale quand elle est plus courte
    bool rleAuto = true;               // texte normal d'office quand la compression le rendrait plus long (photos)
    bool rleActive = true;             // vrai si le texte donne est bien le compresse (faux = on est repasse au normal)
    std::vector<std::string> textRows; // les lignes du texte (= les lignes du dessin, + ce 0 quand il faut)
    bool canvasOn = true;              // le texte couvre tout le canvas (image au centre, 0 autour)
    int canvasSize = 128;              // taille du canvas (colonnes = lignes)
    int joinMode = 1;                  // coupure entre deux lignes a meme marker : 0 rien, 1 autre marker (pixel change), 2 case en plus a droite
    int joinChanged = 0;               // combien de coupures ont ete corrigees pour le dernier encodage
    int rleMax = 1000;                 // une suite plus longue est coupee en morceaux de N (0 = pas de decoupe) ; 1000 = comme dans le print qui a marche
    int fillCount = 0;                // combien de lignes ont ete completees au dernier encodage
    int chkShort = 0, chkLong = 0, chkBad = 0;  // verification du texte donne : lignes plus courtes / plus longues que la largeur, lignes abimees
    int chkChars = 0, maxLine = 0;     // lignes de plus de LINE_MAX_CHARS caracteres ; la ligne la plus longue (caracteres)
    int fitRows = 0, fitPx = 0;        // lignes raccourcies pour tenir dans LINE_MAX_CHARS, et pixels changes pour ca
    std::vector<std::string> rleRows;   // les lignes du texte compresse (il peut y en avoir moins que de lignes de dessin)
    std::vector<std::string> plainRows; // les lignes du texte normal (markers a 2 chiffres ecrits en entier)
    bool needRle = false;               // un marker a 2 chiffres est utilise (ou une ligne normale trop longue), le texte est donc toujours compresse
    size_t rawLen = 0, rleLen = 0;
    bool rleOk = false;
    // import
    char palette[65536] = "";
    std::vector<RGB> colors;
    std::vector<Step> steps;
    int sel = -1;
    int capture = -1;
    float pause = 0.25f;
    int countdown = 5;
    int method = 0;  // 0 taper, 1 coller
    bool dry = false;
    int addFmt = 0;
    float addWait = 0.5f, addHold = 0.f;
    char addKey[64] = "Entrée";
    std::string status;
    std::deque<std::string> log;
    bool hasUndo = false;
    int undoIdx = 0;
    Step undoStep;
    float colorsChangedAt = -10;
    // la liste de couleurs qui a ete importee dans le jeu en dernier (empreinte) : sert a dire quand elle n'est plus a jour
    std::string importedHash, runHash;
    bool runAll = false;       // le lancement en cours fait toutes les couleurs (pas un simple test)
    Runner runner;
    Hotkeys hotkeys;
    // fenetres a ouvrir
    bool openNameModal = false, openEdit = false, openKey = false, openReset = false;
    bool nameModalDouble = false, nameModalRight = false;
    char nameBuf[128] = "";
    char* keyTarget = nullptr;
    Step editCopy;
    int editIdx = -1;
    char editName[128] = "", editKey[64] = "";
    // sauvegarde
    bool dirtyCfg = false;
    float saveAt = 0;
};
static App* A = nullptr;

static void mark_dirty() { A->dirtyCfg = true; A->saveAt = now() + 0.8f; }

// couleur d'ambiance n°i : une couleur vive de l'image, sinon du gris
static ImU32 vivid_col(int i, int alpha) {
    if (A->vivid.empty()) {
        static const int g[5] = {200, 120, 230, 90, 160};
        return IM_COL32(g[i % 5], g[i % 5], g[i % 5], alpha);
    }
    const RGB& c = A->vivid[i % A->vivid.size()];
    return IM_COL32(c[0], c[1], c[2], alpha);
}
static void update_vivid() {
    std::vector<std::pair<float, RGB>> v;
    for (size_t k = 0; k < A->res.pal.size(); k++) {
        const RGB& c = A->res.pal[k];
        int mx = ImMax(c[0], ImMax(c[1], c[2])), mn = ImMin(c[0], ImMin(c[1], c[2]));
        float score = (mx - mn) * 1.0f + mx * 0.35f + 40.f * logf(1.f + A->res.counts[k]);  // vive, claire et bien presente
        v.push_back({score, c});
    }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
    A->vivid.clear();
    for (size_t i = 0; i < v.size() && i < 5; i++) A->vivid.push_back(v[i].second);
}

// le fond vivant : halos aux couleurs de l'image, pixels qui flottent, lumiere sous la souris
static void draw_ambient() {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    float t = now();
    for (int i = 0; i < 3; i++) {
        ImU32 col = anim_col(ImGui::GetID("amb") + i * 8, vivid_col(i, 255), 1.5f);
        ImVec2 c(ds.x * (0.5f + 0.38f * sinf(t * (0.045f + 0.017f * i) + i * 2.1f)), ds.y * (0.5f + 0.36f * cosf(t * (0.038f + 0.012f * i) + i * 1.3f)));
        draw_glow(dl, c, ds.y * (0.55f + 0.08f * sinf(t * 0.3f + i)), with_alpha(col, 0.20f));
    }
    struct Px { float u, v, sp, sz, ph; int ci; };
    static std::vector<Px> pxs;
    if (pxs.empty())
        for (int i = 0; i < 70; i++) pxs.push_back({frand(), frand(), 0.006f + 0.02f * frand(), 1.5f + 3.5f * frand(), frand() * 6.28f, (int)(frand() * 5)});
    for (auto& q : pxs) {
        float v = fmodf(q.v - t * q.sp, 1.f);
        if (v < 0) v += 1;
        float u = q.u + 0.012f * sinf(t * 0.4f + q.ph);
        float tw = 0.5f + 0.5f * sinf(t * (0.8f + q.sp * 30) + q.ph);  // scintille
        ImVec2 c(u * ds.x, v * ds.y);
        float s = q.sz * S;
        ImU32 col = lerp_col(IM_COL32(255, 255, 255, 255), vivid_col(q.ci, 255), 0.6f);
        dl->AddRectFilled(c - ImVec2(s, s), c + ImVec2(s, s), with_alpha(col, 0.05f + 0.16f * tw), 1 * S);
    }
    ImVec2 m = ImGui::GetIO().MousePos;
    if (ImGui::IsMousePosValid(&m)) {
        float mx = anim_to(ImGui::GetID("mx"), m.x, 5.f), my = anim_to(ImGui::GetID("my"), m.y, 5.f);
        draw_glow(dl, ImVec2(mx, my), 420 * S, IM_COL32(255, 255, 255, 20));
    }
}
static void add_log(const std::string& s) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    A->log.push_back(strf("[%02d:%02d:%02d] %s", st.wHour, st.wMinute, st.wSecond, s.c_str()));
    while (A->log.size() > 300) A->log.pop_front();
}
static void set_status(const std::string& s) { A->status = s; }

// empreinte de la liste de couleurs (dans l'ordre : le caractere 1, 2, 3...)
static std::string colors_hash(const std::vector<RGB>& c) {
    uint64_t h = 1469598103934665603ull;
    auto add = [&](uint8_t b) { h ^= b; h *= 1099511628211ull; };
    add((uint8_t)c.size());
    for (auto& x : c) { add(x[0]); add(x[1]); add(x[2]); }
    return strf("%016llx", (unsigned long long)h);
}
// la liste de l'appli n'est pas celle qui a ete mise dans le jeu en dernier
static bool colors_stale() { return !A->colors.empty() && colors_hash(A->colors) != A->importedHash; }

// ======================================================================== reglages (fichier a cote du .exe)
// la version test garde ses propres fichiers (elle reprend ceux de l'appli normale au premier lancement)
static std::wstring main_cfg_path() { return exe_dir() + L"\\cv2printer.json"; }
static std::wstring cfg_path() { return IS_TEST ? exe_dir() + L"\\cv2printer_test.json" : main_cfg_path(); }
// la derniere image ouverte est gardee ici, pour la retrouver au prochain lancement
static std::wstring main_last_image_path() { return exe_dir() + L"\\last_image.png"; }
static std::wstring last_image_path() { return IS_TEST ? exe_dir() + L"\\last_image_test.png" : main_last_image_path(); }
// les anciens noms (derniere_image.png) : encore lus au lancement, pour ne pas perdre la derniere image
static std::wstring old_last_image_path(bool test) { return exe_dir() + (test ? L"\\derniere_image_test.png" : L"\\derniere_image.png"); }
static bool g_selftest = false;  // pendant le test automatique : on n'ecrit pas dans les fichiers de l'utilisateur
static std::string g_restored;   // nom de l'image reprise au lancement (pour le test)

static void save_config() {
    JVal root = JVal::O();
    root.set("lang", JVal::S(g_lang ? "en" : "fr"));
    root.set("page", JVal::N(A->page));
    JVal enc = JVal::O();
    enc.set("w", JVal::N(A->W)); enc.set("h", JVal::N(A->H)); enc.set("colors", JVal::N(A->K));
    enc.set("bg", JVal::B(A->white)); enc.set("exact", JVal::B(A->exact)); enc.set("dominant", JVal::B(A->dominant));
    enc.set("last_image", JVal::S(A->hasImg ? A->imgName : ""));
    enc.set("rle", JVal::B(A->rle)); enc.set("rle_keep", JVal::B(A->rleKeep));
    enc.set("rle_auto", JVal::B(A->rleAuto));
    enc.set("canvas_on", JVal::B(A->canvasOn)); enc.set("canvas", JVal::N(A->canvasSize));
    enc.set("join_mode", JVal::N(A->joinMode));
    enc.set("rle_max", JVal::N(A->rleMax));
    root.set("enc", enc);
    JVal imp = JVal::O();
    imp.set("palette", JVal::S(A->palette));
    JVal st = JVal::A();
    for (auto& s : A->steps) st.a.push_back(step_to_json(s));
    imp.set("steps", st);
    imp.set("pause", JVal::N(A->pause));
    imp.set("countdown", JVal::N(A->countdown));
    imp.set("method", JVal::S(A->method ? "paste" : "type"));
    imp.set("imported", JVal::S(A->importedHash));
    root.set("import", imp);
    write_file(cfg_path(), json_write(root));
    A->dirtyCfg = false;
}

static void load_steps(const JVal* arr) {
    if (!arr || arr->t != JVal::Arr) return;
    std::vector<Step> v;
    for (auto& o : arr->a) { Step s; if (step_from_json(o, s)) v.push_back(s); }
    if (!v.empty()) A->steps = v;
}

static void load_config() {
    std::string txt;
    JVal root;
    A->steps = default_steps();
    if ((read_file(cfg_path(), txt) || (IS_TEST && read_file(main_cfg_path(), txt))) && json_parse(txt, root) && root.t == JVal::Obj) {
        g_lang = root.str("lang") == "en" ? 1 : 0;
        A->page = (Page)ImClamp((int)root.num("page", 0), 0, 2);
        auto read_enc = [](const JVal* e) {
            A->W = (int)e->num("w", 64); A->H = (int)e->num("h", 0); A->K = ImClamp((int)e->num("colors", 9), 1, ENC_MAX_COLORS);
            A->white = e->flag("bg", true); A->exact = e->flag("exact"); A->dominant = e->flag("dominant");
            A->rle = e->flag("rle", true); A->rleKeep = e->flag("rle_keep", false);
            A->rleAuto = e->flag("rle_auto", true);
            A->canvasOn = e->flag("canvas_on", true); A->canvasSize = ImClamp((int)e->num("canvas", 128), 4, 2048);
            {   // l'ancien reglage etait une case a cocher "join" : cochee = moyen 1
                double jm = e->num("join_mode", -1);
                A->joinMode = jm >= 0 ? ImClamp((int)jm, 0, 2) : (e->flag("join", true) ? 1 : 0);
            }
            A->rleMax = ImClamp((int)e->num("rle_max", 1000), 0, 1000);
        };
        if (auto e = root.get("enc")) {
            read_enc(e);
            A->imgName = e->str("last_image");
            // version normale, 1er lancement avec le canvas et la compression : elle reprend les reglages de la version test
            // (ceux du print qui a marche dans le jeu), mais garde sa derniere image
            std::string tt;
            JVal troot;
            if (!IS_TEST && !e->get("canvas_on") && read_file(exe_dir() + L"\\cv2printer_test.json", tt) && json_parse(tt, troot) && troot.t == JVal::Obj)
                if (auto te = troot.get("enc")) {
                    read_enc(te);
                    mark_dirty();   // enregistre tout de suite : ce n'est fait qu'une fois
                    toast(T("Réglages repris de la version test (le print qui a marché)", "Settings taken from the test version (the print that worked)"));
                }
        }
        if (auto i = root.get("import")) {
            strncpy_s(A->palette, i->str("palette").c_str(), _TRUNCATE);
            load_steps(i->get("steps"));
            A->pause = (float)i->num("pause", 0.25);
            A->countdown = (int)i->num("countdown", 5);
            A->method = i->str("method") == "paste" ? 1 : 0;
            A->importedHash = i->str("imported");
        }
        if (g_lang == 1 && !root.get("import")) A->steps = default_steps();
        return;
    }
    // premier lancement : on reprend les reglages de la version Python s'ils existent
    if (read_file(exe_dir() + L"\\import_couleurs.json", txt) && json_parse(txt, root) && root.t == JVal::Obj) {
        g_lang = root.str("lang") == "en" ? 1 : 0;
        strncpy_s(A->palette, root.str("palette").c_str(), _TRUNCATE);
        load_steps(root.get("steps"));
        A->pause = (float)root.num("pause", 0.25);
        A->countdown = (int)root.num("countdown", 5);
        std::string m = root.str("method");
        A->method = (m == "paste" || m.rfind("coll", 0) == 0) ? 1 : 0;
    }
    if (read_file(exe_dir() + L"\\cv2_app.json", txt) && json_parse(txt, root) && root.t == JVal::Obj) {
        if (auto e = root.get("enc")) {
            A->W = atoi(e->str("w", "64").c_str()); A->H = atoi(e->str("h", "0").c_str()); A->K = atoi(e->str("colors", "9").c_str());
            A->white = e->flag("bg", true); A->exact = e->flag("exact"); A->dominant = e->flag("dominant");
        }
    }
    if (A->W <= 0) A->W = 64;
    if (A->K <= 0) A->K = 9;
}

// ======================================================================== encodeur : calcul et sorties
static void set_image(const Img& im, const std::string& name, bool remember = true) {
    A->img = im;
    A->imgName = name;
    A->hasImg = true;
    A->dirtyEnc = true;
    A->encAt = 0;
    if (remember) toast(strf("%s %s", T("Image chargée :", "Image loaded:"), name.c_str()));
    if (remember && !g_selftest) {  // on la garde pour le prochain lancement
        save_png(last_image_path(), im);
        mark_dirty();
    }
}
// au lancement : reprend la derniere image (ses reglages sont deja lus dans cv2printer.json)
static void restore_last_image() {
    Img im;
    bool ok = load_image_file(last_image_path(), im) || load_image_file(old_last_image_path(IS_TEST), im);
    if (!ok && IS_TEST) ok = load_image_file(main_last_image_path(), im) || load_image_file(old_last_image_path(false), im);
    if (!ok) return;
    set_image(im, A->imgName.empty() ? T("dernière image", "last image") : A->imgName, false);
    g_restored = A->imgName;
    toast(strf("%s %s", T("Dernière image reprise :", "Last image restored:"), A->imgName.c_str()));
}
static void load_image_path(const std::wstring& path) {
    Img im;
    if (load_image_file(path, im)) {
        std::wstring n = path.substr(path.find_last_of(L"\\/") + 1);
        set_image(im, narrow(n));
        A->page = P_ENCODER;
        A->pageT0 = now();
    } else toast(T("Impossible de lire cette image.", "Can't read this image."));
}
static void paste_image() {
    Img im;
    std::wstring file;
    if (clipboard_image(im, file)) {
        if (!file.empty()) load_image_path(file);
        else set_image(im, T("image collée", "pasted image"));
    } else toast(T("Pas d'image dans le presse-papiers.", "No image in the clipboard."));
}

static void set_palette_text(const std::string& t);
// Le printer du jeu lit environ 300 caracteres par ligne (verifie sur un print : la ligne s'arrete au 300e caractere, puis il passe
// a la ligne suivante). On garde une marge : aucune ligne du texte ne depasse LINE_MAX_CHARS.
static const int LINE_MAX_CHARS = 280;
static const int PRINTER_READ_CHARS = 300;   // ce que le printer du jeu lit d'une ligne (environ)
// largeur du print (cases par ligne) : la taille du canvas avec Canvas complet, sinon la largeur de l'image
static int print_width() { return A->res.W; }
// les lignes a copier / enregistrer : compressees (si active), sinon normales
static bool rle_wanted() { return A->rle || A->needRle; }  // l'option "Compresser" est cochee (ou obligatoire : markers a 2 chiffres)
static bool use_rle() { return rle_wanted() && A->rleActive; }          // et le texte donne est bien le compresse
static std::string fmt_n(size_t n) {  // 65536 -> "65 536"
    std::string s = std::to_string(n), o;
    for (size_t i = 0; i < s.size(); i++) { if (i && (s.size() - i) % 3 == 0) o += ' '; o += s[i]; }
    return o;
}
static const std::vector<std::string>& out_rows() {
    if (use_rle() && !A->rleRows.empty()) return A->rleRows;
    return !A->plainRows.empty() ? A->plainRows : A->res.rows;
}
static std::string out_text() { return join_rows(out_rows()); }
// "Comme le printer" : le texte copie est relu comme le printer du jeu (300 caracteres par ligne au plus),
// puis redessine avec les couleurs de l'import. Rien ne vient de l'image : si le texte ou l'import a une erreur, elle se voit.
static const std::vector<RGB>& printer_colors() { return A->colors.empty() ? A->res.pal : A->colors; }
static std::string printer_key() { return colors_hash(printer_colors()) + (A->colors.empty() ? "p" : "i"); }
static void build_printer_view() {
    safe_release(A->prTex);
    A->prW = A->prH = 0;
    A->prCell.clear();
    A->prDiff = A->prBad = A->prCut = A->prNoColor = A->prColDiff = 0;
    A->prStop = false;
    A->prKey = printer_key();
    if (A->res.W == 0) return;
    PrinterRead pr = printer_read(out_text(), PRINTER_READ_CHARS);
    A->prPal = printer_colors();
    A->prFromImport = !A->colors.empty();
    A->prBad = pr.badPieces;
    A->prCut = pr.cutLines;
    A->prStop = pr.stop;
    // case par case : ce que le printer lit, compare au dessin voulu (les lignes avant compression)
    const auto& want = A->textRows;
    int wh = (int)want.size(), ww = 0;
    for (auto& r : want) ww = ImMax(ww, (int)r.size());
    for (int y = 0; y < ImMax(wh, pr.H); y++)
        for (int x = 0; x < ImMax(ww, pr.W); x++) {
            int a = (y < wh && x < (int)want[(size_t)y].size()) ? enc_index_of(want[(size_t)y][(size_t)x]) : -1;
            int b = (y < pr.H && x < pr.W) ? pr.cell[(size_t)y * pr.W + x] : -1;
            A->prDiff += a != b;
        }
    // les couleurs de l'import comparees a celles de l'image (meme ordre : 1, 2, 3...)
    if (A->prFromImport) {
        size_t n = ImMax(A->colors.size(), A->res.pal.size());
        for (size_t i = 0; i < n; i++)
            A->prColDiff += i >= A->colors.size() || i >= A->res.pal.size() || A->colors[i] != A->res.pal[i];
    }
    A->prW = pr.W;
    A->prH = pr.H;
    A->prCell = std::move(pr.cell);
    if (A->prW == 0 || A->prH == 0) return;
    int k = ImMax(1, 1024 / ImMax(A->prW, A->prH));
    int w = A->prW * k, h = A->prH * k;
    std::vector<uint8_t> px((size_t)w * h * 4, 255);
    for (int y = 0; y < A->prH; y++)
        for (int x = 0; x < A->prW; x++) {
            int v = A->prCell[(size_t)y * A->prW + x];
            uint8_t c[3] = {22, 22, 22};                                   // vide
            if (v >= 0 && v < (int)A->prPal.size()) { c[0] = A->prPal[(size_t)v][0]; c[1] = A->prPal[(size_t)v][1]; c[2] = A->prPal[(size_t)v][2]; }
            else if (v != -1) { c[0] = 255; c[1] = 0; c[2] = 255; A->prNoColor++; }  // illisible ou marker sans couleur : magenta
            for (int yy = 0; yy < k; yy++)
                for (int xx = 0; xx < k; xx++) {
                    uint8_t* q = &px[(((size_t)y * k + yy) * w + (size_t)x * k + xx) * 4];
                    q[0] = c[0]; q[1] = c[1]; q[2] = c[2];
                }
        }
    A->prTex = make_texture(px.data(), w, h);
}
static void run_encode() {
    A->dirtyEnc = false;
    if (!A->hasImg) return;
    A->res = encode_image(A->img, A->W, A->H, A->K, A->dominant, A->exact, A->white);
    if (A->canvasOn) pad_to_canvas(A->res, A->canvasSize, A->canvasSize);  // le texte couvre tout le canvas
    A->joinChanged = A->joinMode == 1 ? break_row_joins(A->res) : 0;     // moyen 1 : pas deux fois le meme marker a la coupure
    A->fitRows = A->fitPx = 0;
    update_vivid();
    safe_release(A->preview);
    if (A->res.W > 0) {
        // les lignes du texte, a partir du dessin (refait si une ligne trop longue a ete raccourcie)
        auto build_text = [&]() {
            A->rleRows.clear();
            A->rawLen = A->rleLen = 0;
            A->rleOk = false;
            // les lignes du texte : celles du dessin ; moyen 2 : une case en plus a droite des lignes a coupure a meme marker
            A->textRows = A->res.rows;
            // chaque ligne doit faire la largeur du print (taille du canvas) ; plus courte = le dernier morceau est rallonge
            A->fillCount = fill_short_rows(A->textRows, print_width());   // automatique
            if (A->joinMode == 2) A->joinChanged = add_clearance_cells(A->textRows, (int)A->res.pal.size());
            // les lignes du texte normal : un marker a 2 chiffres (apres le z) est ecrit en entier ("10")
            A->plainRows.clear();
            A->needRle = false;   // un marker a 2 chiffres : le texte normal serait illisible ("10" = "1" puis "0"), donc toujours compresse
            for (auto& r : A->textRows) {
                A->plainRows.push_back(enc_text_row(r));
                if (enc_has_wide(r)) A->needRle = true;
                if ((int)A->plainRows.back().size() > LINE_MAX_CHARS) A->needRle = true;  // ligne normale trop longue pour le jeu
            }
            // une suite plus longue que rleMax est coupee en morceaux (:7.20:7.7:)
            A->rleRows = rle_lines(A->textRows, IS_TEST && A->rleKeep, A->rleMax);   // "Garder la ligne normale" : version test seulement
            for (auto& r : A->plainRows) A->rawLen += r.size() + 1;
            for (auto& r : A->rleRows) A->rleLen += r.size() + 1;
        };
        build_text();
        {
            // une photo (beaucoup de pixels tous differents) devient PLUS LONGUE une fois compressee : dans ce cas on donne le texte normal.
            // Tout le texte reste dans le meme format (jamais un melange).
            // version officielle : pas cette option (enlevee a la demande), le texte reste toujours compresse
            A->rleActive = A->needRle || !(IS_TEST && A->rleAuto && A->rleLen >= A->rawLen);
            // le printer lit environ 300 caracteres par ligne : une ligne compressee plus longue est raccourcie (automatique)
            if (use_rle()) {
                int margin = A->joinMode == 2 ? 8 : 0;   // la case en plus (Case +) ajoute un morceau a la fin
                A->fitPx = fit_rows_to_limit(A->res, LINE_MAX_CHARS - margin, A->rleMax, &A->fitRows);
                if (A->fitPx > 0) { build_text(); A->rleActive = true; }
            }
            std::vector<std::string> back;  // on "decompresse" tout le texte : on doit retrouver exactement le dessin
            A->rleOk = rle_decode_lines(A->rleRows, 0, back) && back == A->textRows;
            // verification du texte donne : pour chaque ligne, on additionne les {Nombre} et on compare a la largeur du print,
            // et on compte ses caracteres (le printer n'en lit qu'environ 300)
            A->chkShort = A->chkLong = A->chkBad = A->chkChars = A->maxLine = 0;
            for (auto& ln : out_rows()) {
                int c = line_cells(ln);
                if (c < 0) A->chkBad++;
                else if (c < print_width()) A->chkShort++;
                else if (c > print_width()) A->chkLong++;
                A->maxLine = ImMax(A->maxLine, (int)ln.size());
                if ((int)ln.size() > LINE_MAX_CHARS) A->chkChars++;
            }
        }
        A->previewK = ImMax(1, 1024 / ImMax(A->res.W, A->res.H));
        Img pv = result_image(A->res, A->previewK, true);
        A->preview = make_texture(pv.px.data(), pv.w, pv.h);
        // l'apercu montre EXACTEMENT le texte que copie « Copier le texte » (tout, jusqu'a ./stop)
        A->textPreview = out_text();
        const auto& rows = out_rows();
        {   // le calcul de chaque ligne : tous les {Nombre} additionnes, pour pouvoir le refaire a la main
            std::string c = strf(T("Chaque ligne doit faire %d cases, et au plus %d caractères (le printer en lit environ 300).\n\n",
                                   "Each line must be %d cells, and at most %d characters (the printer reads about 300).\n\n"), print_width(), LINE_MAX_CHARS);
            int badLines = 0;
            for (size_t i = 0; i < rows.size(); i++) {
                const std::string& ln = rows[i];
                std::vector<int> nums;
                if (!ln.empty() && ln[0] == ':') {   // :{Marker}.{Nombre}: -> on garde les {Nombre}
                    for (size_t p = 1; p < ln.size();) {
                        size_t dot = ln.find('.', p), end = ln.find(':', p);
                        if (dot == std::string::npos || end == std::string::npos || dot > end) break;
                        nums.push_back(atoi(ln.c_str() + dot + 1));
                        p = end + 1;
                    }
                } else {                             // ligne normale : chaque suite de caracteres identiques
                    for (size_t p = 0; p < ln.size();) {
                        size_t q = p;
                        while (q < ln.size() && ln[q] == ln[p]) q++;
                        nums.push_back((int)(q - p));
                        p = q;
                    }
                }
                int tot = 0;
                c += strf(T("Ligne %d (%d car., %d morceaux) : ", "Line %d (%d chars, %d pieces): "), (int)i + 1, (int)ln.size(), (int)nums.size());
                for (size_t k = 0; k < nums.size(); k++) {
                    if (k) c += " + ";
                    c += std::to_string(nums[k]);
                    tot += nums[k];
                }
                c += strf(" = %d", tot);
                bool bad = false;
                if (tot != print_width()) { c += strf(T("   <- PAS %d", "   <- NOT %d"), print_width()); bad = true; }
                if ((int)ln.size() > LINE_MAX_CHARS) { c += T("   <- TROP DE CARACTÈRES", "   <- TOO MANY CHARACTERS"); bad = true; }
                badLines += bad;
                c += '\n';
            }
            c += badLines ? strf(T("\n%d ligne(s) fausse(s).", "\n%d wrong line(s)."), badLines) : strf(T("\nToutes les %d lignes sont bonnes.", "\nAll %d lines are right."), (int)rows.size());
            A->calcText = c;
        }
        // la liste de l'import suit toujours l'image encodee
        std::string hex = palette_hex(A->res);
        if (hex != A->palette) {
            bool wasFresh = !A->colors.empty() && !colors_stale();
            set_palette_text(hex);
            if (wasFresh && colors_stale())  // la liste du jeu n'est plus la bonne : on le dit tout de suite
                toast(T("Les couleurs ont changé : à réimporter dans le jeu", "The colors changed: import them again in the game"));
        }
    }
    build_printer_view();
    A->encDone = now();
    A->simOn = false;
}

static std::wstring base_name() {
    std::string n = A->imgName.empty() ? "dessin" : A->imgName;
    size_t d = n.find_last_of('.');
    if (d != std::string::npos) n = n.substr(0, d);
    for (auto& c : n) if (c == ' ') c = '_';
    return widen(strf("%s_%dx%d%s", n.c_str(), A->res.W, A->res.H, use_rle() ? "_compresse" : ""));
}
static bool need_result() {
    if (A->res.W == 0) { toast(T("Ouvre d'abord une image.", "Open an image first.")); return false; }
    return true;
}
static void set_palette_text(const std::string& t) {
    strncpy_s(A->palette, t.c_str(), _TRUNCATE);
    A->colors = parse_palette(A->palette);
    A->colorsChangedAt = now();
    mark_dirty();
}

// ======================================================================== import : actions
static int selected_or(int fallback) { return A->sel >= 0 && A->sel < (int)A->steps.size() ? A->sel : fallback; }
static void add_step(const Step& s) {
    int i = A->sel >= 0 && A->sel < (int)A->steps.size() ? A->sel + 1 : (int)A->steps.size();
    A->steps.insert(A->steps.begin() + i, s);
    A->sel = i;
    mark_dirty();
}
static void delete_step(int i) {
    if (i < 0 || i >= (int)A->steps.size()) return;
    A->undoStep = A->steps[i];
    A->undoIdx = i;
    A->hasUndo = true;
    std::string lbl = step_label(A->steps[i]);
    A->steps.erase(A->steps.begin() + i);
    A->sel = ImMin(i, (int)A->steps.size() - 1);
    if (A->capture == i) A->capture = -1;
    mark_dirty();
    toast(strf(T("Étape %d supprimée. Ctrl+Z pour la remettre.", "Step %d deleted. Ctrl+Z to undo."), i + 1));
    (void)lbl;
}
static void undo_delete() {
    if (!A->hasUndo) return;
    int i = ImMin(A->undoIdx, (int)A->steps.size());
    A->steps.insert(A->steps.begin() + i, A->undoStep);
    A->sel = i;
    A->hasUndo = false;
    mark_dirty();
    toast(strf(T("Étape %d remise.", "Step %d restored."), i + 1));
}
static void start_capture(int i) {
    A->capture = i;
    set_status(strf(T("Va dans le jeu, survole « %s » et appuie sur F8.", "Go in the game, hover « %s » and press F8."), A->steps[i].name.c_str()));
    toast(T("Survole l'endroit dans le jeu, puis appuie sur F8", "Hover the spot in the game, then press F8"));
}
static bool check_run(bool test, int& n, std::string& msg) {
    A->colors = parse_palette(A->palette);
    if (A->colors.empty()) { msg = T("Colle d'abord les couleurs (hex) dans la case 01.", "Paste the colors (hex) in box 01 first."); return false; }
    if (A->steps.empty()) { msg = T("Ajoute au moins une étape.", "Add at least one step."); return false; }
    std::string miss;
    for (size_t i = 0; i < A->steps.size(); i++)
        if (A->steps[i].type == ST_CLICK && !A->steps[i].hasPos) miss += (miss.empty() ? "" : ", ") + std::to_string(i + 1);
    if (!miss.empty()) { msg = strf(T("Il manque la position des étapes : %s.", "Missing position for steps: %s."), miss.c_str()); return false; }
    for (size_t i = 0; i < A->steps.size(); i++)
        if (A->steps[i].type == ST_KEY) {
            std::vector<WORD> v;
            std::string err;
            if (!parse_combo(A->steps[i].key, v, err)) { msg = strf(T("Étape %d : %s", "Step %d: %s"), (int)i + 1, err.c_str()); return false; }
        }
    n = test ? 1 : (int)A->colors.size();
    return true;
}
static void start_run(bool test, bool hotkey) {
    if (A->runner.running) return;
    int n = 0;
    std::string msg;
    if (!check_run(test, n, msg)) { set_status(msg); add_log(msg); toast(msg); return; }
    A->capture = -1;
    A->runHash = colors_hash(A->colors);                       // la liste qu'on est en train de mettre dans le jeu
    A->runAll = !test && n == (int)A->colors.size();           // seul un lancement complet la rend "a jour"
    if (hotkey) add_log(test ? T("Lancé avec F6 (couleur 1).", "Started with F6 (color 1).") : T("Lancé avec F7 (toutes les couleurs).", "Started with F7 (all colors)."));
    A->runner.start(A->steps, A->colors, n, A->pause, hotkey ? 0 : A->countdown, hotkey ? 0.4f : 0.f, A->method == 1, A->dry);
}

// ======================================================================== fenetre des clics a l'ecran
static HWND g_ov = nullptr;
static int g_ovDrag = -1;
static POINT g_ovLast{};
static RECT g_ovClose{};
static int g_vx = 0, g_vy = 0;
static const COLORREF OV_KEY = RGB(1, 2, 3);

static void overlay_close() {
    if (g_ov) { DestroyWindow(g_ov); g_ov = nullptr; }
}
static int overlay_hit(int x, int y) {  // x,y dans la fenetre
    for (int i = (int)A->steps.size() - 1; i >= 0; i--) {
        const Step& s = A->steps[i];
        if (s.type != ST_CLICK || !s.hasPos) continue;
        int cx = s.x - g_vx, cy = s.y - g_vy;
        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= 26 * 26) return i;
        if (x >= cx + 22 && x <= cx + 22 + 260 && y >= cy - 14 && y <= cy + 14) return i;
    }
    return -1;
}
static LRESULT CALLBACK overlay_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH key = CreateSolidBrush(OV_KEY);
        FillRect(dc, &rc, key);
        DeleteObject(key);
        SetBkMode(dc, TRANSPARENT);
        HFONT f = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HFONT of = (HFONT)SelectObject(dc, f);
        float pulse = 0.5f + 0.5f * sinf(GetTickCount() / 260.f);
        for (size_t i = 0; i < A->steps.size(); i++) {
            const Step& s = A->steps[i];
            if (s.type != ST_CLICK || !s.hasPos) continue;
            int cx = s.x - g_vx, cy = s.y - g_vy;
            int r = 18 + (int)(4 * pulse);
            HPEN pk = CreatePen(PS_SOLID, 7, RGB(0, 0, 0)), pw = CreatePen(PS_SOLID, 3, RGB(255, 255, 255));
            HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            SelectObject(dc, pk); Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
            SelectObject(dc, pw); Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
            HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
            SelectObject(dc, white);
            SelectObject(dc, pk);
            Ellipse(dc, cx - 6, cy - 6, cx + 6, cy + 6);
            SelectObject(dc, ob);
            DeleteObject(white); DeleteObject(pk); DeleteObject(pw);
            std::wstring t = widen(strf("%d · %s", (int)i + 1, s.name.c_str()));
            SIZE ts;
            GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &ts);
            RECT box{cx + 26, cy - ts.cy / 2 - 6, cx + 26 + ts.cx + 20, cy + ts.cy / 2 + 6};
            HBRUSH bb = CreateSolidBrush(RGB(14, 14, 14));
            FillRect(dc, &box, bb);
            DeleteObject(bb);
            FrameRect(dc, &box, (HBRUSH)GetStockObject(WHITE_BRUSH));
            SetTextColor(dc, RGB(245, 245, 245));
            TextOutW(dc, box.left + 10, box.top + 6, t.c_str(), (int)t.size());
        }
        std::wstring top = widen(T("Glisse un cercle pour déplacer le clic  ·  clic droit = supprimer  ·  clique ici ou Échap pour fermer",
                                   "Drag a circle to move the click  ·  right-click = delete  ·  click here or Esc to close"));
        SIZE ts;
        GetTextExtentPoint32W(dc, top.c_str(), (int)top.size(), &ts);
        int bx = (rc.right - ts.cx) / 2 - 20;
        g_ovClose = {bx, 24, bx + ts.cx + 40, 24 + ts.cy + 20};
        HBRUSH wb = CreateSolidBrush(RGB(245, 245, 245));
        FillRect(dc, &g_ovClose, wb);
        DeleteObject(wb);
        SetTextColor(dc, RGB(10, 10, 10));
        TextOutW(dc, bx + 20, 34, top.c_str(), (int)top.size());
        SelectObject(dc, of);
        DeleteObject(f);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(l), y = (short)HIWORD(l);
        POINT pt{x, y};
        if (PtInRect(&g_ovClose, pt)) { overlay_close(); return 0; }
        g_ovDrag = overlay_hit(x, y);
        if (g_ovDrag >= 0) { g_ovLast = pt; SetCapture(h); }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_ovDrag >= 0) {
            int x = (short)LOWORD(l), y = (short)HIWORD(l);
            A->steps[g_ovDrag].x += x - g_ovLast.x;
            A->steps[g_ovDrag].y += y - g_ovLast.y;
            g_ovLast = {x, y};
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_ovDrag >= 0) {
            ReleaseCapture();
            const Step& s = A->steps[g_ovDrag];
            toast(strf(T("« %s » déplacé en (%d, %d)", "« %s » moved to (%d, %d)"), s.name.c_str(), s.x, s.y));
            A->sel = g_ovDrag;
            g_ovDrag = -1;
            mark_dirty();
        }
        return 0;
    case WM_RBUTTONDOWN: {
        int i = overlay_hit((short)LOWORD(l), (short)HIWORD(l));
        if (i >= 0) { delete_step(i); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) overlay_close();
        return 0;
    case WM_DESTROY:
        if (g_ov == h) g_ov = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static void overlay_show() {
    bool any = false;
    for (auto& s : A->steps) if (s.type == ST_CLICK && s.hasPos) any = true;
    if (!any) { toast(T("Aucune position capturée pour l'instant.", "No position captured yet.")); return; }
    overlay_close();
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = overlay_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Cv2PrinterOverlay";
        wc.hCursor = LoadCursor(nullptr, IDC_SIZEALL);
        RegisterClassW(&wc);
        reg = true;
    }
    g_vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    g_vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    g_ov = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"Cv2PrinterOverlay", L"", WS_POPUP, g_vx, g_vy, vw, vh,
                           nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetLayeredWindowAttributes(g_ov, OV_KEY, 0, LWA_COLORKEY);
    ShowWindow(g_ov, SW_SHOW);
    SetForegroundWindow(g_ov);
    SetTimer(g_ov, 1, 40, nullptr);
    set_status(T("Glisse les cercles pour déplacer les clics. Échap ou F9 pour fermer.", "Drag the circles to move the clicks. Esc or F9 to close."));
}

// ======================================================================== menu de gauche
static float g_logoT0 = 0;  // quand le logo du menu commence a s'imprimer
// le logo : une grille 3x3 "imprimee" case par case, aux couleurs vives de l'image
static void draw_logo(ImDrawList* dl, ImVec2 c, float size, float t0, float alpha = 1.f) {
    static const int colored[9] = {1, 0, 1, 0, 1, 0, 1, 0, 1};
    float cell = size * 0.28f, gap = size * 0.08f;
    ImVec2 o = c - ImVec2(size, size) * 0.5f;
    float t = now();
    int ci = 0;
    for (int i = 0; i < 9; i++) {
        float k = ease_out_back((t - t0 - 0.25f - i * 0.09f) / 0.45f);  // les cases "s'impriment" une par une
        if (k <= 0) { if (colored[i]) ci++; continue; }
        // une vague passe sur la grille de temps en temps
        float wave = expf(-powf(fmodf(t * 0.35f, 3.f) * 4.f - (i % 3 + i / 3) * 0.8f, 2));
        ImVec2 p = o + ImVec2((i % 3) * (cell + gap), (i / 3) * (cell + gap)) - ImVec2(0, wave * cell * 0.18f);
        ImVec2 m = p + ImVec2(cell, cell) * 0.5f, hs = ImVec2(cell, cell) * 0.5f * (0.4f + 0.6f * k) * (1 + 0.1f * wave);
        ImU32 col = IM_COL32(40, 40, 40, 255);
        if (colored[i]) {
            col = anim_col(ImGui::GetID("logo") + ci * 8, lerp_col(vivid_col(ci, 255), IM_COL32(255, 255, 255, 255), A->vivid.empty() ? 0.f : 0.12f), 3.f);
            ci++;
            draw_glow(dl, m, cell * (1.3f + 0.5f * wave), with_alpha(col, (0.25f + 0.35f * wave) * alpha * clamp01(k)));
        }
        dl->AddRectFilled(m - hs, m + hs, with_alpha(col, clamp01(k) * alpha), 2.5f * S * size / (46 * S));
    }
}

// petites icones du menu
static void nav_icon(ImDrawList* dl, int i, ImVec2 c, float s, ImU32 col, float h) {
    if (i == 0) {  // encodeur : une mini grille de pixels
        float cs = s / 3.4f;
        for (int k = 0; k < 9; k++) {
            if (k == 1 || k == 3 || k == 5 || k == 7) continue;
            ImVec2 q = c + ImVec2((k % 3 - 1) * cs * 1.2f, (k / 3 - 1) * cs * 1.2f) - ImVec2(0, (k == 4 ? h * 2 * S : 0));
            dl->AddRectFilled(q - ImVec2(cs, cs) * 0.5f, q + ImVec2(cs, cs) * 0.5f, col, 1 * S);
        }
    } else if (i == 1) {  // import : une goutte de couleur
        float r = s * 0.34f;
        ImVec2 b = c + ImVec2(0, r * 0.45f);
        dl->PathArcTo(b, r, -IM_PI * 0.25f, IM_PI * 1.25f, 16);
        dl->PathLineTo(c - ImVec2(0, r * 1.45f + h * 1.5f * S));
        dl->PathFillConvex(col);
    } else {  // aide : un rond avec un point d'interrogation
        dl->AddCircle(c, s * 0.42f, col, 24, 1.6f * S);
        ImVec2 ts = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, "?");
        dl->AddText(F_SMALL, F_SMALL->FontSize, c - ts * 0.5f + ImVec2(0.5f * S, 0), col, "?");
    }
}

static void nav_panel(ImVec2 p, ImVec2 sz) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    glass_rect(dl, p, p + sz, 0.78f);
    float t = now();
    // anneau : un arc qui tourne avec une trainee lumineuse, un 2e arc fin en sens inverse
    ImVec2 c = p + ImVec2(sz.x / 2, 104 * S);
    float R = 66 * S;
    draw_glow(dl, c, R * 1.7f, with_alpha(anim_col(ImGui::GetID("ringglow"), vivid_col(0, 255), 2.f), 0.16f));
    dl->AddCircle(c, R, IM_COL32(255, 255, 255, 70), 64, 1.5f * S);
    dl->AddCircle(c, 54 * S, IM_COL32(255, 255, 255, 22), 64, 1.f * S);
    float a0 = t * 1.1f;
    for (int k = 0; k < 14; k++) {  // la trainee : des petits bouts de plus en plus transparents
        float f = k / 14.f;
        dl->PathArcTo(c, R, a0 - f * 1.4f, a0 - (f + 1 / 14.f) * 1.4f, 6);
        dl->PathStroke(IM_COL32(255, 255, 255, (int)(255 * (1 - f) * (1 - f))), 0, (4.f - 2.5f * f) * S);
    }
    ImVec2 head = c + ImVec2(cosf(a0), sinf(a0)) * R;
    draw_glow(dl, head, 22 * S, IM_COL32(255, 255, 255, 170));
    dl->AddCircleFilled(head, 3 * S, IM_COL32(255, 255, 255, 255));
    dl->PathArcTo(c, 54 * S, -t * 0.7f, -t * 0.7f + 0.7f, 16);
    dl->PathStroke(IM_COL32(255, 255, 255, 110), 0, 1.6f * S);
    draw_logo(dl, c, 46 * S, g_logoT0);
    auto centered = [&](ImFont* f, ImU32 col, const char* s, float y) {
        ImVec2 ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, s);
        dl->AddText(f, f->FontSize, ImVec2(p.x + (sz.x - ts.x) / 2, y), col, s);
    };
    centered(F_SMALL, C_TEXT, "L U N A    E N C O D E R", p.y + 186 * S);
    centered(F_BODY, C_MUTED, IS_TEST ? T("version test · compression", "test version · compression") : T("encodeur + couleurs", "encoder + colors"), p.y + 208 * S);
    dl->AddText(F_SMALL, F_SMALL->FontSize, p + ImVec2(26 * S, 258 * S), C_MUTED, T("MENU PRINCIPAL", "MAIN MENU"));

    const char* names[3] = {T("ENCODEUR", "ENCODER"), T("IMPORT DES COULEURS", "COLOR IMPORT"), T("AIDE", "HELP")};
    float y0 = p.y + 282 * S, rowH = 46 * S;
    // l'indicateur glisse avec un petit rebond ; il s'etire pendant qu'il bouge
    float sy = spring_to(ImGui::GetID("navy"), y0 + A->page * rowH, 190.f, 17.f);
    float target = y0 + A->page * rowH, lag = fabsf(target - sy);
    ImVec2 ha(p.x + 14 * S, sy - ImMin(lag * 0.15f, 8 * S)), hb(p.x + sz.x - 14 * S, sy + rowH - 6 * S + ImMin(lag * 0.15f, 8 * S));
    draw_glow(dl, ImVec2(ha.x - 30 * S, ha.y - 20 * S), ImVec2(hb.x + 10 * S, hb.y + 20 * S), IM_COL32(255, 255, 255, 18));
    dl->AddRectFilled(ha, hb, IM_COL32(255, 255, 255, 20), 8 * S);
    dl->AddRectFilledMultiColor(ha, ImVec2(ha.x + (hb.x - ha.x) * 0.6f, hb.y), IM_COL32(255, 255, 255, 22), IM_COL32(255, 255, 255, 0),
                                IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 22));
    float bh = 0.5f + 0.5f * sinf(t * 3);
    draw_glow(dl, ImVec2(ha.x + 1.5f * S, (ha.y + hb.y) / 2), (16 + 4 * bh) * S, IM_COL32(255, 255, 255, 120));
    dl->AddRectFilled(ImVec2(ha.x, ha.y + 10 * S), ImVec2(ha.x + 3 * S, hb.y - 10 * S), IM_COL32(255, 255, 255, 255), 2 * S);
    for (int i = 0; i < 3; i++) {
        ImVec2 a(p.x + 14 * S, y0 + i * rowH);
        ImVec2 bsz(sz.x - 28 * S, rowH - 6 * S);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        ImGuiID rid = ImGui::GetID("navr");
        if (ImGui::InvisibleButton("nav", bsz) && A->page != i) { A->page = (Page)i; A->pageT0 = now(); mark_dirty(); }
        if (ImGui::IsItemActivated()) ripple_start(rid);
        float h = anim_to(ImGui::GetID("navh"), ImGui::IsItemHovered() ? 1.f : 0.f);
        ImGui::PopID();
        bool on = A->page == i;
        if (h > 0.01f && !on) dl->AddRectFilled(a, a + bsz, IM_COL32(255, 255, 255, (int)(10 * h)), 8 * S);
        ripple_draw(dl, rid, a, a + bsz, IM_COL32(255, 255, 255, 50));
        ImU32 col = on ? C_TEXT : lerp_col(C_MUTED, C_TEXT, h);
        float ox = 18 * S + 5 * S * h;
        nav_icon(dl, i, a + ImVec2(ox + 7 * S, bsz.y / 2), 15 * S, col, h);
        dl->AddText(F_SMALL, F_SMALL->FontSize, a + ImVec2(ox + 26 * S, (bsz.y - F_SMALL->FontSize) / 2), col, names[i]);
        if (i == P_IMPORT && colors_stale()) {  // une pastille qui bat : les couleurs du jeu ne sont pas a jour
            float pl = 0.5f + 0.5f * sinf(t * 4);
            ImVec2 dp = a + ImVec2(bsz.x - 20 * S, bsz.y / 2);
            draw_glow(dl, dp, (12 + 5 * pl) * S, with_alpha(C_BAD, 0.75f));
            dl->AddCircleFilled(dp, 4 * S, C_BAD);
        }
    }

    // bas : raccourcis + langue
    float by = p.y + sz.y - 150 * S;
    dl->AddRectFilledMultiColor(ImVec2(p.x + 26 * S, by), ImVec2(p.x + sz.x / 2, by + 1 * S), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 40),
                                IM_COL32(255, 255, 255, 40), IM_COL32(255, 255, 255, 0));
    dl->AddRectFilledMultiColor(ImVec2(p.x + sz.x / 2, by), ImVec2(p.x + sz.x - 26 * S, by + 1 * S), IM_COL32(255, 255, 255, 40), IM_COL32(255, 255, 255, 0),
                                IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 40));
    dl->AddText(F_SMALL, F_SMALL->FontSize, ImVec2(p.x + 26 * S, by + 16 * S), C_MUTED, T("RACCOURCIS", "SHORTCUTS"));
    // les touches dessinees comme des petites touches de clavier
    auto keyrow = [&](float y, const char* k1, const char* l1, const char* k2, const char* l2) {
        float x = p.x + 26 * S;
        auto key = [&](const char* k, const char* l) {
            ImVec2 ks = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, k);
            ImVec2 ka(x, y), kb(x + ks.x + 12 * S, y + 20 * S);
            dl->AddRectFilled(ka + ImVec2(0, 2 * S), kb + ImVec2(0, 2 * S), IM_COL32(255, 255, 255, 14), 4 * S);
            dl->AddRectFilled(ka, kb, IM_COL32(255, 255, 255, 26), 4 * S);
            dl->AddRect(ka, kb, IM_COL32(255, 255, 255, 50), 4 * S);
            dl->AddText(F_SMALL, F_SMALL->FontSize, ka + ImVec2(6 * S, (20 * S - ks.y) / 2), C_TEXT, k);
            x = kb.x + 6 * S;
            dl->AddText(F_BODY, F_BODY->FontSize, ImVec2(x, y + (20 * S - F_BODY->FontSize) / 2), C_MUTED, l);
            x += F_BODY->CalcTextSizeA(F_BODY->FontSize, FLT_MAX, 0, l).x + 12 * S;
        };
        key(k1, l1);
        key(k2, l2);
    };
    keyrow(by + 38 * S, "F6", T("tester", "test"), "F7", T("lancer", "run"));
    keyrow(by + 64 * S, "F8", T("capturer", "capture"), "F9", T("arrêter", "stop"));
    // FR / EN avec une pastille qui glisse
    ImVec2 la(p.x + 26 * S, by + 100 * S), lsz(110 * S, 30 * S);
    dl->AddRectFilled(la, la + lsz, IM_COL32(255, 255, 255, 14), 15 * S);
    dl->AddRect(la, la + lsz, C_LINE, 15 * S);
    float kx = spring_to(ImGui::GetID("lang"), (float)g_lang, 260.f, 18.f);
    ImVec2 pa = la + ImVec2(3 * S + kx * (lsz.x / 2), 3 * S);
    draw_glow(dl, pa - ImVec2(10, 8) * S, pa + ImVec2(lsz.x / 2 + 4 * S, lsz.y + 2 * S), IM_COL32(255, 255, 255, 40));
    dl->AddRectFilled(pa, pa + ImVec2(lsz.x / 2 - 6 * S, lsz.y - 6 * S), IM_COL32(255, 255, 255, 255), 12 * S);
    for (int i = 0; i < 2; i++) {
        const char* s = i ? "EN" : "FR";
        ImVec2 ts = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, s);
        ImVec2 cpos = la + ImVec2(lsz.x / 4 + i * lsz.x / 2, lsz.y / 2) - ts * 0.5f;
        float on = clamp01(1 - fabsf(kx - i));
        dl->AddText(F_SMALL, F_SMALL->FontSize, cpos, lerp_col(C_MUTED, IM_COL32(0, 0, 0, 255), on), s);
        ImGui::SetCursorScreenPos(la + ImVec2(i * lsz.x / 2, 0));
        ImGui::PushID(100 + i);
        if (ImGui::InvisibleButton("lang", ImVec2(lsz.x / 2, lsz.y)) && g_lang != i) { g_lang = i; mark_dirty(); }
        ImGui::PopID();
    }
}

// ======================================================================== page Encodeur
static void stat_card(const char* id, const char* title, const std::string& value, const std::string& sub, ImU32 vcol, float bar, float h) {
    if (card_begin(id, ImVec2(0, h), 16)) {
        heading(title);
        text_col(F_BIG, vcol, value.c_str());
        muted(sub.c_str());
        if (bar >= 0) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x;
            float fb = anim_to(ImGui::GetID("bar"), clamp01(bar), 6.f);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p + ImVec2(0, 6 * S), p + ImVec2(w, 10 * S), IM_COL32(255, 255, 255, 20), 2 * S);
            dl->AddRectFilled(p + ImVec2(0, 6 * S), p + ImVec2(w * fb, 10 * S), bar > 1 ? C_BAD : IM_COL32(255, 255, 255, 230), 2 * S);
        }
    }
    card_end();
}

static void preview_area(ImVec2 size) {
    if (A->viewPrinter && A->res.W && printer_key() != A->prKey) build_printer_view();  // l'import a change : on redessine
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float t = now();
    dl->AddRectFilled(p, p + size, IM_COL32(0, 0, 0, 90), 12 * S);
    // grille de points tres discrete, comme un plateau d'impression
    for (float y = p.y + 14 * S; y < p.y + size.y - 6 * S; y += 22 * S)
        for (float x = p.x + 14 * S; x < p.x + size.x - 6 * S; x += 22 * S)
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 1.5f * S, y + 1.5f * S), IM_COL32(255, 255, 255, 16));
    dl->AddRect(p, p + size, C_LINE, 12 * S);
    ImGui::InvisibleButton("##preview", size);   // un bouton invisible : il recoit la molette et le glisser du zoom
    bool pvHov = ImGui::IsItemHovered(), pvAct = ImGui::IsItemActive();
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);   // la molette zoome l'apercu au lieu de faire defiler la page
    if (!A->preview || A->res.W == 0) {
        // zone vide : cadre en pointilles qui defile + une petite image en pixels qui s'imprime et flotte
        ImVec2 za = p + ImVec2(36, 30) * S, zb = p + size - ImVec2(36, 30) * S;
        dashed_rect(dl, za, zb, 10 * S, 8 * S, -t * 28 * S, IM_COL32(255, 255, 255, 60), 1.5f * S);
        static const char* art[7] = {"#########", "#.......#", "#.....o.#", "#.......#", "#..x....#", "#.xxx.x.#", "#########"};
        float u = 8 * S, bob = sinf(t * 2.f) * 5 * S;
        ImVec2 c = p + size * 0.5f - ImVec2(0, 40 * S - bob);
        ImVec2 o = c - ImVec2(9 * u, 7 * u) * 0.5f;
        draw_glow(dl, c, 90 * S, IM_COL32(255, 255, 255, 26));
        float cyc = fmodf(t, 5.f) / 3.f;  // l'icone se re-imprime toutes les 5 s
        int n = 0;
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 9; x++) {
                char ch = art[y][x];
                if (ch == '.') continue;
                float k = ease_out_back((cyc * 63 - n++) / 4.f);
                if (k <= 0) continue;
                ImU32 col = ch == '#' ? IM_COL32(255, 255, 255, 200) : (ch == 'o' ? vivid_col(1, 255) : vivid_col(0, 255));
                ImVec2 q = o + ImVec2(x * u, y * u) + ImVec2(u, u) * 0.5f, hs = ImVec2(u, u) * 0.42f * k;
                dl->AddRectFilled(q - hs, q + hs, col, 1 * S);
            }
        const char* a = T("AUCUNE IMAGE", "NO IMAGE");
        const char* b = T("Ouvre, colle (Ctrl+V) ou glisse une image sur la fenêtre.", "Open, paste (Ctrl+V) or drop an image on the window.");
        ImVec2 ta = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, a), tb = F_BODY->CalcTextSizeA(F_BODY->FontSize, FLT_MAX, 0, b);
        float pulse = 0.55f + 0.45f * sinf(t * 2.2f);
        dl->AddText(F_SMALL, F_SMALL->FontSize, p + ImVec2((size.x - ta.x) / 2, size.y / 2 + 22 * S), with_alpha(C_TEXT, pulse), a);
        dl->AddText(F_BODY, F_BODY->FontSize, p + ImVec2((size.x - tb.x) / 2, size.y / 2 + 44 * S), C_MUTED, b);
        return;
    }
    float pad = 34 * S;
    bool prv = A->viewPrinter && A->prTex && A->prW > 0 && A->prH > 0;   // "Comme le printer" : le texte copie relu
    int W = prv ? A->prW : A->res.W, H = prv ? A->prH : A->res.H;
    // couleur d'une case du dessin montre (faux = vide)
    auto cell_col = [&](int x, int y, ImU32& col) -> bool {
        if (prv) {
            int v = A->prCell[(size_t)y * W + x];
            if (v == -1) return false;
            if (v >= 0 && v < (int)A->prPal.size()) { const RGB& c = A->prPal[(size_t)v]; col = IM_COL32(c[0], c[1], c[2], 255); }
            else col = IM_COL32(255, 0, 255, 255);
            return true;
        }
        int v = A->res.grid[(size_t)y * W + x];
        if (!v) return false;
        const RGB& c = A->res.pal[(size_t)v - 1];
        col = IM_COL32(c[0], c[1], c[2], 255);
        return true;
    };
    // de la place en bas pour le texte : 2 lignes d'info pour "Comme le printer", la progression pendant "Voir le print"
    // (sinon le coin de l'image tombe sur le texte) ; la place change en douceur, l'image ne saute pas
    float padB = anim_to(ImGui::GetID("padB"), A->simOn ? 50 * S : (prv ? 62 * S : pad), 10.f);
    float sc0 = ImMin((size.x - 2 * pad) / W, (size.y - pad - padB) / H);   // l'image entiere
    ImVec2 actr = p + ImVec2(size.x * 0.5f, pad + (size.y - pad - padB) * 0.5f);   // centre de la zone de l'image
    // zoom : molette = zoom la ou est la souris, glisser (clic gauche) = se deplacer, double-clic = l'image entiere
    if (A->zoomW != W || A->zoomH != H) { A->zoom = 1; A->zoomOff = ImVec2(0, 0); A->zoomW = W; A->zoomH = H; }
    ImGuiIO& io = ImGui::GetIO();
    float zmax = ImMax(1.f, 48 * S / sc0);   // au plus : une case de 48 pixels
    if (pvHov && io.MouseWheel != 0) {
        float nz = ImClamp(A->zoom * powf(1.25f, io.MouseWheel), 1.f, zmax);
        float s0 = sc0 * A->zoom, s1 = sc0 * nz;
        ImVec2 a0 = actr - ImVec2((float)W, (float)H) * (s0 * 0.5f) + A->zoomOff;
        ImVec2 u = (io.MousePos - a0) / s0;   // le point du dessin sous la souris...
        A->zoomOff = io.MousePos - u * s1 - (actr - ImVec2((float)W, (float)H) * (s1 * 0.5f));   // ...y reste apres le zoom
        A->zoom = nz;
    }
    if (pvAct && A->zoom > 1.001f && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2 * S)) A->zoomOff += io.MouseDelta;
    if (pvHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { A->zoom = 1; A->zoomOff = ImVec2(0, 0); }
    bool zoomed = A->zoom > 1.001f;
    if (!zoomed) A->zoomOff = ImVec2(0, 0);
    if (zoomed && (pvHov || pvAct)) ImGui::SetMouseCursor(pvAct ? ImGuiMouseCursor_ResizeAll : ImGuiMouseCursor_Hand);
    float sc = sc0 * A->zoom;
    ImVec2 isz(W * sc, H * sc);
    // l'image couvre toujours le centre de la zone : on ne peut pas la perdre en la deplacant
    A->zoomOff.x = ImClamp(A->zoomOff.x, -isz.x * 0.5f, isz.x * 0.5f);
    A->zoomOff.y = ImClamp(A->zoomOff.y, -isz.y * 0.5f, isz.y * 0.5f);
    ImVec2 a = actr - isz * 0.5f + A->zoomOff, b = a + isz;
    // zoome : l'image reste dans sa zone, les textes du haut et du bas restent sur le fond sombre
    ImVec2 za = p + ImVec2(6 * S, 32 * S), zb = p + size - ImVec2(6 * S, (A->simOn || prv) ? padB - 2 * S : 6 * S);
    if (zoomed) dl->PushClipRect(za, zb, true);
    float simF = 0; int simRow = 0;   // "Voir le print" : avancement, pour la barre et le texte (dessines apres l'image)
    // l'image arrive avec un petit rebond apres chaque calcul
    float kin = ease_out_back((t - A->encDone) / 0.55f);
    ImVec2 ctr = (a + b) * 0.5f;
    float scl = 0.9f + 0.1f * kin;
    ImVec2 da = ctr + (a - ctr) * scl, db = ctr + (b - ctr) * scl;
    // halo de la couleur principale de l'image, qui respire
    float br = 0.5f + 0.5f * sinf(t * 1.3f);
    ImU32 gl = anim_col(ImGui::GetID("pvglow"), vivid_col(0, 255), 3.f);
    draw_glow(dl, a - isz * 0.32f, b + isz * 0.32f, with_alpha(gl, 0.16f + 0.08f * br));
    // coins de reperes, comme sur un plateau d'impression (ils arrivent de l'exterieur)
    float g = 10 * S + (1 - clamp01(kin)) * 18 * S, L = 14 * S + 3 * S * br;
    ImU32 cc = IM_COL32(255, 255, 255, (int)(110 + 60 * br));
    dl->AddLine(a - ImVec2(g, g), a - ImVec2(g - L, g), cc, 1.5f * S); dl->AddLine(a - ImVec2(g, g), a - ImVec2(g, g - L), cc, 1.5f * S);
    dl->AddLine(ImVec2(b.x + g, a.y - g), ImVec2(b.x + g - L, a.y - g), cc, 1.5f * S); dl->AddLine(ImVec2(b.x + g, a.y - g), ImVec2(b.x + g, a.y - g + L), cc, 1.5f * S);
    dl->AddLine(ImVec2(a.x - g, b.y + g), ImVec2(a.x - g + L, b.y + g), cc, 1.5f * S); dl->AddLine(ImVec2(a.x - g, b.y + g), ImVec2(a.x - g, b.y + g - L), cc, 1.5f * S);
    dl->AddLine(b + ImVec2(g, g), b + ImVec2(g - L, g), cc, 1.5f * S); dl->AddLine(b + ImVec2(g, g), b + ImVec2(g, g - L), cc, 1.5f * S);

    ImTextureID tx = tex_id(prv ? A->prTex : A->preview);
    if (zoomed) dl->AddCallback(cb_sharp_pixels, nullptr);   // cases nettes
    if (A->simOn) {
        // "Voir le print" : une tete d'impression dessine chaque ligne de gauche a droite, avec des etincelles
        float dur = ImClamp(H * 0.05f, 5.f, 14.f);
        float f = clamp01((t - A->simT0) / dur);
        float rf = f * H;
        int row = ImMin((int)rf, H);
        float frac = rf - row, rh = isz.y / H;
        dl->AddImage(tx, a, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 26));  // le dessin en fantome
        if (row > 0) dl->AddImage(tx, a, ImVec2(b.x, a.y + row * rh), ImVec2(0, 0), ImVec2(1, (float)row / H));
        if (row < H) {
            float y0 = a.y + row * rh, hx = a.x + isz.x * frac;
            dl->AddImage(tx, ImVec2(a.x, y0), ImVec2(hx, y0 + rh), ImVec2(0, (float)row / H), ImVec2(frac, (float)(row + 1) / H));
            // lueur sur les lignes qui viennent d'etre faites + les rails du chariot
            dl->AddRectFilledMultiColor(ImVec2(a.x, ImMax(a.y, y0 - 36 * S)), ImVec2(b.x, y0), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0),
                                        IM_COL32(255, 255, 255, 30), IM_COL32(255, 255, 255, 30));
            dl->AddLine(ImVec2(a.x - 14 * S, y0 + rh / 2), ImVec2(b.x + 14 * S, y0 + rh / 2), IM_COL32(255, 255, 255, 70), 1 * S);
            dl->AddLine(ImVec2(hx, a.y - 14 * S), ImVec2(hx, b.y + 14 * S), IM_COL32(255, 255, 255, 30), 1 * S);
            int px = ImClamp((int)(frac * W), 0, W - 1);
            ImU32 hc = IM_COL32(255, 255, 255, 255);
            bool v = cell_col(px, row, hc);
            ImVec2 hp(hx, y0 + rh / 2);
            draw_glow(dl, hp, (v ? 38.f : 20.f) * S, with_alpha(hc, v ? 0.95f : 0.45f));
            dl->AddCircle(hp, 8 * S, IM_COL32(255, 255, 255, 150), 20, 1.2f * S);
            dl->AddCircleFilled(hp, 3.5f * S, IM_COL32(255, 255, 255, 255));
            if (v) particle_emit(hp, lerp_col(hc, IM_COL32(255, 255, 255, 255), 0.2f), 2, 170 * S);
        } else {  // fini : un flash
            float fl = clamp01(1 - (t - A->simT0 - dur) / 0.7f);
            draw_glow(dl, a - isz * 0.15f, b + isz * 0.15f, IM_COL32(255, 255, 255, (int)(90 * fl)));
        }
        simF = f; simRow = row;
        if (f >= 1 && t - A->simT0 > dur + 1.5f) A->simOn = false;
    } else {
        dl->AddImage(tx, da, db, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(255 * clamp01((t - A->encDone) / 0.25f))));
        // tete d'impression qui balaie le dessin apres chaque calcul
        float k = (t - A->encDone) / 0.9f;
        if (k >= 0 && k <= 1) {
            float e = ease_out(k), yy = a.y + isz.y * e, al = (k < 0.12f ? k / 0.12f : 1) * (k > 0.85f ? (1 - k) / 0.15f : 1);
            dl->AddRectFilledMultiColor(ImVec2(a.x - 12 * S, yy - 46 * S), ImVec2(b.x + 12 * S, yy), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0),
                                        IM_COL32(255, 255, 255, (int)(46 * al)), IM_COL32(255, 255, 255, (int)(46 * al)));
            dl->AddLine(ImVec2(a.x - 12 * S, yy), ImVec2(b.x + 12 * S, yy), IM_COL32(255, 255, 255, (int)(255 * al)), 2 * S);
            draw_glow(dl, ImVec2(a.x - 30 * S, yy - 12 * S), ImVec2(b.x + 30 * S, yy + 12 * S), IM_COL32(255, 255, 255, (int)(60 * al)));
        }
    }
    if (zoomed) {
        dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);   // retour au lissage normal pour le reste
        // assez gros : une grille fine entre les cases, pour les compter (seulement la partie visible)
        if (sc >= 10 * S) {
            int x0 = ImMax(0, (int)((za.x - a.x) / sc)), x1 = ImMin(W, (int)((zb.x - a.x) / sc) + 1);
            int y0 = ImMax(0, (int)((za.y - a.y) / sc)), y1 = ImMin(H, (int)((zb.y - a.y) / sc) + 1);
            ImU32 gc = IM_COL32(0, 0, 0, (int)(70 * clamp01((sc - 10 * S) / (8 * S))));
            for (int x = x0; x <= x1; x++) dl->AddLine(ImVec2(a.x + x * sc, a.y + y0 * sc), ImVec2(a.x + x * sc, a.y + y1 * sc), gc, 1);
            for (int y = y0; y <= y1; y++) dl->AddLine(ImVec2(a.x + x0 * sc, a.y + y * sc), ImVec2(a.x + x1 * sc, a.y + y * sc), gc, 1);
        }
        dl->PopClipRect();
        dl->PushClipRect(p, p + size, true);   // le reste (reperes, textes) : dans l'apercu
    }
    if (A->simOn || simF >= 1) {
        // barre de progression en bas de l'apercu
        ImVec2 pa(p.x + 16 * S, p.y + size.y - 10 * S);
        float pw = size.x - 32 * S;
        dl->AddRectFilled(pa, pa + ImVec2(pw, 3 * S), IM_COL32(255, 255, 255, 25), 2 * S);
        dl->AddRectFilled(pa, pa + ImVec2(pw * simF, 3 * S), IM_COL32(255, 255, 255, 220), 2 * S);
        draw_glow(dl, pa + ImVec2(pw * simF, 1.5f * S), 12 * S, IM_COL32(255, 255, 255, 160));
        // largeur fixe (police mono) : le texte ne bouge plus quand les nombres gagnent un chiffre
        int nd = (int)std::to_string(H).size();
        std::string info = simF >= 1 ? T("Fini !", "Done!") : strf("%s %*d / %d  ·  %3d %%", T("Ligne", "Line"), nd, simRow, H, (int)(simF * 100));
        dl->AddText(F_MONO, F_MONO->FontSize, p + ImVec2(16 * S, size.y - 32 * S), C_TEXT, info.c_str());
    }
    dl->PushClipRect(zoomed ? za : p, zoomed ? zb : p + size, true);   // zoome : les etincelles restent sur l'image
    particles_draw(dl);
    dl->PopClipRect();
    // repere du premier pixel : une fine ligne lumineuse, un viseur autour du pixel et une etiquette a gauche
    // (zoome : seulement si le pixel est dans la partie visible)
    ImVec2 fpc = a + ImVec2(A->res.firstX + 0.5f, A->res.firstY + 0.5f) * sc;
    if (A->res.firstY >= 0 && (!zoomed || (fpc.x >= za.x && fpc.y >= za.y && fpc.x < zb.x && fpc.y < zb.y))) {
        float tt = now();
        float ka = clamp01(ease_out_back((tt - A->encDone - 0.25f) / 0.5f));  // il arrive apres l'image
        float kb2 = ease_out_back((tt - A->encDone - 0.25f) / 0.5f);
        float fy = a.y + (A->res.firstY + 0.5f) * sc;
        ImVec2 pc(a.x + (A->res.firstX + 0.5f) * sc, fy);
        int v = A->res.grid[(size_t)A->res.firstY * A->res.W + A->res.firstX];
        ImU32 pcol = IM_COL32(255, 255, 255, 255);
        if (v > 0 && v <= (int)A->res.pal.size()) { const RGB& c = A->res.pal[v - 1]; pcol = IM_COL32(c[0], c[1], c[2], 255); }
        // la ligne : fine, blanche, qui s'efface aux deux bouts
        float x0 = a.x - 14 * S, x1 = b.x + 14 * S, lh = 0.6f * S;
        float m0 = x0 + (x1 - x0) * 0.12f, m1 = x1 - (x1 - x0) * 0.12f;
        ImU32 lc = IM_COL32(255, 255, 255, (int)(140 * ka)), lz = IM_COL32(255, 255, 255, 0);
        dl->AddRectFilledMultiColor(ImVec2(x0, fy - lh), ImVec2(m0, fy + lh), lz, lc, lc, lz);
        dl->AddRectFilled(ImVec2(m0, fy - lh), ImVec2(m1, fy + lh), lc);
        dl->AddRectFilledMultiColor(ImVec2(m1, fy - lh), ImVec2(x1, fy + lh), lc, lz, lz, lc);
        // une petite lumiere glisse le long de la ligne jusqu'au pixel
        float run = fmodf(tt * 0.55f, 1.f);
        draw_glow(dl, ImVec2(ImLerp(x0, pc.x, ease_in_out(run)), fy), 16 * S, IM_COL32(255, 255, 255, (int)(190 * sinf(run * IM_PI) * ka)));
        // viseur : 4 coins autour du pixel qui respirent, avec un halo de sa couleur
        float br = 0.5f + 0.5f * sinf(tt * 3.5f);
        float r = (ImMax(sc * 0.5f, 3 * S) + 6 * S + 2.5f * S * br) * (0.6f + 0.4f * kb2), L = 5 * S;
        draw_glow(dl, pc, r * 3.4f, with_alpha(pcol, (0.45f + 0.2f * br) * ka));
        ImU32 vc = IM_COL32(255, 255, 255, (int)(245 * ka));
        for (int k = 0; k < 4; k++) {
            float sx = (k & 1) ? 1.f : -1.f, sy = (k & 2) ? 1.f : -1.f;
            ImVec2 cn = pc + ImVec2(sx * r, sy * r);
            dl->AddLine(cn, cn - ImVec2(sx * L, 0), vc, 1.6f * S);
            dl->AddLine(cn, cn - ImVec2(0, sy * L), vc, 1.6f * S);
        }
        dl->AddCircleFilled(pc, 1.6f * S, vc);
        // etiquette arrondie : [couleur du pixel] 1ER PIXEL  LIGNE 57
        std::string l0 = upper(T("1er pixel", "1st pixel")), l1 = strf("%s %d", upper(T("Ligne", "Line")).c_str(), A->res.firstY);
        ImVec2 t0 = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, l0.c_str()), t1 = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, l1.c_str());
        float ph = 26 * S, pw = 12 * S + 10 * S + 8 * S + t0.x + 8 * S + t1.x + 13 * S;
        bool left = a.x - 22 * S - pw >= p.x + 10 * S;  // a gauche du dessin s'il y a la place, sinon au-dessus de la ligne
        ImVec2 lp = left ? ImVec2(a.x - 22 * S - pw, fy - ph / 2) : ImVec2(ImMax(p.x + 10 * S, a.x), fy - ph - 10 * S);
        lp.y = ImClamp(lp.y, p.y + 8 * S, p.y + size.y - ph - 8 * S);
        lp.x -= (1 - kb2) * 24 * S;
        draw_glow(dl, lp - ImVec2(16, 14) * S, lp + ImVec2(pw, ph) + ImVec2(16, 14) * S, IM_COL32(0, 0, 0, (int)(190 * ka)));
        dl->AddRectFilled(lp, lp + ImVec2(pw, ph), IM_COL32(20, 20, 20, (int)(240 * ka)), ph / 2);
        dl->AddRect(lp, lp + ImVec2(pw, ph), IM_COL32(255, 255, 255, (int)(55 * ka)), ph / 2);
        ImVec2 sq = lp + ImVec2(12 * S, (ph - 10 * S) / 2);
        draw_glow(dl, sq + ImVec2(5, 5) * S, 12 * S, with_alpha(pcol, 0.6f * ka));
        dl->AddRectFilled(sq, sq + ImVec2(10, 10) * S, with_alpha(pcol, ka), 2.5f * S);
        dl->AddRect(sq, sq + ImVec2(10, 10) * S, IM_COL32(255, 255, 255, (int)(80 * ka)), 2.5f * S);
        float tx = sq.x + 18 * S;
        dl->AddText(F_SMALL, F_SMALL->FontSize, ImVec2(tx, lp.y + (ph - t0.y) / 2), with_alpha(C_MUTED, ka), l0.c_str());
        dl->AddText(F_SMALL, F_SMALL->FontSize, ImVec2(tx + t0.x + 8 * S, lp.y + (ph - t1.y) / 2), with_alpha(C_TEXT, ka), l1.c_str());
        if (left) {  // un petit trait relie l'etiquette a la ligne
            dl->AddLine(ImVec2(lp.x + pw, fy), ImVec2(x0, fy), IM_COL32(255, 255, 255, (int)(60 * ka)), 1 * S);
            dl->AddCircleFilled(ImVec2(lp.x + pw, fy), 2 * S, IM_COL32(255, 255, 255, (int)(160 * ka)));
        }
    }
    // "Comme le printer" : d'ou vient le dessin, et ce qui ne va pas
    if (prv && !A->simOn) {
        std::string l0 = A->prFromImport ? T("COMME LE PRINTER  ·  texte copié relu (300 car. par ligne) + couleurs de l'import",
                                             "LIKE THE PRINTER  ·  copied text read back (300 chars per line) + import colors")
                                         : T("COMME LE PRINTER  ·  texte copié relu (300 car. par ligne)  ·  import vide : couleurs de l'image",
                                             "LIKE THE PRINTER  ·  copied text read back (300 chars per line)  ·  import empty: image colors");
        std::vector<std::string> bad;
        if (A->prDiff) bad.push_back(strf(T("%s cases différentes", "%s cells differ"), fmt_n(A->prDiff).c_str()));
        if (A->prBad) bad.push_back(strf(T("%d morceaux illisibles", "%d unreadable pieces"), A->prBad));
        if (A->prCut) bad.push_back(strf(T("%d lignes coupées", "%d lines cut"), A->prCut));
        if (A->prNoColor) bad.push_back(strf(T("%s cases sans couleur", "%s cells without a color"), fmt_n(A->prNoColor).c_str()));
        if (A->prColDiff) bad.push_back(strf(T("%d couleurs de l'import changées", "%d import colors changed"), A->prColDiff));
        if (!A->prStop) bad.push_back(T("pas de ./stop", "no ./stop"));
        std::string l1;
        for (size_t i = 0; i < bad.size(); i++) { if (i) l1 += "  ·  "; l1 += bad[i]; }
        if (bad.empty()) l1 = strf(T("Identique au dessin : %d lignes de %d cases, toutes les couleurs à leur place", "Same as the drawing: %d lines of %d cells, every color in place"), H, W);
        if (colors_stale()) l1 += T("  ·  pas encore importées dans le jeu", "  ·  not imported in the game yet");
        ImVec2 ta = p + ImVec2(16 * S, size.y - 52 * S), tb = p + ImVec2(16 * S, size.y - 32 * S);
        dl->AddText(F_SMALL, F_SMALL->FontSize, ta, C_MUTED, l0.c_str());
        ImFont* f1 = F_MONO;   // trop long pour la largeur : plus petit
        if (f1->CalcTextSizeA(f1->FontSize, FLT_MAX, 0, l1.c_str()).x > size.x - 32 * S) f1 = F_SMALL;
        dl->PushClipRect(p, p + size, true);
        dl->AddText(f1, f1->FontSize, tb, bad.empty() ? C_TEXT : C_BAD, l1.c_str());
        dl->PopClipRect();
    }
    // survol : colonne, ligne, caractere
    ImVec2 m = ImGui::GetIO().MousePos;
    bool inZone = !zoomed || (m.x >= za.x && m.y >= za.y && m.x < zb.x && m.y < zb.y);   // zoome : seulement la partie visible
    if (pvHov && inZone && m.x >= a.x && m.y >= a.y && m.x < b.x && m.y < b.y) {
        int x = (int)((m.x - a.x) / sc), y = (int)((m.y - a.y) / sc);
        x = ImClamp(x, 0, W - 1);
        y = ImClamp(y, 0, H - 1);
        ImVec2 c0 = a + ImVec2(x * sc, y * sc);
        ImVec2 ha = zoomed ? ImMax(a, za) : a, hb = zoomed ? ImMin(b, zb) : b;   // la croix reste dans l'image visible
        dl->AddLine(ImVec2(c0.x + sc / 2, ha.y), ImVec2(c0.x + sc / 2, hb.y), IM_COL32(255, 255, 255, 60));
        dl->AddLine(ImVec2(ha.x, c0.y + sc / 2), ImVec2(hb.x, c0.y + sc / 2), IM_COL32(255, 255, 255, 60));
        dl->AddRect(c0 - ImVec2(1, 1), c0 + ImVec2(sc, sc) + ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 0, 0, 1.5f * S);
        int v;   // numero du marker (0 vide, -1 illisible)
        if (prv) { int c = A->prCell[(size_t)y * W + x]; v = c >= 0 ? c + 1 : (c == -1 ? 0 : -1); }
        else v = A->res.grid[(size_t)y * W + x];
        std::string code = v > 0 ? enc_codes()[(size_t)v - 1] : (v == 0 ? "0" : "?");
        // largeur fixe (police mono) : le texte ne bouge plus quand la souris passe de 9 a 10 ou de 99 a 100
        int ndx = (int)std::to_string(W - 1).size(), ndy = (int)std::to_string(H - 1).size();
        std::string info = strf("%s %*d  ·  %s %*d  ·  %s %-2s  ·  %s %d", T("Colonne", "Column"), ndx, x, T("Ligne", "Line"), ndy, y,
                                T("caractère", "char"), code.c_str(), "marker", v);
        dl->AddText(F_MONO, F_MONO->FontSize, p + ImVec2(16 * S, 12 * S), C_TEXT, info.c_str());
    }
    // en haut a droite : le niveau de zoom, ou (au survol) comment zoomer
    if (zoomed || pvHov) {
        std::string zn = strf("%.1f", A->zoom);
        if (!g_lang) std::replace(zn.begin(), zn.end(), '.', ',');
        std::string zl = zoomed ? strf("Zoom ×%s  ·  %s", zn.c_str(), T("double-clic : image entière", "double-click: whole image"))
                                : std::string(T("Molette : zoom", "Wheel: zoom"));
        ImVec2 zs = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, zl.c_str());
        dl->AddText(F_SMALL, F_SMALL->FontSize, p + ImVec2(size.x - 16 * S - zs.x, 14 * S), zoomed ? C_TEXT : C_MUTED, zl.c_str());
    }
    if (zoomed) dl->PopClipRect();
}

static void page_encoder() {
    float leftW = 316 * S;
    ImGui::BeginGroup();
    if (card_begin("enc_left", ImVec2(leftW, 0), 20)) {
        heading(T("01   Image", "01   Image"));
        ImGui::Dummy(ImVec2(0, 2 * S));
        bool bOpen = button(T("Ouvrir…##open", "Open…##open"), true); hint("Ouvre une image (png, jpg...) depuis ton PC.", "Opens an image (png, jpg...) from your PC."); if (bOpen) { auto f = open_dialog(g_hwnd); if (!f.empty()) load_image_path(f); }
        ImGui::SameLine();
        bool bPaste = button(T("Coller (Ctrl+V)##paste", "Paste (Ctrl+V)##paste")); hint("Colle une image copiee (capture d'ecran...). Ctrl+V fait pareil.", "Pastes a copied image (screenshot...). Ctrl+V does the same."); if (bPaste) paste_image();
        if (A->hasImg) muted(strf("%s  ·  %d × %d px", A->imgName.c_str(), A->img.w, A->img.h).c_str(), leftW - 40 * S);
        else muted(T("ou glisse une image sur la fenêtre", "or drop an image on the window"));
        ImGui::Dummy(ImVec2(0, 8 * S));

        heading(T("02   Taille", "02   Size"));
        const int sizes[6] = {40, 50, 64, 128, 256, 512};
        float cw = (ImGui::GetContentRegionAvail().x - 2 * 8 * S) / 3;
        for (int i = 0; i < 6; i++) {
            if (i % 3) ImGui::SameLine(0, 8 * S);
            char b[16];
            snprintf(b, sizeof(b), "%d", sizes[i]);
            bool pc = chip(b, A->W == sizes[i] && A->H == sizes[i], cw); hint("Taille du dessin en carre (pixels).", "Drawing size as a square (pixels)."); if (pc) { A->W = A->H = sizes[i]; A->dirtyEnc = true; A->encAt = now() + 0.05f; mark_dirty(); }
        }
        ImGui::Dummy(ImVec2(0, 2 * S));
        float half = (ImGui::GetContentRegionAvail().x - 10 * S) / 2;
        muted(T("Largeur", "Width")); ImGui::SameLine(half + 10 * S + ImGui::GetStyle().WindowPadding.x); muted(T("Hauteur (0 = auto)", "Height (0 = auto)"));
        ImGui::SetNextItemWidth(half);
        if (ImGui::InputInt("##w", &A->W, 0, 0)) { A->W = ImClamp(A->W, 4, 2048); A->dirtyEnc = true; A->encAt = now() + 0.25f; mark_dirty(); }
        hint("Largeur du dessin en pixels.", "Drawing width in pixels.");
        ImGui::SameLine(0, 10 * S);
        ImGui::SetNextItemWidth(half);
        if (ImGui::InputInt("##h", &A->H, 0, 0)) { A->H = ImClamp(A->H, 0, 2048); A->dirtyEnc = true; A->encAt = now() + 0.25f; mark_dirty(); }
        hint("Hauteur du dessin en pixels. 0 = automatique, selon les proportions de l'image.", "Drawing height in pixels. 0 = automatic, from the image proportions.");
        ImGui::Dummy(ImVec2(0, 8 * S));

        heading(T("03   Couleurs", "03   Colors"));
        muted(strf(T("Nombre de couleurs (1 par marker, max %d)", "Number of colors (1 per marker, max %d)"), ENC_MAX_COLORS).c_str());
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##k", &A->K, 1, ENC_MAX_COLORS)) { A->dirtyEnc = true; A->encAt = now() + 0.2f; mark_dirty(); }
        hint("Nombre de couleurs (1 par marker, 120 maximum : 1-9, A-Z, a-z, puis 10 a 68). Plus il y en a, plus l'image est fidele.\nAu-dela de 61, les markers ont 2 chiffres : le texte est alors toujours compresse.", "Number of colours (1 per marker, 120 max: 1-9, A-Z, a-z, then 10 to 68). More colours means a more faithful image.\nAbove 61, markers have 2 digits: the text is then always compressed.");
        bool ch = false;
        ch |= toggle(T("Fond = vide (0)##w", "Background = empty (0)##w"), &A->white);
        hint("Retire la couleur du fond (detectee sur les bords) : elle devient 0, donc rien n'est dessine.", "Removes the background colour (found on the edges): it becomes 0, so nothing is drawn.");
        if (A->white && A->res.W > 0) {
            if (A->res.hasBg) {
                // petite case de la couleur du fond trouvee
                ImVec2 q = ImGui::GetCursorScreenPos();
                float s = ImGui::GetTextLineHeight();
                ImGui::GetWindowDrawList()->AddRectFilled(q, q + ImVec2(s, s), IM_COL32(A->res.bg[0], A->res.bg[1], A->res.bg[2], 255), 3 * S);
                ImGui::GetWindowDrawList()->AddRect(q, q + ImVec2(s, s), IM_COL32(255, 255, 255, 60), 3 * S);
                ImGui::Dummy(ImVec2(s, s));
                ImGui::SameLine(0, 8 * S);
                muted(strf(T("fond trouvé #%02X%02X%02X → 0", "background found #%02X%02X%02X → 0"), A->res.bg[0], A->res.bg[1], A->res.bg[2]).c_str());
            } else
                muted(T("pas de couleur de fond trouvée", "no background color found"));
        }
        ch |= toggle(T("Toutes les couleurs exactes##x", "All exact colors##x"), &A->exact);
        hint("Garde exactement les couleurs de l'image, sans les melanger. Utile si l'image en a peu.", "Keeps the exact colours of the image, without mixing them. Useful when it has few colours.");
        ch |= toggle(T("Couleurs de base##d", "Base colors##d"), &A->dominant);
        hint("Choisit les couleurs les plus presentes plutot que les plus differentes.", "Picks the most common colours instead of the most different ones.");
        {   // le canvas, les coupures de ligne, la verif et la compression du texte
            ImGui::Dummy(ImVec2(0, 4 * S));
            heading(T("04   Canvas et compression", "04   Canvas and compression"));
            auto tip = [&](const char* fr, const char* en) { if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T(fr, en)); };
            ch |= toggle(T("Canvas complet##cvs", "Full canvas##cvs"), &A->canvasOn);
            tip("Le texte couvre tout le canvas (taille × taille) : l'image est mise au centre et le reste est rempli de 0.\nLe printer a ainsi assez de cases pour finir le print.", "The text covers the whole canvas (size × size): the image is centered and the rest is filled with 0.\nThe printer then has enough cells to finish the print.");
            ImGui::SameLine(0, 14 * S);
            ImGui::SetNextItemWidth(70 * S);
            if (ImGui::InputInt("##cvsn", &A->canvasSize, 0, 0)) { A->canvasSize = ImClamp(A->canvasSize, 4, 2048); ch = true; }
            tip("Taille du canvas en cases. Avec Canvas complet, c'est la largeur de chaque ligne ; sans, chaque ligne fait la largeur de l'image.\nAvec Canvas complet, le texte couvre toujours tout le canvas (taille × taille) : l'image est mise au centre et le reste est rempli de 0.\nAinsi le printer a assez de caractères pour finir le print, même avec une image plus petite que le canvas.\nUne image déjà plus grande que le canvas n'est jamais coupée.", "Canvas size in cells. With Full canvas it is the width of each line; without it, each line is as wide as the image.\nWith Full canvas, the text always covers the whole canvas (size × size): the image is centered and the rest is filled with 0.\nSo the printer has enough characters to finish the print, even with an image smaller than the canvas.\nAn image already larger than the canvas is never cropped.");
            // coupure entre deux lignes : le marker qui finit une ligne ne doit pas etre celui par lequel commence la suivante
            muted(T("Retour à la ligne (même marker des 2 côtés = trait)", "Line return (same marker on both sides = stroke)"), leftW - 40 * S);
            {
                float cwj = (ImGui::GetContentRegionAvail().x - 2 * 8 * S) / 3;
                const char* jl[3] = {T("Aucune", "None"), "Marker", T("Case +", "Cell +")};
                for (int k = 0; k < 3; k++) {
                    if (k) ImGui::SameLine(0, 8 * S);
                    if (chip(jl[k], A->joinMode == k, cwj)) { A->joinMode = k; ch = true; mark_dirty(); }
                    if (ImGui::IsItemHovered()) {
                        const char* tips[3] = {
                            T("Aucune correction : deux lignes de suite peuvent avoir le même marker à la coupure.", "No fix: two consecutive lines may share the same marker at the break."),
                            T("Le dernier pixel non vide de la ligne prend un marker en double (même couleur) s'il en reste un libre,\nsinon la couleur voisine la plus proche. Un seul pixel change par coupure.", "The last non-empty pixel of the line takes a duplicate marker (same color) if one is free,\notherwise the nearest neighbour color. One pixel changes per break."),
                            T("Une case EN PLUS à droite de la ligne, hors du canvas, avec un autre marker. L'image ne change pas.\nLa ligne fait 1 caractère de plus.", "An EXTRA cell to the right of the line, outside the canvas, with another marker. The image does not change.\nThe line is 1 character longer.")};
                        ImGui::SetTooltip("%s", tips[k]);
                    }
                }
            }
            if (A->joinMode > 0 && A->joinChanged > 0)
                muted(strf(A->joinMode == 1 ? T("%d coupure(s) corrigée(s) : %d pixel(s) changé(s)", "%d break(s) fixed: %d pixel(s) changed") : T("%d coupure(s) corrigée(s) : %d case(s) en plus", "%d break(s) fixed: %d extra cell(s)"),
                           A->joinChanged, A->joinChanged).c_str());
            if (A->res.W > 0) {   // la verification du texte donne : le total des {Nombre} de chaque ligne
                int nl = (int)out_rows().size();
                bool bad = A->chkShort > 0 || A->chkBad > 0 || A->chkChars > 0;
                std::string v = (A->chkShort == 0 && A->chkLong == 0 && A->chkBad == 0)
                                    ? strf(T("Vérif : les %d lignes font %d cases", "Check: all %d lines are %d cells"), nl, print_width())
                                    : strf(T("Vérif : %d ligne(s) < %d · %d ligne(s) > %d", "Check: %d line(s) < %d · %d line(s) > %d"), A->chkShort, print_width(), A->chkLong, print_width());
                if (A->chkBad > 0) v += strf(T(" · %d abîmée(s)", " · %d broken"), A->chkBad);
                if (A->fillCount > 0) v += strf(T(" · %d complétée(s)", " · %d filled"), A->fillCount);
                // les caracteres par ligne : le printer n'en lit qu'environ 300
                v += strf(T(" · ligne la plus longue : %d car. (max %d)", " · longest line: %d chars (max %d)"), A->maxLine, LINE_MAX_CHARS);
                if (A->chkChars > 0) v += strf(T(" · %d ligne(s) trop longue(s)", " · %d line(s) too long"), A->chkChars);
                if (A->fitRows > 0) v += strf(T(" · %d ligne(s) raccourcie(s), %d px changés", " · %d line(s) shortened, %d px changed"), A->fitRows, A->fitPx);
                ImGui::PushStyleColor(ImGuiCol_Text, bad ? C_BAD : C_MUTED);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + leftW - 40 * S);
                ImGui::TextWrapped("%s", v.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                tip("Automatique : pour chaque ligne du texte copié, on additionne les {Nombre} de :{Marker}.{Nombre}: et on compare à la largeur du print (taille du canvas, ou largeur de l'image sans Canvas complet).\nSi une ligne fait moins, son dernier morceau est rallongé jusqu'au bout : ex. il manque 3 cases et la ligne finit par :m.2: → elle finit par :m.5:.\nPlus longues = normal avec Case +.\nLe printer ne lit qu'environ 300 caractères par ligne (puis il passe à la ligne suivante) : aucune ligne ne dépasse 280.\nUne ligne compressée trop longue est raccourcie toute seule : ses plus petits détails prennent la couleur voisine la plus proche.", "Automatic: for each line of the copied text, the {Number}s of :{Marker}.{Number}: are added up and compared with the print width (canvas size, or image width without Full canvas).\nIf a line is shorter, its last piece is stretched to the end: e.g. 3 cells missing and the line ends with :m.2: → it ends with :m.5:.\nLonger = normal with Cell +.\nThe printer only reads about 300 characters per line (then it moves to the next line): no line goes over 280.\nA compressed line that is too long is shortened automatically: its smallest details take the nearest neighbour colour.");
            }
            ch |= toggle(T("Compresser  :A.99:c.12:##rle", "Compress  :A.99:c.12:##rle"), &A->rle);
            tip("Chaque suite s'écrit :{Marker}.{Nombre}: (le marker, puis combien de fois il est utilisé).\n0000AAAAcc devient :0.4:A.4:c.2:", "Each run is written :{Marker}.{Number}: (the marker, then how many times it is used).\n0000AAAAcc becomes :0.4:A.4:c.2:");
            if (A->needRle && A->res.W > 0) {
                ImGui::PushStyleColor(ImGuiCol_Text, C_TEXT);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + leftW - 40 * S);
                ImGui::TextWrapped("%s", T("Markers à 2 chiffres (10 à 68) utilisés : texte toujours compressé.", "2-digit markers (10 to 68) used: text always compressed."));
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                tip("Au-delà de 61 couleurs, les markers après le z s'écrivent 10, 11 ... 68.\nEn texte normal, « 10 » se lirait « 1 » puis « 0 » : le texte est donc toujours compressé (:10.5: = marker 10, 5 fois).", "Above 61 colours, the markers after z are written 10, 11 ... 68.\nIn plain text « 10 » would read as « 1 » then « 0 »: so the text is always compressed (:10.5: = marker 10, 5 times).");
            }
            if (A->rle) {
                ImGui::SetNextItemWidth(96 * S);
                if (ImGui::InputInt(T("Suite max par morceau##rlem", "Max run per piece##rlem"), &A->rleMax, 0, 0)) { A->rleMax = ImClamp(A->rleMax, 0, 1000); ch = true; mark_dirty(); }
                tip("Coupe une suite trop longue en morceaux : avec 20, :7.27: devient :7.20:7.7:.\n0 ou 1000 = pas de découpe (le print qui a marché dans le jeu était à 1000).\nPlus petit = lignes plus longues, donc plus de lignes raccourcies (max 280 caractères).", "Splits a long run into pieces: with 20, :7.27: becomes :7.20:7.7:.\n0 or 1000 = no split (the print that worked in the game used 1000).\nSmaller = longer lines, so more lines shortened (max 280 characters).");
                if (IS_TEST) {   // enlevee de la version officielle (a la demande)
                    ch |= toggle(T("Texte normal si compressé = plus long##rlea", "Plain text if compressed = longer##rlea"), &A->rleAuto);
                    tip("Une photo (beaucoup de pixels tous différents) est PLUS LONGUE une fois compressée.\nOn donne alors le texte normal, en entier (jamais un mélange).\nSi tu le coches pas, le texte reste compressé même s'il est plus long.", "A photo (many different pixels) gets LONGER once compressed.\nThe plain text is given instead, in full (never a mix).\nIf unchecked, the text stays compressed even when longer.");
                }
                if (IS_TEST) {   // enlevee de la version officielle (a la demande)
                    ch |= toggle(T("Garder la ligne normale si plus courte##rlek", "Keep the plain line when shorter##rlek"), &A->rleKeep);
                    tip("Quand les pixels sont tous différents, la ligne compressée est plus longue.\nOn garde alors la ligne normale (sans « : »). Ton lecteur doit gérer les deux.", "When all pixels differ, the compressed line is longer.\nThe plain line (without « : ») is kept instead. Your reader must handle both.");
                }
            }
        }
        if (ch) { A->dirtyEnc = true; A->encAt = now() + 0.05f; mark_dirty(); }
    }
    card_end();
    ImGui::EndGroup();
    ImGui::SameLine(0, 16 * S);

    ImGui::BeginGroup();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    int nCards = 3;  // taille, premier pixel, taille du texte
    float gap = 12 * S, cardW = (avail.x - gap * (nCards - 1)) / nCards, statH = 118 * S;
    bool has = A->res.W > 0;
    std::string sub = has ? strf("%d %s · %d px", (int)A->res.pal.size(), T("couleurs", "colors"), A->res.filled) : "";
    if (has && A->res.padded) sub = strf("%s %d × %d %s", T("image", "image"), A->res.origW, A->res.origH, T("au centre", "centered"));
    if (has && A->exact) sub += A->res.exact ? T(" · exactes", " · exact") : T(" · approchées", " · approximated");
    if (has && (int)A->res.pal.size() < A->K) sub += T(" · pas plus", " · no more");
    ImGui::BeginGroup(); ImGui::PushItemWidth(cardW);
    // les chiffres defilent jusqu'a leur nouvelle valeur
    int aw = (int)lroundf(anim_to(ImGui::GetID("cntw"), (float)A->res.W, 9.f));
    int ah = (int)lroundf(anim_to(ImGui::GetID("cnth"), (float)A->res.H, 9.f));
    int afl = (int)lroundf(anim_to(ImGui::GetID("cntf"), (float)ImMax(0, A->res.firstY), 9.f));
    ImGui::BeginChild("s1", ImVec2(cardW, statH), 0, ImGuiWindowFlags_NoBackground);
    stat_card("c1", T("Taille", "Size"), has ? strf("%d × %d", aw, ah) : "—", sub, C_TEXT, -1, statH);
    ImGui::EndChild();
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("s2", ImVec2(cardW, statH), 0, ImGuiWindowFlags_NoBackground);
    bool any = has && A->res.firstY >= 0;
    stat_card("c2", T("Premier pixel", "First pixel"), any ? strf("%s %d", T("Ligne", "Line"), afl) : "—",
              any ? strf("%s %d  ·  %s %s", T("colonne", "column"), A->res.firstX, T("caractère", "char"),
                         enc_codes()[A->res.grid[(size_t)A->res.firstY * A->res.W + A->res.firstX] - 1].c_str())
                  : (has ? T("rien à dessiner", "nothing to draw") : ""),
              C_TEXT, -1, statH);
    ImGui::EndChild();
    {
        ImGui::SameLine(0, gap);
        ImGui::BeginChild("s3", ImVec2(cardW, statH), 0, ImGuiWindowFlags_NoBackground);
        size_t shown = use_rle() ? A->rleLen : A->rawLen;
        size_t an = (size_t)llroundf(anim_to(ImGui::GetID("cntt"), (float)shown, 9.f));
        std::string tsub;   // automatique : pas de limite a regler, la case montre juste la taille du texte
        if (has && use_rle()) {
            int pct = A->rawLen ? (int)lround(100.0 * (1.0 - (double)A->rleLen / A->rawLen)) : 0;
            tsub = strf("%s %s  ·  %c%d %%  ·  %s", T("au lieu de", "instead of"), fmt_n(A->rawLen).c_str(), pct >= 0 ? '-' : '+', pct >= 0 ? pct : -pct,
                        A->rleOk ? T("vérifié", "checked") : T("ERREUR", "ERROR"));
        } else if (has && rle_wanted()) {
            tsub = strf("%s %s)", T("normal (compressé :", "plain (compressed:"), fmt_n(A->rleLen).c_str());
        } else if (has) tsub = T("compression désactivée", "compression off");
        bool bad = use_rle() && !A->rleOk;   // rouge seulement si le texte compresse ne se relit pas a l'identique
        stat_card("c3", T("Texte", "Text"), has ? fmt_n(an) + T(" car.", " chars") : "—", tsub, bad ? C_BAD : C_TEXT,
                  has && use_rle() && A->rawLen ? (float)A->rleLen / A->rawLen : -1.f, statH);
        ImGui::EndChild();
    }
    ImGui::PopItemWidth(); ImGui::EndGroup();

    float textH = 150 * S, btnH = 2 * 40 * S + 8 * S;
    float prevH = ImMax(200 * S, ImGui::GetContentRegionAvail().y - textH - btnH - 3 * gap);
    ImGui::Dummy(ImVec2(0, gap - ImGui::GetStyle().ItemSpacing.y));
    preview_area(ImVec2(avail.x, prevH));
    ImGui::Dummy(ImVec2(0, gap - ImGui::GetStyle().ItemSpacing.y));

    bool bCt = button(T("Copier le texte##ct", "Copy the text##ct"), true); hint("Copie le texte du print (compressé si « Compresser » est coché) : colle-le dans le jeu.", "Copies the print text (compressed if « Compress » is checked): paste it in the game."); if (bCt && need_result()) {
        clipboard_set_text(out_text());
        toast(strf(T("Texte copié : %d lignes + ./stop%s", "Text copied: %d lines + ./stop%s"), (int)out_rows().size(), use_rle() ? T(" (compressé)", " (compressed)") : ""));
    }
    ImGui::SameLine();
    bool bSt = button(T("Enregistrer .txt##st", "Save .txt##st")); hint("Enregistre le texte dans un fichier .txt.", "Saves the text to a .txt file."); if (bSt && need_result()) {
        auto f = save_dialog(g_hwnd, base_name() + L".txt", L"Texte\0*.txt\0", L"txt");
        if (!f.empty() && write_file(f, out_text())) toast(strf("%s %s", T("Enregistré :", "Saved:"), narrow(f.substr(f.find_last_of(L"\\/") + 1)).c_str()));
    }
    ImGui::SameLine();
    bool bSi = button(T("Enregistrer l'image##si", "Save the image##si")); hint("Enregistre l'apercu du dessin en PNG.", "Saves the drawing preview as PNG."); if (bSi && need_result()) {
        auto f = save_dialog(g_hwnd, base_name() + L"_resultat.png", L"PNG\0*.png\0", L"png");
        int k = ImMax(1, 1024 / ImMax(A->res.W, A->res.H));
        if (!f.empty() && save_png(f, result_image(A->res, k, false))) toast(T("Image enregistrée", "Image saved"));
    }
    ImGui::SameLine();
    bool bSim = button(A->simOn ? T("Arrêter##sim", "Stop##sim") : T("Voir le print##sim", "Watch the print##sim")); hint("Simule le print ligne par ligne, pour voir l'ordre de dessin.", "Simulates the print line by line, to see the drawing order."); if (bSim && need_result()) {
        A->simOn = !A->simOn;
        A->simT0 = now();
    }
    ImGui::SameLine();
    bool bPr = button(A->viewPrinter ? T("Voir l'image##prv", "Show the image##prv") : T("Comme le printer##prv", "Like the printer##prv"), A->viewPrinter);
    hint("Redessine le texte copié comme le printer du jeu le lit (300 caractères par ligne au plus), avec les couleurs de l'onglet Import.\n"
         "Rien ne vient de l'image : une erreur dans le texte ou dans l'import se voit ici (cases en magenta = sans couleur).",
         "Redraws the copied text the way the game's printer reads it (at most 300 characters per line), with the Import tab's colors.\n"
         "Nothing comes from the image: a mistake in the text or in the import shows here (magenta cells = no color).");
    if (bPr && need_result()) {
        A->viewPrinter = !A->viewPrinter;
        if (A->viewPrinter) build_printer_view();
    }
    bool bCc = button(T("Copier les couleurs (hex)##cc", "Copy colors (hex)##cc")); hint("Copie les codes couleur (hex), une par ligne.", "Copies the colour codes (hex), one per line."); if (bCc && need_result()) {
        clipboard_set_text(palette_hex(A->res));
        toast(strf(T("%d couleurs copiées (hex)", "%d colors copied (hex)"), (int)A->res.pal.size()));
    }
    ImGui::SameLine();
    bool bSend = button(T("Envoyer les couleurs à l'import  →##send", "Send colors to import  →##send")); hint("Met ces couleurs dans l'onglet Import, pour les lancer dans le jeu.", "Puts these colours in the Import tab, to run them in the game."); if (bSend && need_result()) {
        set_palette_text(palette_hex(A->res));
        A->page = P_IMPORT;
        A->pageT0 = now();
        toast(strf(T("%d couleurs envoyées à l'import", "%d colors sent to import"), (int)A->res.pal.size()));
    }
    {   // le calcul de chaque ligne, a verifier a la main
        ImGui::SameLine();
        bool bCalc = button(A->showCalc ? T("Voir le texte##calc", "Show the text##calc") : T("Voir le calcul##calc", "Show the sums##calc"), A->showCalc);
        hint("Montre, pour chaque ligne, tous les {Nombre} de :{Marker}.{Nombre}: additionnés : 4 + 5 + 2 + ... = 256.\nAvec le nombre de caractères de la ligne. Une ligne fausse est marquée à la fin.",
             "Shows, for each line, all the {Number}s of :{Marker}.{Number}: added up: 4 + 5 + 2 + ... = 256.\nWith the line's character count. A wrong line is marked at the end.");
        if (bCalc && need_result()) A->showCalc = !A->showCalc;
        if (A->showCalc) {
            ImGui::SameLine();
            bool bCopyCalc = button(T("Copier le calcul##ccalc", "Copy the sums##ccalc"));
            hint("Copie tout le calcul, ligne par ligne.", "Copies all the sums, line by line.");
            if (bCopyCalc && need_result()) { clipboard_set_text(A->calcText); toast(T("Calcul copié", "Sums copied")); }
        }
    }
    ImGui::Dummy(ImVec2(0, gap - ImGui::GetStyle().ItemSpacing.y));
    ImGui::PushFont(F_MONO);
    std::string& boxText = A->showCalc ? A->calcText : A->textPreview;
    ImGui::InputTextMultiline("##txt", boxText.data(), boxText.size() + 1, ImVec2(avail.x, -1), ImGuiInputTextFlags_ReadOnly);
    ImGui::PopFont();
    ImGui::EndGroup();
}

// ======================================================================== page Import
static void name_modal() {
    if (A->openNameModal) { ImGui::OpenPopup("##name"); A->openNameModal = false; }
    ImGui::SetNextWindowSize(ImVec2(420 * S, 0));
    if (ImGui::BeginPopupModal("##name", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        heading(T("Nouveau clic", "New click"));
        muted(T("Nom de ce clic (ex. : la case de la couleur)", "Name of this click (e.g. the color box)"));
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        bool enter = ImGui::InputText("##nm", A->nameBuf, sizeof(A->nameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(0, 6 * S));
        if (button("OK##nok", true) || enter) {
            Step s;
            s.type = ST_CLICK;
            s.name = A->nameBuf[0] ? A->nameBuf : T("endroit", "spot");
            s.dbl = A->nameModalDouble;
            s.right = A->nameModalRight;
            add_step(s);
            start_capture(A->sel);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button(T("Annuler##ncan", "Cancel##ncan")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// fenetre "appuie sur une touche" : on lit le clavier directement
static void key_modal() {
    if (A->openKey) { ImGui::OpenPopup("##key"); A->openKey = false; }
    ImGui::SetNextWindowSize(ImVec2(420 * S, 0));
    if (ImGui::BeginPopupModal("##key", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        heading(T("Choisir une touche", "Choose a key"));
        muted(T("Appuie sur la touche ou la combinaison (ex. : E, ou Ctrl puis A).", "Press the key or the combination (e.g. E, or Ctrl then A)."), 380 * S);
        static float opened = 0;
        if (ImGui::IsWindowAppearing()) opened = now();
        std::string mods;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods += "Ctrl+";
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) mods += "Shift+";
        if (GetAsyncKeyState(VK_MENU) & 0x8000) mods += "Alt+";
        float pulse = 0.5f + 0.5f * sinf(now() * 4);
        text_col(F_BIG, with_alpha(C_TEXT, 0.6f + 0.4f * pulse), (mods + "…").c_str());
        if (now() - opened > 0.3f)
            for (int vk = 0x08; vk <= 0xFE; vk++) {
                if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || (vk >= 0xA0 && vk <= 0xA5) || vk == VK_LWIN || vk == VK_RWIN) continue;
                if (vk >= VK_F6 && vk <= VK_F9) continue;
                if (!(GetAsyncKeyState(vk) & 0x0001)) continue;
                std::string n = vk_name(vk, false);
                if (n.empty()) continue;
                std::string combo = mods + n;
                if (A->keyTarget) strncpy_s(A->keyTarget, 64, key_display(combo).c_str(), _TRUNCATE);
                ImGui::CloseCurrentPopup();
                break;
            }
        if (button(T("Annuler##kc", "Cancel##kc"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

static void format_combo(const char* id, int* idx) {
    ImGui::SetNextItemWidth(220 * S);
    if (ImGui::BeginCombo(id, g_lang ? FORMATS[*idx].en : FORMATS[*idx].fr)) {
        for (int i = 0; i < FORMAT_COUNT; i++)
            if (ImGui::Selectable(g_lang ? FORMATS[i].en : FORMATS[i].fr, *idx == i)) *idx = i;
        ImGui::EndCombo();
    }
}

static void edit_modal() {
    if (A->openEdit) {
        ImGui::OpenPopup("##edit");
        A->openEdit = false;
        A->editCopy = A->steps[A->editIdx];
        strncpy_s(A->editName, A->editCopy.name.c_str(), _TRUNCATE);
        strncpy_s(A->editKey, key_display(A->editCopy.key).c_str(), _TRUNCATE);
    }
    ImGui::SetNextWindowSize(ImVec2(460 * S, 0));
    if (ImGui::BeginPopupModal("##edit", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        Step& s = A->editCopy;
        heading(strf(T("Modifier l'étape %d", "Edit step %d"), A->editIdx + 1).c_str());
        ImGui::Dummy(ImVec2(0, 4 * S));
        static std::string err;
        if (ImGui::IsWindowAppearing()) err.clear();
        if (s.type == ST_CLICK) {
            muted(T("Nom", "Name"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##en", A->editName, sizeof(A->editName));
            muted(T("Type de clic", "Click type"));
            int kind = s.dbl ? 1 : (s.right ? 2 : 0);
            const char* kinds[3] = {T("Clic", "Click"), T("Double-clic", "Double-click"), T("Clic droit", "Right-click")};
            for (int i = 0; i < 3; i++) {
                if (i) ImGui::SameLine(0, 6 * S);
                if (chip(kinds[i], kind == i, 120 * S)) { s.dbl = i == 1; s.right = i == 2; }
            }
            muted(T("Position (x , y)", "Position (x , y)"));
            ImGui::SetNextItemWidth(110 * S);
            ImGui::InputInt("##ex", &s.x, 0, 0);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110 * S);
            ImGui::InputInt("##ey", &s.y, 0, 0);
            ImGui::SameLine();
            if (button(T("Recapturer (F8)##rc", "Recapture (F8)##rc"))) {
                s.name = A->editName;
                A->steps[A->editIdx] = s;
                start_capture(A->editIdx);
                mark_dirty();
                ImGui::CloseCurrentPopup();
            }
        } else if (s.type == ST_TYPE) {
            muted(T("Couleur écrite", "Color format"));
            int fi = format_index(s.fmt);
            format_combo("##ef", &fi);
            s.fmt = FORMATS[fi].id;
        } else if (s.type == ST_KEY) {
            muted(T("Touche", "Key"));
            ImGui::SetNextItemWidth(180 * S);
            ImGui::InputText("##ek", A->editKey, sizeof(A->editKey));
            ImGui::SameLine();
            if (button(T("Appuyer sur une touche…##ekp", "Press a key…##ekp"))) { A->keyTarget = A->editKey; A->openKey = true; }
            muted(T("Maintenir (s)", "Hold (s)"));
            ImGui::SetNextItemWidth(120 * S);
            ImGui::InputFloat("##eh", &s.hold, 0, 0, "%.1f");
        } else {
            muted(T("Attendre (s)", "Wait (s)"));
            ImGui::SetNextItemWidth(120 * S);
            ImGui::InputFloat("##ew", &s.wait, 0, 0, "%.1f");
        }
        key_modal();
        if (!err.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, C_BAD); ImGui::TextWrapped("%s", err.c_str()); ImGui::PopStyleColor(); }
        ImGui::Dummy(ImVec2(0, 8 * S));
        if (button("OK##eok", true)) {
            bool good = true;
            if (s.type == ST_CLICK) s.name = A->editName[0] ? A->editName : T("endroit", "spot");
            if (s.type == ST_KEY) {
                std::vector<WORD> v;
                if (!parse_combo(A->editKey, v, err)) good = false;
                else { std::string k; for (size_t i = 0; i < v.size(); i++) { if (i) k += "+"; k += vk_name(v[i], false); } s.key = k; }
                s.hold = ImMax(0.f, s.hold);
            }
            if (s.type == ST_WAIT) s.wait = ImMax(0.f, s.wait);
            if (good) {
                A->steps[A->editIdx] = s;
                mark_dirty();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (button(T("Annuler##ecan", "Cancel##ecan"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

static void reset_modal() {
    if (A->openReset) { ImGui::OpenPopup("##reset"); A->openReset = false; }
    ImGui::SetNextWindowSize(ImVec2(400 * S, 0));
    if (ImGui::BeginPopupModal("##reset", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
        heading(T("Remettre l'exemple ?", "Reset the example?"));
        muted(T("Tes étapes seront remplacées par l'exemple.", "Your steps will be replaced by the example."));
        ImGui::Dummy(ImVec2(0, 6 * S));
        if (button(T("Remplacer##ry", "Replace##ry"), true)) { A->steps = default_steps(); A->sel = -1; mark_dirty(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (button(T("Annuler##rn", "Cancel##rn"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

static void page_import() {
    float gap = 16 * S;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float runH = 250 * S, topH = avail.y - runH - gap;
    float palW = 300 * S;

    // ---- 01 palette
    if (card_begin("imp_pal", ImVec2(palW, topH), 18)) {
        heading(T("01   Couleurs", "01   Colors"));
        muted(T("Se remplit tout seul avec les couleurs de l'image encodée (tu peux aussi coller des codes hex).",
                "Fills itself with the colors of the encoded image (you can also paste hex codes)."), palW - 40 * S);
        if (button(T("Coller##pp", "Paste##pp"))) {
            std::string t;
            if (clipboard_get_text(t)) set_palette_text(t);
        }
        ImGui::SameLine();
        if (button(T("Vider##pc", "Clear##pc"))) set_palette_text("");
        hint("Vide la liste de couleurs.", "Clears the colour list.");
        // cases de couleur : leur place est gardee sous la liste (assez de lignes pour toutes les cases)
        const auto& codes = enc_codes();
        float cs = 24 * S, cg = 4 * S;
        int per = ImMax(1, (int)((ImGui::GetContentRegionAvail().x + cg) / (cs + cg)));
        int shown = ImMin((int)A->colors.size(), (int)codes.size());
        int swRows = ImMax(1, (shown + per - 1) / per);
        float swH = swRows * (cs + cg);
        ImGui::PushFont(F_MONO);
        float listH = ImGui::GetContentRegionAvail().y - 40 * S - swH - (A->colors.empty() ? 0 : 66 * S);  // la place du message d'etat
        if (ImGui::InputTextMultiline("##pal", A->palette, sizeof(A->palette), ImVec2(-1, ImMax(80 * S, listH)))) {
            A->colors = parse_palette(A->palette);
            mark_dirty();
        }
        ImGui::PopFont();
        A->colors = parse_palette(A->palette);
        shown = ImMin((int)A->colors.size(), (int)codes.size());
        if ((int)A->colors.size() > (int)codes.size())
            muted(strf(T("%d couleur(s) trouvée(s) · seules les %d premières ont un caractère", "%d color(s) found · only the first %d have a character"),
                       (int)A->colors.size(), (int)codes.size()).c_str());
        else
            muted(strf(T("%d couleur(s) trouvée(s)", "%d color(s) found"), (int)A->colors.size()).c_str());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // etat dans le jeu : est-ce que cette liste est bien celle qui a ete importee en dernier ?
        if (!A->colors.empty()) {
            bool stale = colors_stale();
            const char* msg = !stale ? T("À jour : c'est la liste du jeu.", "Up to date: this is the game's list.")
                              : A->importedHash.empty() ? T("Pas encore dans le jeu. Lance « Lancer toutes les couleurs ».", "Not in the game yet. Press « Run all colors ».")
                                                        : T("Plus à jour dans le jeu. Relance « Lancer toutes les couleurs ».", "Out of date in the game. Run « Run all colors » again.");
            ImVec2 pp = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x, tw = w - 36 * S, fs = F_BODY->FontSize * 0.9f;
            ImVec2 ts = F_BODY->CalcTextSizeA(fs, FLT_MAX, tw, msg);
            float ph = ts.y + 16 * S, pl = 0.5f + 0.5f * sinf(now() * 4);
            dl->AddRectFilled(pp, pp + ImVec2(w, ph), stale ? IM_COL32(255, 107, 107, (int)(16 + 14 * pl)) : IM_COL32(255, 255, 255, 12), 8 * S);
            dl->AddRect(pp, pp + ImVec2(w, ph), stale ? IM_COL32(255, 107, 107, (int)(100 + 90 * pl)) : C_LINE, 8 * S);
            ImVec2 dc = pp + ImVec2(16 * S, ph / 2);
            if (stale) draw_glow(dl, dc, (11 + 4 * pl) * S, with_alpha(C_BAD, 0.8f));
            dl->AddCircleFilled(dc, 4 * S, stale ? C_BAD : C_TEXT);
            dl->AddText(F_BODY, fs, pp + ImVec2(32 * S, 8 * S), stale ? C_TEXT : C_MUTED, msg, nullptr, tw);
            ImGui::Dummy(ImVec2(w, ph));
        }
        // une case par marker : sa couleur + son caractere dessus ; elles apparaissent une par une
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 mouse = ImGui::GetIO().MousePos;
        int hover = -1;
        for (int i = 0; i < shown; i++) {
            ImVec2 c = p + ImVec2((i % per) * (cs + cg) + cs / 2, (i / per) * (cs + cg) + cs / 2);
            if (fabsf(mouse.x - c.x) <= (cs + cg) / 2 && fabsf(mouse.y - c.y) <= (cs + cg) / 2 && ImGui::IsWindowHovered()) hover = i;
        }
        // la case survolee est dessinee en dernier (par-dessus les autres)
        auto draw_sw = [&](int i) {
            float k = ease_out_back((now() - A->colorsChangedAt - i * 0.025f) / 0.4f);
            if (k <= 0) return;
            float hv = spring_to(ImGui::GetID("sw") + i, hover == i ? 1.f : 0.f, 320.f, 16.f);
            ImVec2 c = p + ImVec2((i % per) * (cs + cg) + cs / 2, (i / per) * (cs + cg) + cs / 2) - ImVec2(0, 3 * S * hv);
            ImVec2 hs = ImVec2(cs, cs) * 0.5f * (0.3f + 0.7f * k) * (1 + 0.32f * hv);
            auto& col = A->colors[i];
            ImU32 cu = IM_COL32(col[0], col[1], col[2], 255);
            float ka = clamp01(k);
            if (hv > 0.02f) draw_glow(dl, c, cs * 1.6f, with_alpha(cu, 0.8f * clamp01(hv)));
            dl->AddRectFilled(c - hs, c + hs, with_alpha(cu, ka), 4 * S);
            dl->AddRect(c - hs, c + hs, IM_COL32(255, 255, 255, (int)((40 + 160 * clamp01(hv)) * ka)), 4 * S, 0, (1 + clamp01(hv)) * S);
            // le caractere en noir sur les couleurs claires, en blanc sur les foncees
            float lum = 0.299f * col[0] + 0.587f * col[1] + 0.114f * col[2];
            ImU32 tc = lum > 140 ? IM_COL32(0, 0, 0, (int)(230 * ka)) : IM_COL32(255, 255, 255, (int)(230 * ka));
            const char* ch = codes[i].c_str();
            float fs = F_MONO->FontSize * (1 + 0.25f * clamp01(hv));
            ImVec2 ts = F_MONO->CalcTextSizeA(fs, FLT_MAX, 0, ch);
            dl->AddText(F_MONO, fs, c - ts * 0.5f, tc, ch);
        };
        for (int i = 0; i < shown; i++) if (i != hover) draw_sw(i);
        if (hover >= 0) draw_sw(hover);
        ImGui::Dummy(ImVec2(0, swH));
        if (hover >= 0 && ImGui::IsWindowHovered()) {
            auto& col = A->colors[hover];
            ImGui::SetTooltip("marker %d  ·  %s %s  ·  #%02X%02X%02X", hover + 1, T("caractère", "char"), codes[hover].c_str(), col[0], col[1], col[2]);
        }
    }
    card_end();
    ImGui::SameLine(0, gap);

    // ---- 02 etapes
    if (card_begin("imp_steps", ImVec2(0, topH), 18)) {
        heading(T("02   Les clics pour régler UNE couleur", "02   The clicks to set ONE color"));
        muted(T("Glisse une étape pour la déplacer · double-clic = modifier · clic droit = supprimer (Ctrl+Z pour annuler)",
                "Drag a step to move it · double-click = edit · right-click = delete (Ctrl+Z to undo)"));
        float listH = ImGui::GetContentRegionAvail().y - 3 * 40 * S - 3 * 10 * S - 30 * S;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 70));
        ImGui::BeginChild("steps", ImVec2(-1, ImMax(120 * S, listH)), ImGuiChildFlags_Borders);
        int moveFrom = -1, moveTo = -1;
        for (int i = 0; i < (int)A->steps.size(); i++) {
            const Step& s = A->steps[i];
            ImGui::PushID(i);
            bool selected = A->sel == i;
            bool capturing = A->capture == i;
            std::string lbl = strf("%2d.   %s", i + 1, step_label(s).c_str());
            ImVec2 rp = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, 26 * S))) {
                A->sel = i;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { A->editIdx = i; A->openEdit = true; }
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { A->sel = i; delete_step(i); ImGui::PopID(); break; }
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                ImGui::SetDragDropPayload("STEP", &i, sizeof(int));
                ImGui::TextUnformatted(lbl.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STEP")) { moveFrom = *(const int*)pl->Data; moveTo = i; }
                ImGui::EndDragDropTarget();
            }
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImU32 tc = selected ? IM_COL32(0, 0, 0, 255) : (s.type == ST_CLICK && !s.hasPos ? C_MUTED : C_TEXT);
            if (capturing) {
                float pl = 0.5f + 0.5f * sinf(now() * 6);
                dl->AddRect(rp, rp + ImVec2(ImGui::GetContentRegionAvail().x, 26 * S), IM_COL32(255, 255, 255, (int)(90 + 140 * pl)), 6 * S, 0, 2 * S);
            }
            ImGui::PushFont(F_MONO);
            dl->AddText(rp + ImVec2(10 * S, (26 * S - F_MONO->FontSize) / 2), tc, lbl.c_str());
            ImGui::PopFont();
            ImGui::PopID();
        }
        if (moveFrom >= 0 && moveTo >= 0 && moveFrom != moveTo) {
            Step s = A->steps[moveFrom];
            A->steps.erase(A->steps.begin() + moveFrom);
            A->steps.insert(A->steps.begin() + moveTo, s);
            A->sel = moveTo;
            mark_dirty();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        if (button(T("+ Clic##ac", "+ Click##ac"))) { A->nameBuf[0] = 0; A->nameModalDouble = false; A->nameModalRight = false; A->openNameModal = true; }
        hint("Ajoute une etape : un clic gauche sur un endroit du jeu.", "Adds a step: a left click on a spot in the game.");
        ImGui::SameLine();
        if (button(T("+ Double-clic##ad", "+ Double-click##ad"))) { A->nameBuf[0] = 0; A->nameModalDouble = true; A->nameModalRight = false; A->openNameModal = true; }
        hint("Ajoute une etape : un double-clic sur un endroit du jeu.", "Adds a step: a double click on a spot in the game.");
        ImGui::SameLine();
        if (button(T("+ Clic droit##ar", "+ Right-click##ar"))) { A->nameBuf[0] = 0; A->nameModalDouble = false; A->nameModalRight = true; A->openNameModal = true; }
        hint("Ajoute une etape : un clic droit sur un endroit du jeu.", "Adds a step: a right click on a spot in the game.");
        ImGui::SameLine();
        if (button(T("+ Écrire la couleur##at", "+ Type the color##at"))) { Step s; s.type = ST_TYPE; s.fmt = FORMATS[A->addFmt].id; add_step(s); }
        hint("Ajoute une etape qui ecrit la couleur (code hex) a l'endroit du curseur.", "Adds a step that types the colour (hex code) at the cursor.");
        ImGui::SameLine();
        if (button(T("+ Touche##ak", "+ Key##ak"))) {
            std::vector<WORD> v;
            std::string err;
            if (parse_combo(A->addKey, v, err)) {
                Step s; s.type = ST_KEY;
                std::string k; for (size_t i = 0; i < v.size(); i++) { if (i) k += "+"; k += vk_name(v[i], false); }
                s.key = k; s.hold = ImMax(0.f, A->addHold);
                add_step(s);
            } else toast(err);
        }
        ImGui::SameLine();
        if (button(T("+ Attendre##aw", "+ Wait##aw"))) { Step s; s.type = ST_WAIT; s.wait = ImMax(0.f, A->addWait); add_step(s); }
        hint("Ajoute une pause, en secondes.", "Adds a pause, in seconds.");

        format_combo("##af", &A->addFmt);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70 * S);
        ImGui::InputFloat(T("attente (s)##aws", "wait (s)##aws"), &A->addWait, 0, 0, "%.1f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120 * S);
        ImGui::InputText("##akey", A->addKey, sizeof(A->addKey));
        ImGui::SameLine();
        if (button(T("Appuyer…##akp", "Press…##akp"))) { A->keyTarget = A->addKey; A->openKey = true; }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70 * S);
        ImGui::InputFloat(T("maintenir (s)##ahs", "hold (s)##ahs"), &A->addHold, 0, 0, "%.1f");

        int i = selected_or(-1);
        if (button(T("Capturer la position (F8)##cap", "Capture position (F8)##cap"), false, ImVec2(0, 0), i >= 0 && A->steps[i].type == ST_CLICK)) start_capture(i);
        hint("Enregistre la position de la souris a la prochaine pression de F8.", "Records the mouse position at the next F8 press.");
        ImGui::SameLine();
        if (button(T("Monter##up", "Up##up"), false, ImVec2(0, 0), i > 0)) { std::swap(A->steps[i], A->steps[i - 1]); A->sel = i - 1; mark_dirty(); }
        hint("Monte l'etape selectionnee d'une place.", "Moves the selected step up one place.");
        ImGui::SameLine();
        if (button(T("Descendre##dn", "Down##dn"), false, ImVec2(0, 0), i >= 0 && i + 1 < (int)A->steps.size())) { std::swap(A->steps[i], A->steps[i + 1]); A->sel = i + 1; mark_dirty(); }
        hint("Descend l'etape selectionnee d'une place.", "Moves the selected step down one place.");
        ImGui::SameLine();
        if (button(T("Supprimer##del", "Delete##del"), false, ImVec2(0, 0), i >= 0)) delete_step(i);
        hint("Supprime l'etape selectionnee.", "Deletes the selected step.");
        ImGui::SameLine();
        if (button(T("Remettre l'exemple##rex", "Reset example##rex"))) A->openReset = true;
        hint("Remplace toutes tes etapes par l'exemple d'origine.", "Replaces all your steps with the original example.");
        ImGui::SameLine();
        if (button(T("Montrer les clics à l'écran##ov", "Show clicks on screen##ov"), true)) overlay_show();
        hint("Affiche les clics par-dessus l'ecran, pour les deplacer a la souris.", "Shows the clicks over the screen, to move them with the mouse.");
    }
    card_end();

    // ---- 03 lancer
    ImGui::Dummy(ImVec2(0, gap - ImGui::GetStyle().ItemSpacing.y));
    if (card_begin("imp_run", ImVec2(0, runH), 18)) {
        heading(T("03   Lancer", "03   Run"));
        ImGui::SetNextItemWidth(80 * S);
        if (ImGui::InputFloat(T("pause entre actions (s)##pa", "pause between actions (s)##pa"), &A->pause, 0, 0, "%.2f")) { A->pause = ImMax(0.f, A->pause); mark_dirty(); }
        ImGui::SameLine(0, 24 * S);
        ImGui::SetNextItemWidth(60 * S);
        if (ImGui::InputInt(T("compte à rebours (s)##cd", "countdown (s)##cd"), &A->countdown, 0, 0)) { A->countdown = ImClamp(A->countdown, 0, 30); mark_dirty(); }
        ImGui::SameLine(0, 24 * S);
        const char* methods[2] = {T("en tapant", "by typing"), T("en collant (Ctrl+V)", "by pasting (Ctrl+V)")};
        ImGui::SetNextItemWidth(190 * S);
        if (ImGui::BeginCombo(T("écrire la couleur##me", "type the color##me"), methods[A->method])) {
            for (int k = 0; k < 2; k++) if (ImGui::Selectable(methods[k], A->method == k)) { A->method = k; mark_dirty(); }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, 24 * S);
        toggle(T("Essai à blanc (sans bouger la souris)##dry", "Dry run (no mouse movement)##dry"), &A->dry);

        bool run = A->runner.running;
        if (button(T("Tester sur la couleur 1##t1", "Test on color 1##t1"), false, ImVec2(0, 0), !run)) start_run(true, false);
        hint("Lance le test sur la couleur 1 seulement (F6).", "Runs the test on colour 1 only (F6).");
        ImGui::SameLine();
        bool goAll = button(T("Lancer toutes les couleurs##ta", "Run all colors##ta"), true, ImVec2(0, 0), !run);
        hint("Met toutes les couleurs dans le jeu, une par une (F7). Attends le compte a rebours puis ne touche plus la souris.", "Puts all colours in the game, one by one (F7). Wait for the countdown, then do not move the mouse.");
        if (colors_stale() && !run) {  // le bouton a faire "bat" tant que les couleurs du jeu ne sont pas a jour
            ImVec2 ra = ImGui::GetItemRectMin(), rb = ImGui::GetItemRectMax();
            float pl = 0.5f + 0.5f * sinf(now() * 4), g = (2 + 3 * pl) * S;
            ImGui::GetWindowDrawList()->AddRect(ra - ImVec2(g, g), rb + ImVec2(g, g), with_alpha(C_BAD, 0.35f + 0.55f * pl), 10 * S, 0, 2 * S);
        }
        if (goAll) start_run(false, false);
        ImGui::SameLine();
        if (button(T("Arrêter (F9)##stop", "Stop (F9)##stop"), false, ImVec2(0, 0), run)) A->runner.request_stop();
        hint("Arrete le lancement en cours (F9).", "Stops the running job (F9).");
        ImGui::SameLine(0, 24 * S);
        // barre de progression animee
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x, h = 8 * S;
        p.y += 14 * S;
        int tot = A->runner.total.load(), cur = A->runner.cur.load();
        float target = tot > 0 ? (float)cur / tot : 0.f;
        float f = anim_to(ImGui::GetID("prog"), target, 8.f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, p + ImVec2(w, h), IM_COL32(255, 255, 255, 20), h / 2);
        if (f > 0.002f) {
            // la barre prend la couleur du marker en cours
            int ci = ImClamp(cur - 1, 0, ImMax(0, (int)A->colors.size() - 1));
            ImU32 bc = IM_COL32(255, 255, 255, 255);
            if (!A->colors.empty()) bc = lerp_col(IM_COL32(A->colors[ci][0], A->colors[ci][1], A->colors[ci][2], 255), IM_COL32(255, 255, 255, 255), 0.35f);
            bc = anim_col(ImGui::GetID("progc"), bc, 6.f);
            dl->AddRectFilledMultiColor(p, p + ImVec2(w * f, h), IM_COL32(255, 255, 255, 150), bc, bc, IM_COL32(255, 255, 255, 150));
            draw_glow(dl, p + ImVec2(w * f, h / 2), 22 * S, with_alpha(bc, run ? 0.9f : 0.4f));
        }
        if (run) {  // reflet qui defile pendant que ca tourne
            float sx = fmodf(now() * 0.6f, 1.f) * w;
            dl->AddRectFilledMultiColor(p + ImVec2(ImMax(0.f, sx - 60 * S), 0), p + ImVec2(sx, h), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 120),
                                        IM_COL32(255, 255, 255, 120), IM_COL32(255, 255, 255, 0));
        }
        ImGui::Dummy(ImVec2(w, 30 * S));
        text_col(F_SMALL, run ? C_TEXT : C_MUTED, A->status.empty() ? T("Arrêt d'urgence : F9, ou souris dans le coin en haut à gauche de l'écran.",
                                                                       "Emergency stop: F9, or mouse in the top-left corner of the screen.") : A->status.c_str());
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 70));
        ImGui::BeginChild("log", ImVec2(-1, -1), ImGuiChildFlags_Borders);
        ImGui::PushFont(F_MONO);
        for (auto& l : A->log) ImGui::TextUnformatted(l.c_str());
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
        ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    card_end();
    name_modal();
    if (!ImGui::IsPopupOpen("##edit")) key_modal();
    edit_modal();
    reset_modal();
}

// ======================================================================== page Aide
static void page_help() {
    text_col(F_TITLE, C_TEXT, T("Aide", "Help"));
    ImGui::Dummy(ImVec2(0, 6 * S));
    struct H { const char* tfr; const char* ten; const char* bfr; const char* ben; };
    static const H items[] = {
        {"Le texte", "The text",
         "Une ligne du texte = une ligne du dessin (DownLine). Un caractère = un pixel (Tick).\n0 = vide. 1 à 9, A à Z, a à z, puis 10 à 68 = la couleur du marker (120 max). La dernière ligne est ./stop.",
         "One line of text = one line of the drawing (DownLine). One character = one pixel (Tick).\n0 = empty. 1 to 9, A to Z, a to z, then 10 to 68 = the marker color (120 max). The last line is ./stop."},
        {"Le fond", "The background",
         "« Fond = vide (0) » cherche la couleur la plus présente sur les bords de l'image : c'est le fond.\nCette couleur devient 0 partout : le marker ne la dessine pas et elle ne prend pas de marker.",
         "« Background = empty (0) » looks for the most common color on the edges of the image: that is the background.\nThat color becomes 0 everywhere: the marker does not draw it and it uses no marker."},
        {"Le premier pixel", "The first pixel",
         "La case « Premier pixel » dit à quelle ligne (et colonne) le marker dessine pour la première fois.\nLes lignes du dessus sont vides (que des 0). Sur l'aperçu, cette ligne est marquée.",
         "The « First pixel » card tells on which line (and column) the marker draws for the first time.\nThe lines above are empty (only 0). On the preview, that line is marked."},
        {"Le zoom", "Zoom",
         "Molette sur l'aperçu = zoom, là où est la souris. Clic gauche glissé = te déplacer. Double-clic = l'image entière.\nDe près, une grille montre chaque case. Survole une case pour voir sa colonne, sa ligne et son marker.",
         "Wheel on the preview = zoom, where the mouse is. Left-click drag = move around. Double-click = the whole image.\nUp close, a grid shows every cell. Hover a cell to see its column, line and marker."},
        {"Les couleurs", "Colors",
         "Quand tu encodes une image, ses couleurs vont toutes seules dans l'import.\nDans l'import, note une fois les clics pour régler UNE couleur : le programme les refait pour chaque marker.",
         "When you encode an image, its colors go to the import by themselves.\nIn the import, record once the clicks to set ONE color: the program repeats them for each marker."},
        {"Les raccourcis (même dans le jeu)", "Shortcuts (even in the game)",
         "F6 = tester la couleur 1 · F7 = lancer toutes les couleurs · F8 = capturer la position de la souris · F9 = arrêter.\nArrêt d'urgence : souris dans le coin en haut à gauche de l'écran.",
         "F6 = test color 1 · F7 = run all colors · F8 = capture the mouse position · F9 = stop.\nEmergency stop: mouse in the top-left corner of the screen."},
    };
    // une carte de plus pour expliquer la compression
    static const H rleItem = {"La compression", "Compression",
                              "Une suite s'écrit :{Marker}.{Nombre}: (le marker, puis combien de fois il est utilisé). Exemple : 0000AAAAcc → :0.4:A.4:c.2:\n"
                              "Tout est écrit pareil, même un pixel seul (:A.1:). Ton lecteur coupe sur « : » et lit chaque morceau « marker.nombre ».\n"
                              "120 markers : 1-9, A-Z, a-z, puis 10 à 68 après le z. Au-delà de 61 couleurs, le texte est toujours compressé (:10.5:).",
                              "A run is written :{Marker}.{Number}: (the marker, then how many times it is used). Example: 0000AAAAcc → :0.4:A.4:c.2:\n"
                              "Everything is written the same way, even a single pixel (:A.1:). Your reader splits on « : » and reads each « marker.number » piece.\n"
                              "120 markers: 1-9, A-Z, a-z, then 10 to 68 after z. Above 61 colours the text is always compressed (:10.5:)."};
    std::vector<const H*> list;
    for (auto& it : items) list.push_back(&it);
    list.push_back(&rleItem);
    for (int i = 0; i < (int)list.size(); i++) {
        // les cartes arrivent les unes apres les autres
        float k = ease_out((now() - A->pageT0 - 0.05f * i) / 0.4f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (1 - k) * 30 * S);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * k);
        ImGui::PushID(i);
        if (card_begin("h", ImVec2(0, (i == (int)list.size() - 1 ? 180 : 104) * S), 18)) {
            heading(strf("%02d   %s", i + 1, g_lang ? list[i]->ten : list[i]->tfr).c_str());
            ImGui::Dummy(ImVec2(0, 2 * S));
            ImGui::TextWrapped("%s", g_lang ? list[i]->ben : list[i]->bfr);
        }
        card_end();
        ImGui::PopID();
        ImGui::PopStyleVar();
        ImGui::Dummy(ImVec2(0, 4 * S));
    }
}

// ======================================================================== intro au lancement
static float g_introT0 = 0;
static bool g_intro = true;
static const float INTRO_OUT = 1.15f;  // moment ou l'ecran d'intro commence a s'effacer
static float intro_k(float delay, float dur, bool back = true) {
    if (!g_intro) return 1.f;
    float x = (now() - g_introT0 - INTRO_OUT - delay) / dur;
    return back ? ease_out_back(x) : ease_out(x);
}
static void draw_intro(ImVec2 ds) {
    if (!g_intro) return;
    float it = now() - g_introT0;
    if (it > INTRO_OUT + 0.9f) { g_intro = false; return; }
    // un clic passe l'intro
    if (it < INTRO_OUT && (ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Escape))) { g_introT0 = now() - INTRO_OUT; it = INTRO_OUT; }
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float out = ease_in_out((it - INTRO_OUT) / 0.6f);
    float al = 1 - out;
    dl->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(4, 4, 4, (int)(255 * al)));
    ImVec2 c = ds * 0.5f - ImVec2(0, 30 * S);
    float sz = 110 * S * (1 + 0.25f * out);
    draw_glow(dl, c, 260 * S * (1 + out), with_alpha(vivid_col(0, 255), 0.25f * al));
    // l'anneau se dessine autour du logo
    float R = sz * 1.15f, ring = ease_in_out(it / 0.9f);
    if (ring > 0) {
        float a0 = -IM_PI / 2;
        dl->PathArcTo(c, R, a0, a0 + ring * IM_PI * 2, 96);
        dl->PathStroke(IM_COL32(255, 255, 255, (int)(230 * al)), 0, 2.f * S);
        ImVec2 head = c + ImVec2(cosf(a0 + ring * IM_PI * 2), sinf(a0 + ring * IM_PI * 2)) * R;
        if (ring < 1) draw_glow(dl, head, 30 * S, IM_COL32(255, 255, 255, (int)(200 * al)));
    }
    draw_logo(dl, c, sz, g_introT0 - 0.2f, al);
    // le nom apparait lettre par lettre
    const char* name = "L U N A    E N C O D E R";
    int n = (int)strlen(name);
    float fs = F_SMALL->FontSize * 1.5f;
    ImVec2 ts = F_SMALL->CalcTextSizeA(fs, FLT_MAX, 0, name);
    float x = c.x - ts.x / 2, y = c.y + R + 26 * S;
    for (int i = 0; i < n; i++) {
        char ch[2] = {name[i], 0};
        float k = ease_out((it - 0.45f - i * 0.025f) / 0.3f);
        float w = F_SMALL->CalcTextSizeA(fs, FLT_MAX, 0, ch).x;
        if (k > 0) dl->AddText(F_SMALL, fs, ImVec2(x, y + (1 - k) * 10 * S), IM_COL32(242, 242, 242, (int)(255 * k * al)), ch);
        x += w;
    }
}

// ======================================================================== image principale
static void frame() {
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 ds = io.DisplaySize;
    draw_backdrop();
    draw_ambient();

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ds);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    float M = 18 * S, navW = 252 * S, barH = 40 * S;
    // a la fin de l'intro, les panneaux arrivent chacun de leur cote
    float kn = intro_k(0.f, 0.7f), km = intro_k(0.1f, 0.7f), kb = intro_k(0.2f, 0.6f);
    nav_panel(ImVec2(M - (1 - kn) * 90 * S, M), ImVec2(navW, ds.y - 3 * M - barH));

    // panneau principal (verre)
    ImVec2 cp(2 * M + navW, M + (1 - km) * 70 * S), cs(ds.x - 3 * M - navW, ds.y - 3 * M - barH);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    glass_rect(dl, cp, cp + cs, 0.70f);
    // la page arrive en fondu en glissant (petit rebond), les cartes une par une
    g_pageT0 = A->pageT0;
    g_cardIdx = 0;
    float k = ease_out((now() - A->pageT0) / 0.35f), kx = ease_out_back((now() - A->pageT0) / 0.5f);
    ImGui::SetCursorScreenPos(cp + ImVec2(22 * S + (1 - kx) * 34 * S, 22 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, k);
    ImGui::BeginChild("page", cs - ImVec2(44 * S, 44 * S), 0, ImGuiWindowFlags_NoBackground);
    if (A->page == P_ENCODER) page_encoder();
    else if (A->page == P_IMPORT) page_import();
    else page_help();
    ImGui::EndChild();
    ImGui::PopStyleVar();

    // barre du bas
    ImVec2 bp(M, ds.y - M - barH + (1 - kb) * 80 * S), bs(ds.x - 2 * M, barH);
    glass_rect(dl, bp, bp + bs, 0.78f, 10.f);
    bool run = A->runner.running;
    float t = now(), pulse = 0.5f + 0.5f * sinf(t * 5);
    if (run) {  // une lumiere fait des allers-retours sur la barre pendant que ca tourne
        float sx = bp.x + (0.5f + 0.5f * sinf(t * 1.6f)) * bs.x;
        dl->PushClipRect(bp, bp + bs, true);
        draw_glow(dl, ImVec2(sx - 160 * S, bp.y - 30 * S), ImVec2(sx + 160 * S, bp.y + bs.y + 30 * S), IM_COL32(255, 255, 255, 30));
        dl->PopClipRect();
    }
    ImVec2 dot = bp + ImVec2(20 * S, barH / 2);
    draw_glow(dl, dot, (run ? 16 + 6 * pulse : 10) * S, IM_COL32(255, 255, 255, run ? 150 : 40));
    dl->AddCircleFilled(dot, 4 * S, run ? with_alpha(C_TEXT, 0.5f + 0.5f * pulse) : IM_COL32(255, 255, 255, 90));
    std::string bar = run ? A->status : (A->capture >= 0 ? T("Capture : survole l'endroit dans le jeu et appuie sur F8", "Capture: hover the spot in the game and press F8")
                                                          : T("Prêt", "Ready"));
    dl->AddText(F_BODY, F_BODY->FontSize, bp + ImVec2(34 * S, (barH - F_BODY->FontSize) / 2), run ? C_TEXT : C_MUTED, bar.c_str());
    std::string brandS = strf("%s · build %s · %s", IS_TEST ? "LUNA ENCODER · TEST" : "LUNA ENCODER · C++", BUILD_NAME, BUILD_STAMP);
    const char* brand = brandS.c_str();
    ImVec2 bt = F_SMALL->CalcTextSizeA(F_SMALL->FontSize, FLT_MAX, 0, brand);
    ImVec2 bpos = bp + ImVec2(bs.x - bt.x - 18 * S, (barH - bt.y) / 2);
    dl->AddText(F_SMALL, F_SMALL->FontSize, bpos, C_MUTED, brand);
    // les couleurs de l'image en petites cases, qui ondulent
    int nv = A->vivid.empty() ? 0 : (int)A->vivid.size();
    for (int i = 0; i < nv; i++) {
        float wv = sinf(t * 3 - i * 0.7f) * 2 * S;
        ImVec2 q(bpos.x - 16 * S - (nv - i) * 12 * S, bp.y + barH / 2 + wv);
        ImU32 col = anim_col(ImGui::GetID("barv") + i * 8, vivid_col(i, 255), 3.f);
        dl->AddRectFilled(q - ImVec2(4, 4) * S, q + ImVec2(4, 4) * S, col, 1.5f * S);
    }
    ImGui::End();
    draw_toasts();
    draw_intro(ds);
}

// ======================================================================== evenements (F6-F9, lanceur, Ctrl+V...)
static void pump_events() {
    std::vector<int> keys;
    A->hotkeys.drain(keys);
    for (int k : keys) {
        if (k == VK_F8 && A->capture >= 0 && A->capture < (int)A->steps.size() && !A->runner.running) {
            POINT p;
            GetCursorPos(&p);
            Step& s = A->steps[A->capture];
            s.x = p.x; s.y = p.y; s.hasPos = true;
            A->sel = A->capture;
            set_status(strf(T("Position de « %s » capturée : (%d, %d).", "Position of « %s » captured: (%d, %d)."), s.name.c_str(), p.x, p.y));
            toast(A->status);
            A->capture = -1;
            mark_dirty();
        } else if ((k == VK_F6 || k == VK_F7) && !A->runner.running) {
            start_run(k == VK_F6, true);
        } else if (k == VK_F9) {
            if (A->runner.running) add_log(T("Arrêt demandé (F9).", "Stop requested (F9)."));
            overlay_close();
            A->capture = -1;
        }
    }
    std::vector<RunMsg> msgs;
    A->runner.drain(msgs);
    for (auto& m : msgs) {
        if (m.kind == 0) set_status(m.text);
        else if (m.kind == 1) add_log(m.text);
        else {
            set_status(m.text); add_log(m.text); toast(m.text);
            if (A->runner.completed && A->runAll) {  // tout est passe : le jeu a maintenant cette liste
                A->importedHash = A->runHash;
                mark_dirty();
                toast(T("Couleurs à jour dans le jeu", "Colors up to date in the game"));
            }
        }
    }
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && A->page == P_ENCODER) paste_image();
    if (!io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false) && A->page == P_IMPORT) undo_delete();
    if (!g_droppedFile.empty()) { load_image_path(g_droppedFile); g_droppedFile.clear(); }
    if (A->dirtyEnc && now() >= A->encAt) run_encode();
    if (A->dirtyCfg && now() >= A->saveAt && !g_selftest) save_config();
}

// ======================================================================== style
static void setup_style() {
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 12; st.ChildRounding = 10; st.FrameRounding = 8; st.PopupRounding = 12;
    st.GrabRounding = 6; st.ScrollbarRounding = 6; st.TabRounding = 8;
    st.FramePadding = ImVec2(10, 7); st.ItemSpacing = ImVec2(10, 10); st.ItemInnerSpacing = ImVec2(8, 6);
    st.WindowPadding = ImVec2(18, 18); st.ScrollbarSize = 10; st.GrabMinSize = 14;
    st.WindowBorderSize = 1; st.ChildBorderSize = 1; st.PopupBorderSize = 1; st.FrameBorderSize = 0;
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = ImVec4(0.95f, 0.95f, 0.95f, 1);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.55f, 0.55f, 1);
    c[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = ImVec4(0.07f, 0.07f, 0.07f, 0.97f);
    c[ImGuiCol_Border] = ImVec4(1, 1, 1, 0.10f);
    c[ImGuiCol_FrameBg] = ImVec4(1, 1, 1, 0.06f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(1, 1, 1, 0.10f);
    c[ImGuiCol_FrameBgActive] = ImVec4(1, 1, 1, 0.14f);
    c[ImGuiCol_Button] = ImVec4(1, 1, 1, 0.06f);
    c[ImGuiCol_ButtonHovered] = ImVec4(1, 1, 1, 0.12f);
    c[ImGuiCol_ButtonActive] = ImVec4(1, 1, 1, 0.18f);
    c[ImGuiCol_Header] = ImVec4(1, 1, 1, 0.92f);
    c[ImGuiCol_HeaderHovered] = ImVec4(1, 1, 1, 0.10f);
    c[ImGuiCol_HeaderActive] = ImVec4(1, 1, 1, 0.16f);
    c[ImGuiCol_CheckMark] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_SliderGrab] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.85f, 0.85f, 0.85f, 1);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.14f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.24f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1, 1, 1, 0.34f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(1, 1, 1, 0.25f);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.6f);
    c[ImGuiCol_DragDropTarget] = ImVec4(1, 1, 1, 0.9f);
    c[ImGuiCol_NavHighlight] = ImVec4(1, 1, 1, 0.5f);
    st.ScaleAllSizes(S);
}

static void setup_fonts() {
    ImGuiIO& io = ImGui::GetIO();
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x0152, 0x0153, 0x2013, 0x2014, 0x2018, 0x201E, 0x2022, 0x2022, 0x2026, 0x2026, 0x2190, 0x2193, 0x25CF, 0x25CF, 0};
    auto load = [&](const char* file, float size) -> ImFont* {
        std::string p = std::string("C:\\Windows\\Fonts\\") + file;
        if (GetFileAttributesA(p.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
        return io.Fonts->AddFontFromFileTTF(p.c_str(), size * S, nullptr, ranges);
    };
    F_BODY = load("segoeui.ttf", 16);
    if (!F_BODY) F_BODY = io.Fonts->AddFontDefault();
    F_SMALL = load("seguisb.ttf", 12.5f);
    if (!F_SMALL) F_SMALL = F_BODY;
    F_BIG = load("segoeuil.ttf", 32);
    if (!F_BIG) F_BIG = F_BODY;
    F_TITLE = load("segoeuil.ttf", 30);
    if (!F_TITLE) F_TITLE = F_BIG;
    F_MONO = load("consola.ttf", 14);
    if (!F_MONO) F_MONO = F_BODY;
    io.FontDefault = F_BODY;
}

// ======================================================================== fenetre Windows
static LRESULT WINAPI wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return true;
    switch (m) {
    case WM_SIZE:
        if (w == SIZE_MINIMIZED) return 0;
        g_resizeW = (UINT)LOWORD(l);
        g_resizeH = (UINT)HIWORD(l);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize.x = (LONG)(1180 * S);
        mm->ptMinTrackSize.y = (LONG)(760 * S);
        return 0;
    }
    case WM_DROPFILES: {
        wchar_t p[MAX_PATH];
        if (DragQueryFileW((HDROP)w, 0, p, MAX_PATH)) g_droppedFile = p;
        DragFinish((HDROP)w);
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((w & 0xfff0) == SC_KEYMENU) return 0;
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic));

    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, wnd_proc, 0, 0, inst, LoadIconW(inst, MAKEINTRESOURCEW(1)), LoadCursor(nullptr, IDC_ARROW),
                   nullptr, nullptr, L"Cv2PrinterApp", LoadIconW(inst, MAKEINTRESOURCEW(1))};
    RegisterClassExW(&wc);
    S = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    if (S < 1.f) S = 1.f;
    int ww = (int)(1400 * S), wh = (int)(900 * S);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    ww = ImMin(ww, (int)(wa.right - wa.left));
    wh = ImMin(wh, (int)(wa.bottom - wa.top));
    g_hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, widen(strf("%s - build %s", IS_TEST ? "Luna Encoder (test)" : "Luna Encoder", BUILD_NAME)).c_str(), WS_OVERLAPPEDWINDOW, wa.left + (wa.right - wa.left - ww) / 2,
                             wa.top + (wa.bottom - wa.top - wh) / 2, ww, wh, nullptr, nullptr, inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /* barre de titre sombre */, &dark, sizeof(dark));
    if (!create_device(g_hwnd)) { MessageBoxW(nullptr, L"DirectX 11 indisponible.", L"Luna Encoder", MB_ICONERROR); return 1; }
    ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(g_hwnd);
    DragAcceptFiles(g_hwnd, TRUE);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    setup_style();
    setup_fonts();
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    make_backdrop();
    make_glow();

    App app;
    A = &app;
    g_selftest = GetEnvironmentVariableW(L"CV2_SELFTEST", nullptr, 0) > 0;
    load_config();
    restore_last_image();
    strncpy_s(A->addKey, key_display("Entrée").c_str(), _TRUNCATE);
    A->colors = parse_palette(A->palette);
    A->hotkeys.start(&A->runner);
    // intro au lancement (pas pendant le test automatique, sauf si CV2_INTRO est mis)
    g_intro = !g_selftest || GetEnvironmentVariableW(L"CV2_INTRO", nullptr, 0) > 0;
    g_introT0 = 0;
    A->pageT0 = g_intro ? INTRO_OUT + 0.2f : 0.f;
    g_logoT0 = g_intro ? INTRO_OUT + 0.1f : 0.f;

    // test automatique (pour verifier le .exe) : CV2_SELFTEST=fichier
    wchar_t selftest[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"CV2_SELFTEST", selftest, MAX_PATH);
    int frames = 0;
    // pour les captures du test : CV2_SHOTS=10,40,90 (images a ces frames) et CV2_MOUSE=x,y (souris simulee)
    std::vector<int> shotFrames;
    float fakeMx = -1, fakeMy = -1;
    {
        wchar_t buf[256] = L"";
        if (GetEnvironmentVariableW(L"CV2_SHOTS", buf, 256)) {
            std::wstring s = buf;
            size_t i = 0;
            while (i < s.size()) { shotFrames.push_back(_wtoi(s.c_str() + i)); size_t j = s.find(L',', i); if (j == std::wstring::npos) break; i = j + 1; }
        }
        if (GetEnvironmentVariableW(L"CV2_MOUSE", buf, 256)) swscanf_s(buf, L"%f,%f", &fakeMx, &fakeMy);
    }

    bool done = false;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;
        if (g_resizeW != 0 && g_resizeH != 0) {
            cleanup_rtv();
            g_swap->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            create_rtv();
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        if (selftest[0] && fakeMx >= 0) ImGui::GetIO().AddMousePosEvent(fakeMx * S, fakeMy * S);
        // test : CV2_WHEEL=n tourne la molette de n crans d'un coup a la frame 45 (avec CV2_MOUSE = ou est la souris)
        static int fakeWheel = [] { wchar_t b[16] = L""; return GetEnvironmentVariableW(L"CV2_WHEEL", b, 16) ? _wtoi(b) : 0; }();
        if (selftest[0] && frames == 45 && fakeWheel) ImGui::GetIO().AddMouseWheelEvent(0, (float)fakeWheel);
        ImGui::NewFrame();
        pump_events();
        frame();
        ImGui::Render();
        const float clear[4] = {0, 0, 0, 1};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        if (selftest[0] && (frames == 55 || frames == 115)) {
            wchar_t shot[8] = L"";
            if (GetEnvironmentVariableW(L"CV2_SHOT", shot, 8)) save_backbuffer(std::wstring(selftest) + (frames == 55 ? L"_enc.png" : L"_imp.png"));
        }
        if (selftest[0] && std::find(shotFrames.begin(), shotFrames.end(), frames) != shotFrames.end())
            save_backbuffer(std::wstring(selftest) + L"_f" + std::to_wstring(frames) + L".png");
        g_swap->Present(1, 0);

        if (selftest[0]) {
            frames++;
            if (frames == 30 && GetEnvironmentVariableW(L"CV2_KEEPIMG", nullptr, 0) == 0) {  // charge une image de test, l'encode, envoie les couleurs a l'import
                Img im;
                im.w = im.h = 32;
                im.px.assign(32 * 32 * 4, 255);
                for (int y = 0; y < 32; y++)
                    for (int x = 0; x < 32; x++)
                        if ((x - 16) * (x - 16) + (y - 16) * (y - 16) < 100) { uint8_t* q = &im.px[(y * 32 + x) * 4]; q[0] = 255; q[1] = 133; q[2] = 94; }
                set_image(im, "selftest");
                A->encAt = 0;
            }
            if (frames == 40 && GetEnvironmentVariableW(L"CV2_SIM", nullptr, 0) > 0) { A->simOn = true; A->simT0 = now(); }
            if (frames == 45 && GetEnvironmentVariableW(L"CV2_FRESH", nullptr, 0) > 0) A->importedHash = colors_hash(A->colors);  // simule "deja importe"
            if (frames == 45 && GetEnvironmentVariableW(L"CV2_CALC", nullptr, 0) > 0) A->showCalc = true;  // montre le calcul des lignes
            if (frames == 45 && GetEnvironmentVariableW(L"CV2_BADCOLOR", nullptr, 0) > 0 && A->colors.size() > 1) {  // simule un import abime
                A->colors[0] = RGB{255, 0, 0};
                A->colors.pop_back();
            }
            if (frames == 45 && GetEnvironmentVariableW(L"CV2_PRINTER", nullptr, 0) > 0) A->viewPrinter = true;  // vue "Comme le printer"
            if (frames == 45 && GetEnvironmentVariableW(L"CV2_STALEPAGE", nullptr, 0) > 0) A->page = P_IMPORT;
            if (frames == 45 && GetEnvironmentVariableW(L"CV2_RUNTEST", nullptr, 0) > 0) {  // un vrai lancement, mais avec une seule etape "attendre" : aucun clic, aucune frappe
                Step w; w.type = ST_WAIT; w.wait = 0.05f;
                A->steps.assign(1, w);
                A->countdown = 0; A->pause = 0; A->dry = GetEnvironmentVariableW(L"CV2_DRY", nullptr, 0) > 0;
                start_run(false, false);
            }
            if (frames == 60 && GetEnvironmentVariableW(L"CV2_SIM", nullptr, 0) == 0) {  // les couleurs doivent deja etre dans l'import (mise a jour automatique)
                A->page = P_IMPORT;
                A->pageT0 = now();
            }
            static int endFrame = [] { wchar_t b[16] = L""; return GetEnvironmentVariableW(L"CV2_FRAMES", b, 16) ? ImMax(120, _wtoi(b)) : 120; }();
            if (frames == endFrame) {
                std::string out = strf("{\"rows\": %d, \"colors\": %d, \"import_colors\": %d, \"first_line\": %d, \"page\": %d, \"lang\": %d, \"restored\": \"%s\", \"test\": %d, \"raw_len\": %zu, \"rle_len\": %zu, \"rle_ok\": %d, \"stale\": %d, \"filled\": %d, \"size\": \"%dx%d\", \"bg\": %d, \"text_len\": %zu, \"rle_active\": %d, \"padded\": %d, \"first\": \"%d,%d\", \"join_changed\": %d, \"join_mode\": %d, \"rle_max\": %d, \"fill\": %d, \"chk_short\": %d, \"chk_long\": %d, \"chk_bad\": %d, \"need_rle\": %d, \"chk_chars\": %d, \"max_line\": %d, \"fit_rows\": %d, \"fit_px\": %d, \"pr_size\": \"%dx%d\", \"pr_diff\": %d, \"pr_bad\": %d, \"pr_cut\": %d, \"pr_nocolor\": %d, \"pr_coldiff\": %d, \"pr_stop\": %d, \"pr_import\": %d}\n",
                                       A->res.H, (int)A->res.pal.size(), (int)A->colors.size(), A->res.firstY, (int)A->page, g_lang, g_restored.c_str(), (int)IS_TEST, A->rawLen, A->rleLen, (int)A->rleOk, (int)colors_stale(), A->res.filled, A->res.W, A->res.H, (int)A->res.hasBg, use_rle() ? A->rleLen : A->rawLen, (int)use_rle(), (int)A->res.padded, A->res.firstX, A->res.firstY, A->joinChanged, A->joinMode, A->rleMax, A->fillCount, A->chkShort, A->chkLong, A->chkBad, (int)A->needRle, A->chkChars, A->maxLine, A->fitRows, A->fitPx,
                                       A->prW, A->prH, A->prDiff, A->prBad, A->prCut, A->prNoColor, A->prColDiff, (int)A->prStop, (int)A->prFromImport);
                write_file(selftest, out);
                if (GetEnvironmentVariableW(L"CV2_DUMP", nullptr, 0) > 0) {  // pour les verifications : le texte et les couleurs tels qu'ils sont encodes
                    write_file(std::wstring(selftest) + L".rows.txt", join_rows(A->plainRows.empty() ? A->res.rows : A->plainRows));
                    write_file(std::wstring(selftest) + L".pal.txt", palette_hex(A->res));
                    write_file(std::wstring(selftest) + L".text.txt", out_text());   // le texte exactement comme « Copier le texte »
                    write_file(std::wstring(selftest) + L".calc.txt", A->calcText);  // le calcul de chaque ligne
                }
                done = true;
            }
        }
    }
    if (!selftest[0]) save_config();
    A->runner.request_stop();
    overlay_close();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    safe_release(A->preview);
    safe_release(A->prTex);
    safe_release(g_sharpSamp);
    safe_release(g_backdrop);
    safe_release(g_glow);
    cleanup_rtv();
    safe_release(g_swap);
    safe_release(g_ctx);
    safe_release(g_dev);
    DestroyWindow(g_hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    safe_release(g_wic);
    CoUninitialize();
    return 0;
}
