// Luna Encoder (C++) - import automatique des couleurs : clics, touches, texte, raccourcis F6-F8 et touche stop.
#pragma once
#include "common.h"
#include "encoder.h"
#include "json.h"
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

// ---------------------------------------------------------------- etapes
enum StepType { ST_CLICK = 0, ST_TYPE, ST_KEY, ST_WAIT };

struct Step {
    StepType type = ST_CLICK;
    std::string name;     // clic : son nom
    bool hasPos = false;  // clic : position capturee ?
    int x = 0, y = 0;
    bool dbl = false, right = false;
    std::string fmt = "hex";      // ecrire la couleur : format
    std::string key = "Entrée";   // touche (ou combinaison)
    float hold = 0.f;             // touche maintenue (s)
    float wait = 0.5f;            // attendre (s)
};

struct FmtDef { const char* id; const char* fr; const char* en; };
static const FmtDef FORMATS[] = {
    {"hex", "FF855E (hex)", "FF855E (hex)"},
    {"#hex", "#FF855E (hex avec #)", "#FF855E (hex with #)"},
    {"rgb", "255,133,94 (R,G,B)", "255,133,94 (R,G,B)"},
    {"rgb01", "1.00,0.52,0.37 (0-1)", "1.00,0.52,0.37 (0-1)"},
    {"r", "R seul (0-255)", "R only (0-255)"},
    {"g", "G seul (0-255)", "G only (0-255)"},
    {"b", "B seul (0-255)", "B only (0-255)"},
    {"r01", "R seul (0-1)", "R only (0-1)"},
    {"g01", "G seul (0-1)", "G only (0-1)"},
    {"b01", "B seul (0-1)", "B only (0-1)"},
};
static const int FORMAT_COUNT = (int)(sizeof(FORMATS) / sizeof(FORMATS[0]));

inline int format_index(const std::string& id) {
    for (int i = 0; i < FORMAT_COUNT; i++) if (id == FORMATS[i].id) return i;
    return 0;
}

inline std::string format_color(const std::string& fmt, const RGB& c) {
    char b[64];
    if (fmt == "#hex") snprintf(b, sizeof(b), "#%02X%02X%02X", c[0], c[1], c[2]);
    else if (fmt == "rgb") snprintf(b, sizeof(b), "%d,%d,%d", c[0], c[1], c[2]);
    else if (fmt == "rgb01") snprintf(b, sizeof(b), "%.2f,%.2f,%.2f", c[0] / 255.0, c[1] / 255.0, c[2] / 255.0);
    else if (fmt == "r") snprintf(b, sizeof(b), "%d", c[0]);
    else if (fmt == "g") snprintf(b, sizeof(b), "%d", c[1]);
    else if (fmt == "b") snprintf(b, sizeof(b), "%d", c[2]);
    else if (fmt == "r01") snprintf(b, sizeof(b), "%.2f", c[0] / 255.0);
    else if (fmt == "g01") snprintf(b, sizeof(b), "%.2f", c[1] / 255.0);
    else if (fmt == "b01") snprintf(b, sizeof(b), "%.2f", c[2] / 255.0);
    else snprintf(b, sizeof(b), "%02X%02X%02X", c[0], c[1], c[2]);
    return b;
}

// ---------------------------------------------------------------- touches
struct NamedKey { const char* name; WORD vk; };
static const NamedKey NAMED_KEYS[] = {
    {"entrée", 0x0D}, {"entree", 0x0D}, {"enter", 0x0D}, {"tab", 0x09}, {"échap", 0x1B}, {"Échap", 0x1B}, {"echap", 0x1B},
    {"esc", 0x1B}, {"escape", 0x1B}, {"espace", 0x20}, {"space", 0x20}, {"retour arrière", 0x08}, {"retour arriere", 0x08},
    {"backspace", 0x08}, {"suppr", 0x2E}, {"delete", 0x2E}, {"del", 0x2E}, {"inser", 0x2D}, {"insert", 0x2D},
    {"début", 0x24}, {"debut", 0x24}, {"home", 0x24}, {"fin", 0x23}, {"end", 0x23}, {"page haut", 0x21}, {"pageup", 0x21},
    {"page up", 0x21}, {"page bas", 0x22}, {"pagedown", 0x22}, {"page down", 0x22}, {"haut", 0x26}, {"up", 0x26},
    {"bas", 0x28}, {"down", 0x28}, {"gauche", 0x25}, {"left", 0x25}, {"droite", 0x27}, {"right", 0x27},
    {"ctrl", 0x11}, {"control", 0x11}, {"shift", 0x10}, {"maj", 0x10}, {"alt", 0x12}, {"win", 0x5B},
};
inline std::atomic<int> g_stopKey{VK_F9};   // la touche qui arrete l'import : l'utilisateur peut la changer
static const char* KEY_SUGGESTIONS[] = {"Entrée", "Échap", "Tab", "Espace", "Retour arrière", "Suppr", "Ctrl+A", "Ctrl+V",
                                        "E", "F", "Q", "R", "Haut", "Bas", "Gauche", "Droite", "Shift+Tab"};

inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
inline std::string lower_ascii(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

inline int vk_of(const std::string& name) {
    std::string n = lower_ascii(trim(name));
    if (n.empty()) return -1;
    for (auto& k : NAMED_KEYS) if (n == k.name) return k.vk;
    if (n.size() == 1 && ((n[0] >= 'a' && n[0] <= 'z') || (n[0] >= '0' && n[0] <= '9'))) return (int)toupper((unsigned char)n[0]);
    if (n[0] == 'f' && n.size() <= 3) {
        int k = atoi(n.c_str() + 1);
        if (k >= 1 && k <= 24 && std::all_of(n.begin() + 1, n.end(), ::isdigit)) return 0x6F + k;
    }
    for (const char* pre : {"pavé", "pave", "num"}) {
        size_t L = strlen(pre);
        if (n.compare(0, L, pre) == 0) {
            std::string rest = trim(n.substr(L));
            if (rest.size() == 1 && isdigit((unsigned char)rest[0])) return 0x60 + (rest[0] - '0');
        }
    }
    return -1;
}

inline std::string vk_name(int vk, bool english) {
    struct N { int vk; const char* fr; const char* en; };
    static const N names[] = {{0x0D, "Entrée", "Enter"}, {0x09, "Tab", "Tab"}, {0x1B, "Échap", "Esc"}, {0x20, "Espace", "Space"},
                              {0x08, "Retour arrière", "Backspace"}, {0x2E, "Suppr", "Delete"}, {0x2D, "Inser", "Insert"},
                              {0x24, "Début", "Home"}, {0x23, "Fin", "End"}, {0x21, "Page haut", "Page Up"}, {0x22, "Page bas", "Page Down"},
                              {0x26, "Haut", "Up"}, {0x28, "Bas", "Down"}, {0x25, "Gauche", "Left"}, {0x27, "Droite", "Right"},
                              {0x11, "Ctrl", "Ctrl"}, {0x10, "Shift", "Shift"}, {0x12, "Alt", "Alt"}, {0x5B, "Win", "Win"}};
    for (auto& n : names) if (n.vk == vk) return english ? n.en : n.fr;
    if ((vk >= 0x41 && vk <= 0x5A) || (vk >= 0x30 && vk <= 0x39)) return std::string(1, (char)vk);
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x6F);
    if (vk >= 0x60 && vk <= 0x69) return std::string(english ? "Num " : "Pavé ") + std::to_string(vk - 0x60);
    return "";
}
inline std::string stop_name() { return vk_name(g_stopKey, g_lang == 1); }

inline std::vector<std::string> split_plus(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '+') { if (!trim(cur).empty()) out.push_back(trim(cur)); cur.clear(); }
        else cur += c;
    }
    if (!trim(cur).empty()) out.push_back(trim(cur));
    return out;
}

// "Ctrl+Shift+E" -> codes de touches. Renvoie un message d'erreur clair si quelque chose ne va pas.
inline bool parse_combo(const std::string& text, std::vector<WORD>& vks, std::string& err) {
    vks.clear();
    auto parts = split_plus(text);
    if (parts.empty()) { err = T("aucune touche écrite", "no key written"); return false; }
    for (auto& p : parts) {
        int vk = vk_of(p);
        if (vk < 0) {
            err = strf(T("touche inconnue : « %s » (exemples : E, Ctrl+A, F2, Espace, Haut)",
                         "unknown key: « %s » (examples: E, Ctrl+A, F2, Space, Up)"), p.c_str());
            return false;
        }
        for (int r : {VK_F6, VK_F7, VK_F8, g_stopKey.load()})
            if (vk == r) {
                err = strf(T("F6, F7, F8 et %s sont réservées (tester, lancer, capturer, arrêter)", "F6, F7, F8 and %s are reserved (test, run, capture, stop)"), stop_name().c_str());
                return false;
            }
        vks.push_back((WORD)vk);
    }
    return true;
}

// Windows ne distingue pas les touches envoyees par l'appli (etapes, Ctrl+V) de celles du joueur : l'import s'arreterait tout seul
inline bool stop_key_ok(int vk, const std::vector<Step>& steps) {
    if (vk == 'V' || vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || (vk >= VK_F6 && vk <= VK_F8) || vk_name(vk, false).empty()) return false;
    for (auto& s : steps)
        if (s.type == ST_KEY) for (auto& p : split_plus(s.key)) if (vk_of(p) == vk) return false;
    return true;
}

// nom de touche affiche dans la langue choisie
inline std::string key_display(const std::string& combo) {
    std::vector<WORD> vks;
    std::string err;
    if (!parse_combo(combo, vks, err)) return combo;
    std::string out;
    for (size_t i = 0; i < vks.size(); i++) { if (i) out += "+"; out += vk_name(vks[i], g_lang == 1); }
    return out;
}

// ---------------------------------------------------------------- souris / clavier (SendInput)
inline void send_mouse(DWORD flags) {
    INPUT i{};
    i.type = INPUT_MOUSE;
    i.mi.dwFlags = flags;
    SendInput(1, &i, sizeof(INPUT));
}
inline bool is_extended(WORD vk) {
    return vk == 0x21 || vk == 0x22 || vk == 0x23 || vk == 0x24 || vk == 0x25 || vk == 0x26 || vk == 0x27 || vk == 0x28 ||
           vk == 0x2D || vk == 0x2E || vk == 0x5B;
}
inline void send_key(WORD vk, bool up) {
    INPUT i{};
    i.type = INPUT_KEYBOARD;
    i.ki.wVk = vk;
    i.ki.wScan = (WORD)MapVirtualKeyW(vk, 0);
    i.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (is_extended(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    SendInput(1, &i, sizeof(INPUT));
}
inline void do_click(int x, int y, bool right, bool dbl) {
    SetCursorPos(x, y);
    Sleep(50);
    DWORD dn = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN, up = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
    for (int n = 0; n < (dbl ? 2 : 1); n++) {
        send_mouse(dn);
        Sleep(40);
        send_mouse(up);
        if (dbl && n == 0) Sleep(60);
    }
}
inline void press_combo(const std::vector<WORD>& vks, float hold) {
    for (WORD vk : vks) { send_key(vk, false); Sleep(20); }
    if (hold > 0) Sleep((DWORD)(hold * 1000));
    for (auto it = vks.rbegin(); it != vks.rend(); ++it) { send_key(*it, true); Sleep(20); }
}
inline void type_text(const std::string& utf8) {
    for (wchar_t ch : widen(utf8)) {
        INPUT in[2]{};
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wScan = in[1].ki.wScan = ch;
        in[0].ki.dwFlags = KEYEVENTF_UNICODE;
        in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
        Sleep(20);
    }
}
inline void paste_text(const std::string& utf8) {
    clipboard_set_text(utf8);
    Sleep(50);
    press_combo({VK_CONTROL, 'V'}, 0);
}
inline bool mouse_in_corner() {
    POINT p;
    GetCursorPos(&p);
    return p.x <= 2 && p.y <= 2;
}

// ---------------------------------------------------------------- texte des etapes
inline std::string step_label(const Step& s) {
    switch (s.type) {
    case ST_CLICK: {
        const char* kind = s.dbl ? T("Double-clic", "Double-click") : (s.right ? T("Clic droit", "Right-click") : T("Clic", "Click"));
        std::string where = s.hasPos ? strf("(%d, %d)", s.x, s.y) : T("position à capturer (F8)", "position to capture (F8)");
        return strf("%s %s « %s » → %s", kind, T("sur", "on"), s.name.c_str(), where.c_str());
    }
    case ST_TYPE: return strf("%s : %s", T("Écrire la couleur", "Type the color"), g_lang ? FORMATS[format_index(s.fmt)].en : FORMATS[format_index(s.fmt)].fr);
    case ST_KEY:
        return s.hold > 0 ? strf("%s : %s (%s %.1f s)", T("Touche", "Key"), key_display(s.key).c_str(), T("maintenue", "held"), s.hold)
                          : strf("%s : %s", T("Touche", "Key"), key_display(s.key).c_str());
    default: return strf("%s %.1f s", T("Attendre", "Wait"), s.wait);
    }
}

inline std::vector<Step> default_steps() {
    // exemple pour une rangee de markers ou un clic fait passer au marker suivant
    auto click = [](const char* fr, const char* en, bool dbl) { Step s; s.type = ST_CLICK; s.name = T(fr, en); s.dbl = dbl; return s; };
    auto wait = [](float w) { Step s; s.type = ST_WAIT; s.wait = w; return s; };
    std::vector<Step> v;
    v.push_back(click("le marker (ouvrir son menu)", "the marker (open its menu)", false));
    v.push_back(wait(0.6f));
    v.push_back(click("la case de la couleur", "the color box", false));
    v.push_back(wait(0.5f));
    v.push_back(click("le texte de la couleur", "the color text", true));
    v.push_back(wait(0.2f));
    { Step s; s.type = ST_TYPE; s.fmt = "hex"; v.push_back(s); }
    { Step s; s.type = ST_KEY; s.key = "Entrée"; v.push_back(s); }
    v.push_back(wait(0.4f));
    v.push_back(click("fermer le menu", "close the menu", false));
    v.push_back(wait(0.5f));
    v.push_back(click("passer au marker suivant", "go to the next marker", false));
    v.push_back(wait(1.0f));
    return v;
}

// ---------------------------------------------------------------- presets 1920x1080 et 2560x1440
// Deux series de clics releves dans le jeu en plein ecran, mises a la taille de la zone du jeu. A partir de 1440 de haut : la 2e.
inline bool preset_1440(RECT game) { return game.bottom - game.top >= 1440; }
inline std::vector<Step> preset_steps(RECT game = {0, 0, 1920, 1080}) {
    const bool big = preset_1440(game);
    std::vector<Step> v;
    auto click = [&](const char* name, int x, int y, bool right = false, bool dbl = false) {
        Step s; s.name = name; s.hasPos = true; s.right = right; s.dbl = dbl;
        s.x = game.left + MulDiv(x, game.right - game.left, big ? 2560 : 1920);
        s.y = game.top + MulDiv(y, game.bottom - game.top, big ? 1440 : 1080);
        v.push_back(s);
    };
    auto key = [&](const char* k) { Step s; s.type = ST_KEY; s.key = k; v.push_back(s); };
    auto wait = [&](float t) { Step s; s.type = ST_WAIT; s.wait = t; v.push_back(s); };
    auto color = [&] { Step s; s.type = ST_TYPE; v.push_back(s); };
    if (big) {
        click(T("le marker (ouvrir son menu)", "the marker (open its menu)"), 1280, 720);
        wait(0.5f);
        click(T("la case de la couleur", "the color box"), 335, 469);
        wait(0.4f);
        click("custom", 1874, 1191);
        wait(0.3f);
        click("color entry", 1800, 904);
        wait(0.2f);
        click("color highlight", 1788, 908, false, true);
        wait(0.3f);
        color();
        wait(0.2f);
        click("done", 1848, 1056);
        wait(0.3f);
        key("F");
        wait(0.4f);
        click("next", 1279, 721, true);
        wait(0.2f);
        return v;
    }
    click("1", 960, 534);
    click("1", 286, 362);
    click("1", 1368, 858);
    click("1", 1352, 670);
    key("Ctrl+A");
    color();
    click("1", 1366, 768);
    key("Échap");
    click("1", 887, 531, true);
    return v;
}
// shortcut: ecrans 16:9 seulement (1 % pres, pour 1366x768), mesurer d'autres clics pour l'ultra-large ou le 16:10
inline bool preset_fits(RECT game) {
    int w = game.right - game.left, h = game.bottom - game.top;
    return h > 0 && abs(w * 9 - h * 16) * 100 <= h * 16;
}
// la zone de l'ecran ou le jeu s'affiche (tout son ecran s'il est reduit) ; faux s'il n'est pas ouvert
inline bool game_rect(RECT& r) {
    HWND h = FindWindowW(L"UnityWndClass", L"Rec Room");
    if (!h) return false;
    if (IsIconic(h)) {
        if ((GetWindowLongW(h, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return false;   // jeu en fenetre et reduit : sa place est inconnue
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return false;
        r = mi.rcMonitor;
        return true;
    }
    POINT o{0, 0};
    if (!GetClientRect(h, &r) || !ClientToScreen(h, &o)) return false;
    OffsetRect(&r, o.x, o.y);
    return true;
}

// lecture / ecriture au meme format que la version Python (import_couleurs.json)
inline JVal step_to_json(const Step& s) {
    JVal o = JVal::O();
    switch (s.type) {
    case ST_CLICK:
        o.set("type", JVal::S("click"));
        o.set("name", JVal::S(s.name));
        o.set("x", s.hasPos ? JVal::N(s.x) : JVal());
        o.set("y", s.hasPos ? JVal::N(s.y) : JVal());
        if (s.dbl) o.set("double", JVal::B(true));
        if (s.right) o.set("btn", JVal::S("right"));
        break;
    case ST_TYPE: o.set("type", JVal::S("type")); o.set("fmt", JVal::S(s.fmt)); break;
    case ST_KEY:
        o.set("type", JVal::S("key"));
        o.set("key", JVal::S(s.key));
        if (s.hold > 0) o.set("hold", JVal::N(s.hold));
        break;
    case ST_WAIT: o.set("type", JVal::S("wait")); o.set("s", JVal::N(s.wait)); break;
    }
    return o;
}

inline bool step_from_json(const JVal& o, Step& s) {
    std::string t = o.str("type");
    s = Step();
    if (t == "click") {
        s.type = ST_CLICK;
        s.name = o.str("name", "endroit");
        s.hasPos = !o.is_null_or_missing("x") && !o.is_null_or_missing("y");
        s.x = (int)o.num("x", 0);
        s.y = (int)o.num("y", 0);
        s.dbl = o.flag("double");
        s.right = o.str("btn") == "right";
    } else if (t == "type") { s.type = ST_TYPE; s.fmt = o.str("fmt", "hex"); }
    else if (t == "key") { s.type = ST_KEY; s.key = o.str("key", "Entrée"); s.hold = (float)o.num("hold", 0); }
    else if (t == "wait") { s.type = ST_WAIT; s.wait = (float)o.num("s", 0.5); }
    else return false;
    return true;
}

// lit les couleurs : une couleur hex par ligne (ou les lignes du site "1 -> #FF855E ...")
inline std::vector<RGB> parse_palette(const std::string& text) {
    std::vector<RGB> out;
    size_t i = 0;
    while (i <= text.size()) {
        size_t e = text.find('\n', i);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(i, e - i);
        // cherche 6 chiffres hex qui se suivent
        for (size_t k = 0; k + 6 <= line.size(); k++) {
            bool ok = true;
            for (size_t j = 0; j < 6; j++) if (!isxdigit((unsigned char)line[k + j])) { ok = false; break; }
            bool before = k == 0 || !isxdigit((unsigned char)line[k - 1]);
            bool after = k + 6 == line.size() || !isxdigit((unsigned char)line[k + 6]);
            if (ok && before && after) {
                unsigned v = (unsigned)strtoul(line.substr(k, 6).c_str(), nullptr, 16);
                out.push_back({(uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v});
                break;
            }
        }
        i = e + 1;
    }
    return out;
}

// ---------------------------------------------------------------- lanceur (thread)
struct RunMsg { int kind; std::string text; }; // 0 statut, 1 journal, 2 fini

class Runner {
public:
    std::atomic<bool> running{false};
    std::atomic<bool> stop{false};
    std::atomic<bool> completed{false};  // vrai si tout a ete fait jusqu'au bout pour de vrai (ni arrete, ni essai a blanc)
    std::atomic<int> cur{0}, total{0};

    void start(const std::vector<Step>& steps, const std::vector<RGB>& colors, int n, float pause, int countdown,
               float delay, bool paste, bool dry) {
        if (running) return;
        if (th.joinable()) th.join();
        stop = false;
        completed = false;
        running = true;
        cur = 0;
        total = n;
        th = std::thread([=, this] { job(steps, colors, n, pause, countdown, delay, paste, dry); });
    }
    void request_stop() { stop = true; cv.notify_all(); }
    void drain(std::vector<RunMsg>& out) {
        std::lock_guard<std::mutex> lk(m);
        out.insert(out.end(), msgs.begin(), msgs.end());
        msgs.clear();
    }
    ~Runner() { request_stop(); if (th.joinable()) th.join(); }

private:
    std::thread th;
    std::mutex m, wm;
    std::condition_variable cv;
    std::vector<RunMsg> msgs;

    void post(int k, const std::string& t) { std::lock_guard<std::mutex> lk(m); msgs.push_back({k, t}); }
    // attend sans bloquer l'arret : renvoie true si on a demande l'arret
    bool wait_s(float s) {
        std::unique_lock<std::mutex> lk(wm);
        return cv.wait_for(lk, std::chrono::milliseconds((int)(s * 1000)), [this] { return stop.load(); });
    }
    void finish(const std::string& t) { post(2, t); running = false; }

    void job(std::vector<Step> steps, std::vector<RGB> colors, int n, float pause, int countdown, float delay, bool paste, bool dry) {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);   // sinon les clics tombent a cote quand Windows agrandit l'affichage (125 %...)
        for (int t = countdown; t > 0; t--) {
            post(0, strf(T("Départ dans %d… Clique dans le jeu. (%s = arrêt)", "Starting in %d… Click in the game. (%s = stop)"), t, stop_name().c_str()));
            if (wait_s(1)) return finish(T("Arrêté avant le départ.", "Stopped before starting."));
        }
        if (delay > 0 && wait_s(delay)) return finish(T("Arrêté avant le départ.", "Stopped before starting."));
        for (int i = 0; i < n; i++) {
            cur = i;
            const RGB& col = colors[i];
            post(0, strf(T("Couleur %d/%d : %s", "Color %d/%d: %s"), i + 1, n, hex_of(col).c_str()));
            for (auto& s : steps) {
                if (stop || (!dry && mouse_in_corner())) return finish(strf(T("Arrêté à la couleur %d.", "Stopped at color %d."), i + 1));
                if (s.type == ST_WAIT) {
                    if (dry) { post(1, strf("%d : %s", i + 1, step_label(s).c_str())); continue; }
                    if (wait_s(s.wait)) return finish(strf(T("Arrêté à la couleur %d.", "Stopped at color %d."), i + 1));
                    continue;
                }
                if (dry) {
                    std::string what = s.type == ST_TYPE ? strf("%s « %s »", T("écrire", "type"), format_color(s.fmt, col).c_str()) : step_label(s);
                    post(1, strf("%d : %s", i + 1, what.c_str()));
                    continue;
                }
                if (s.type == ST_CLICK) do_click(s.x, s.y, s.right, s.dbl);
                else if (s.type == ST_TYPE) { std::string txt = format_color(s.fmt, col); paste ? paste_text(txt) : type_text(txt); }
                else if (s.type == ST_KEY) {
                    std::vector<WORD> vks;
                    std::string err;
                    if (parse_combo(s.key, vks, err)) press_combo(vks, s.hold);
                }
                if (wait_s(pause)) return finish(strf(T("Arrêté à la couleur %d.", "Stopped at color %d."), i + 1));
            }
        }
        cur = n;
        completed = !dry;
        finish(dry ? strf(T("Fini : %d couleur(s) (essai à blanc).", "Done: %d color(s) (dry run)."), n)
                   : strf(T("Fini : %d couleur(s) faite(s).", "Done: %d color(s)."), n));
    }
};

// ---------------------------------------------------------------- raccourcis F6-F8 et touche stop (meme dans le jeu)
class Hotkeys {
public:
    std::atomic<bool> quit{false};
    void start(Runner* r) {
        runner = r;
        th = std::thread([this] { loop(); });
    }
    void drain(std::vector<int>& out) {
        std::lock_guard<std::mutex> lk(m);
        out.insert(out.end(), ev.begin(), ev.end());
        ev.clear();
    }
    ~Hotkeys() { quit = true; if (th.joinable()) th.join(); }

private:
    Runner* runner = nullptr;
    std::thread th;
    std::mutex m;
    std::vector<int> ev;
    void loop() {
        bool prev[4] = {false, false, false, false};
        while (!quit) {
            const int keys[4] = {VK_F6, VK_F7, VK_F8, g_stopKey};
            for (int i = 0; i < 4; i++) {
                bool down = (GetAsyncKeyState(keys[i]) & 0x8000) != 0;
                if (down && !prev[i]) {
                    if (i == 3 && runner) runner->request_stop();
                    std::lock_guard<std::mutex> lk(m);
                    ev.push_back(keys[i]);
                }
                prev[i] = down;
            }
            Sleep(20);
        }
    }
};
