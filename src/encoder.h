// Luna Encoder (C++) - l'encodeur : image -> lignes de caracteres (1 caractere = 1 pixel).
// '0' = vide, puis 1-9, A-Z, a-z, puis 10 a 68 = la couleur (120 markers max).
// "./stop" a la fin.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

static const int ENC_MAX_COLORS = 120;  // 1-9, A-Z, a-z, puis 10 a 68 (le jeu a 121 markers en comptant le 0)

// Le nom de chaque marker (dans l'ordre) : 1-9, A-Z, a-z, puis 10, 11, ... 68 (2 chiffres).
inline const std::vector<std::string>& enc_codes() {
    static const std::vector<std::string> codes = [] {
        std::vector<std::string> c;
        const char* ascii = "123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
        for (const char* p = ascii; *p; p++) c.push_back(std::string(1, *p));
        for (int n = 10; n <= 68; n++) c.push_back(std::to_string(n));
        return c;
    }();
    return codes;
}

// En memoire, une ligne garde TOUJOURS 1 caractere par pixel, meme pour les markers a 2 chiffres :
// markers 1 a 61 = leur caractere (1-9 A-Z a-z) ; markers 62 a 120 = un octet 0x80.. qui n'est jamais montre.
// enc_name() donne le vrai nom ("10", "11"...) quand on ecrit le texte.
inline char enc_sym(int idx) { return idx < 61 ? enc_codes()[(size_t)idx][0] : (char)(0x80 + (idx - 61)); }
inline bool enc_is_wide(char c) { return (unsigned char)c >= 0x80; }
inline std::string enc_name(char c) {
    if (!enc_is_wide(c)) return std::string(1, c);
    size_t k = 61 + ((unsigned char)c - 0x80);
    return k < enc_codes().size() ? enc_codes()[k] : std::string("?");
}
// le nom d'un marker ("0", "A", "10"...) -> son caractere en memoire (0 si ce nom n'existe pas)
inline char enc_sym_of(const std::string& name) {
    static const std::unordered_map<std::string, char> m = [] {
        std::unordered_map<std::string, char> mm;
        mm["0"] = '0';
        for (int i = 0; i < (int)enc_codes().size(); i++) mm[enc_codes()[(size_t)i]] = enc_sym(i);
        return mm;
    }();
    auto it = m.find(name);
    return it == m.end() ? 0 : it->second;
}
inline bool enc_has_wide(const std::string& row) {
    for (char c : row) if (enc_is_wide(c)) return true;
    return false;
}
// une ligne en memoire -> la ligne du texte normal (les markers a 2 chiffres sont ecrits en entier)
inline std::string enc_text_row(const std::string& row) {
    if (!enc_has_wide(row)) return row;
    std::string out;
    out.reserve(row.size() * 2);
    for (char c : row) out += enc_name(c);
    return out;
}
static const char* ENC_STOP = "./stop";

struct Img {
    int w = 0, h = 0;
    std::vector<uint8_t> px; // RGBA
};

using RGB = std::array<uint8_t, 3>;

struct EncodeResult {
    int W = 0, H = 0;
    std::vector<uint8_t> grid;       // 0 = vide, k = couleur k (1..)
    std::vector<RGB> pal;            // pal[k-1] = couleur du caractere enc_codes()[k-1]
    std::vector<int> counts;         // pixels par couleur
    std::vector<std::string> rows;
    bool exact = false;
    int filled = 0;
    int firstX = -1, firstY = -1;    // premier pixel dessine (ligne, colonne), -1 = aucun
    bool hasBg = false;              // une couleur de fond a ete trouvee et mise en '0'
    RGB bg = {0, 0, 0};
    bool padded = false;             // l'image a ete mise au centre d'un canvas plus grand (rempli de '0')
    int origW = 0, origH = 0;        // taille de l'image avant le canvas
};

// Trouve la couleur du fond : la couleur la plus presente sur les bords de l'image.
// Renvoie false si le bord est deja transparent ou s'il n'y a pas de couleur de fond claire.
inline bool find_background(const Img& s, RGB& bg) {
    struct Bin { int n = 0; long r = 0, g = 0, b = 0; };
    std::unordered_map<int, Bin> bins;
    int total = 0, opaque = 0;
    auto add = [&](int x, int y) {
        const uint8_t* p = &s.px[((size_t)y * s.w + x) * 4];
        total++;
        if (p[3] < 128) return;
        opaque++;
        Bin& b = bins[((p[0] >> 4) << 8) | ((p[1] >> 4) << 4) | (p[2] >> 4)];
        b.n++; b.r += p[0]; b.g += p[1]; b.b += p[2];
    };
    for (int x = 0; x < s.w; x++) { add(x, 0); if (s.h > 1) add(x, s.h - 1); }
    for (int y = 1; y + 1 < s.h; y++) { add(0, y); if (s.w > 1) add(s.w - 1, y); }
    if (total == 0 || opaque * 2 < total) return false;  // le fond est deja transparent
    const Bin* best = nullptr;
    for (auto& [k, b] : bins) if (!best || b.n > best->n) best = &b;
    if (!best || best->n * 4 < total) return false;  // pas de vraie couleur de fond
    bg = {(uint8_t)(best->r / best->n), (uint8_t)(best->g / best->n), (uint8_t)(best->b / best->n)};
    return true;
}

// la couleur du fond devient vide ('0') : le marker ne la dessine pas
inline Img background_to_alpha(const Img& s, const RGB& bg, int tol) {
    Img o = s;
    for (size_t i = 0; i < o.px.size(); i += 4) {
        int dr = o.px[i] - bg[0], dg = o.px[i + 1] - bg[1], db = o.px[i + 2] - bg[2];
        if (dr * dr + dg * dg + db * db <= tol * tol) o.px[i + 3] = 0;
    }
    return o;
}

// reduit vite une tres grande image (moyenne de blocs) pour garder le calcul rapide
inline Img shrink_big(const Img& s, int maxSide) {
    int f = 1;
    while (std::max(s.w, s.h) / f > maxSide) f++;
    if (f == 1) return s;
    Img o;
    o.w = std::max(1, s.w / f);
    o.h = std::max(1, s.h / f);
    o.px.assign((size_t)o.w * o.h * 4, 0);
    for (int y = 0; y < o.h; y++)
        for (int x = 0; x < o.w; x++) {
            double acc[4] = {0, 0, 0, 0};
            for (int yy = 0; yy < f; yy++)
                for (int xx = 0; xx < f; xx++) {
                    const uint8_t* p = &s.px[(((size_t)(y * f + yy)) * s.w + (x * f + xx)) * 4];
                    double a = p[3];
                    acc[0] += p[0] * a; acc[1] += p[1] * a; acc[2] += p[2] * a; acc[3] += a;
                }
            uint8_t* q = &o.px[((size_t)y * o.w + x) * 4];
            if (acc[3] > 0) for (int c = 0; c < 3; c++) q[c] = (uint8_t)std::lround(acc[c] / acc[3]);
            q[3] = (uint8_t)std::lround(acc[3] / (f * f));
        }
    return o;
}

inline Img resize_nearest(const Img& s, int W, int H) {
    Img o;
    o.w = W; o.h = H;
    o.px.resize((size_t)W * H * 4);
    for (int y = 0; y < H; y++) {
        int sy = std::min(s.h - 1, (int)((y + 0.5) * s.h / H));
        for (int x = 0; x < W; x++) {
            int sx = std::min(s.w - 1, (int)((x + 0.5) * s.w / W));
            memcpy(&o.px[((size_t)y * W + x) * 4], &s.px[((size_t)sy * s.w + sx) * 4], 4);
        }
    }
    return o;
}

// poids pour passer de n pixels a m pixels (moyenne exacte quand on reduit, lineaire quand on agrandit)
struct Weights { std::vector<std::vector<std::pair<int, float>>> w; };
inline Weights make_weights(int n, int m) {
    Weights W;
    W.w.resize(m);
    double scale = (double)n / m;
    for (int i = 0; i < m; i++) {
        if (scale >= 1.0) {
            double a = i * scale, b = a + scale;
            for (int j = (int)std::floor(a); j < (int)std::ceil(b) && j < n; j++) {
                double ov = std::min(b, (double)j + 1) - std::max(a, (double)j);
                if (ov > 0) W.w[i].push_back({j, (float)(ov / scale)});
            }
        } else {
            double c = (i + 0.5) * scale - 0.5;
            int j0 = (int)std::floor(c);
            double t = c - j0;
            int a = std::clamp(j0, 0, n - 1), b = std::clamp(j0 + 1, 0, n - 1);
            W.w[i].push_back({a, (float)(1 - t)});
            W.w[i].push_back({b, (float)t});
        }
    }
    return W;
}

// redimensionnement lisse (alpha premultiplie, comme un logiciel d'image)
inline Img resize_smooth(const Img& s, int W, int H) {
    Weights wx = make_weights(s.w, W), wy = make_weights(s.h, H);
    std::vector<float> tmp((size_t)W * s.h * 4, 0.f);
    for (int y = 0; y < s.h; y++)
        for (int x = 0; x < W; x++) {
            float acc[4] = {0, 0, 0, 0};
            for (auto& [j, wt] : wx.w[x]) {
                const uint8_t* p = &s.px[((size_t)y * s.w + j) * 4];
                float a = p[3] / 255.f;
                acc[0] += p[0] * a * wt; acc[1] += p[1] * a * wt; acc[2] += p[2] * a * wt; acc[3] += a * wt;
            }
            memcpy(&tmp[((size_t)y * W + x) * 4], acc, sizeof(acc));
        }
    Img o;
    o.w = W; o.h = H;
    o.px.assign((size_t)W * H * 4, 0);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float acc[4] = {0, 0, 0, 0};
            for (auto& [j, wt] : wy.w[y]) {
                const float* p = &tmp[((size_t)j * W + x) * 4];
                for (int c = 0; c < 4; c++) acc[c] += p[c] * wt;
            }
            uint8_t* q = &o.px[((size_t)y * W + x) * 4];
            if (acc[3] > 1e-6f)
                for (int c = 0; c < 3; c++) q[c] = (uint8_t)std::clamp((int)std::lround(acc[c] / acc[3]), 0, 255);
            q[3] = (uint8_t)std::clamp((int)std::lround(acc[3] * 255.f), 0, 255);
        }
    return o;
}

inline int d2(const float* a, const float* b) {
    float r = a[0] - b[0], g = a[1] - b[1], bl = a[2] - b[2];
    return (int)(r * r + g * g + bl * bl);
}

// Choisit les couleurs : chaque nouvelle couleur vient de la zone a la fois grosse ET tres differente,
// donc un petit detail (le nez rose) reste dans la palette. Ensuite les couleurs sont affinees
// (k-moyennes) pour que toutes servent vraiment, meme avec beaucoup de markers.
inline std::vector<RGB> pick_palette(const Img& im, int K, bool dominant) {
    struct Bin { double n = 0, r = 0, g = 0, b = 0; };
    std::unordered_map<int, Bin> bins;
    size_t N = (size_t)im.w * im.h;
    size_t step = std::max<size_t>(1, N / 80000);
    for (size_t i = 0; i < N; i += step) {
        const uint8_t* p = &im.px[i * 4];
        if (p[3] < 128) continue;
        int key = ((p[0] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[2] >> 3);  // 32 nuances par canal
        Bin& b = bins[key];
        b.n++; b.r += p[0]; b.g += p[1]; b.b += p[2];
    }
    if (bins.empty()) return {};
    struct Item { double n; float c[3]; };
    std::vector<Item> items;
    for (auto& [k, b] : bins) items.push_back({b.n, {(float)(b.r / b.n), (float)(b.g / b.n), (float)(b.b / b.n)}});
    size_t first = 0;
    for (size_t i = 1; i < items.size(); i++) if (items[i].n > items[first].n) first = i;
    std::vector<std::array<float, 3>> chosen = {{items[first].c[0], items[first].c[1], items[first].c[2]}};
    std::vector<double> dist(items.size());
    for (size_t i = 0; i < items.size(); i++) dist[i] = d2(items[i].c, items[first].c);
    double ex = dominant ? 2.0 : 1.0;
    while ((int)chosen.size() < K) {
        int best = -1;
        double bs = 0;
        for (size_t i = 0; i < items.size(); i++) {
            double sc = std::pow(items[i].n, ex) * dist[i];
            if (sc > bs) { bs = sc; best = (int)i; }
        }
        if (best < 0) break;
        const float* c = items[best].c;
        chosen.push_back({c[0], c[1], c[2]});
        for (size_t i = 0; i < items.size(); i++) dist[i] = std::min(dist[i], (double)d2(items[i].c, c));
    }
    // affinage : chaque couleur va au centre de "sa" zone ; une couleur qui ne sert plus
    // est replacee la ou l'image est la plus mal rendue
    size_t Kc = chosen.size();
    if (Kc > 1 && items.size() > Kc) {
        std::vector<int> assign(items.size(), 0);
        std::vector<double> err(items.size(), 0);
        for (int it = 0; it < 10; it++) {
            std::vector<double> sr(Kc, 0), sg(Kc, 0), sb(Kc, 0), sn(Kc, 0);
            for (size_t i = 0; i < items.size(); i++) {
                int bj = 0;
                double bd = 1e30;
                for (size_t j = 0; j < Kc; j++) {
                    double dr = items[i].c[0] - chosen[j][0], dg = items[i].c[1] - chosen[j][1], db = items[i].c[2] - chosen[j][2];
                    double d = dr * dr + dg * dg + db * db;
                    if (d < bd) { bd = d; bj = (int)j; }
                }
                assign[i] = bj;
                err[i] = items[i].n * bd;
                sn[bj] += items[i].n;
                sr[bj] += items[i].n * items[i].c[0];
                sg[bj] += items[i].n * items[i].c[1];
                sb[bj] += items[i].n * items[i].c[2];
            }
            for (size_t j = 0; j < Kc; j++) {
                if (sn[j] > 0) {
                    chosen[j] = {(float)(sr[j] / sn[j]), (float)(sg[j] / sn[j]), (float)(sb[j] / sn[j])};
                } else {
                    size_t worst = 0;
                    for (size_t i = 1; i < items.size(); i++) if (err[i] > err[worst]) worst = i;
                    chosen[j] = {items[worst].c[0], items[worst].c[1], items[worst].c[2]};
                    err[worst] = 0;
                }
            }
        }
    }
    std::vector<RGB> out;
    for (auto& c : chosen) out.push_back({(uint8_t)std::lround(c[0]), (uint8_t)std::lround(c[1]), (uint8_t)std::lround(c[2])});
    return out;
}

// toutes les couleurs exactes (si l'image en a <= K), de la plus utilisee a la moins utilisee
inline bool exact_palette(const Img& im, int K, std::vector<RGB>& out) {
    std::unordered_map<uint32_t, int> cnt;
    size_t N = (size_t)im.w * im.h;
    for (size_t i = 0; i < N; i++) {
        const uint8_t* p = &im.px[i * 4];
        if (p[3] < 128) continue;
        cnt[(p[0] << 16) | (p[1] << 8) | p[2]]++;
        if ((int)cnt.size() > K) return false;
    }
    std::vector<std::pair<uint32_t, int>> v(cnt.begin(), cnt.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
    out.clear();
    for (auto& [k, n] : v) out.push_back({(uint8_t)(k >> 16), (uint8_t)(k >> 8), (uint8_t)k});
    return true;
}

inline EncodeResult encode_image(const Img& source, int W, int H0, int K, bool dominant, bool exact, bool removeBg) {
    EncodeResult r;
    if (source.w <= 0 || source.h <= 0) return r;
    K = std::clamp(K, 1, ENC_MAX_COLORS);
    W = std::clamp(W, 4, 2048);
    int H = H0 > 0 ? std::clamp(H0, 1, 2048) : std::clamp((int)std::lround((double)source.h * W / source.w), 1, 2048);
    Img src = shrink_big(source, 2048);
    if (removeBg && find_background(src, r.bg)) {
        r.hasBg = true;
        src = background_to_alpha(src, r.bg, 40);
    }

    Img px;
    std::vector<RGB> pal;
    if (exact) {
        px = resize_nearest(src, W, H);  // sans lissage : pas de nouvelles couleurs entre deux pixels
        r.exact = exact_palette(px, K, pal);
    }
    if (!r.exact) {
        px = resize_smooth(src, W, H);
        pal = pick_palette(px, K, dominant);
    }
    size_t N = (size_t)W * H;
    std::vector<uint8_t> grid(N, 0);
    if (!pal.empty()) {
        std::unordered_map<uint32_t, int> cache;
        for (size_t i = 0; i < N; i++) {
            const uint8_t* p = &px.px[i * 4];
            if (p[3] < 128) continue;
            uint32_t key = (p[0] << 16) | (p[1] << 8) | p[2];
            auto it = cache.find(key);
            int idx;
            if (it == cache.end()) {
                int bd = INT32_MAX;
                idx = 0;
                for (size_t k = 0; k < pal.size(); k++) {
                    int dr = p[0] - pal[k][0], dg = p[1] - pal[k][1], db = p[2] - pal[k][2];
                    int d = dr * dr + dg * dg + db * db;
                    if (d < bd) { bd = d; idx = (int)k; }
                }
                cache[key] = idx;
            } else idx = it->second;
            grid[i] = (uint8_t)(idx + 1);
        }
    }
    // on range les couleurs : la plus utilisee = '1', et on enleve celles qui ne servent pas
    std::vector<int> cnt(pal.size() + 1, 0);
    for (auto g : grid) cnt[g]++;
    std::vector<int> order;
    for (size_t k = 0; k < pal.size(); k++) if (cnt[k + 1] > 0) order.push_back((int)k);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return cnt[a + 1] > cnt[b + 1]; });
    std::vector<uint8_t> remap(pal.size() + 1, 0);
    for (size_t j = 0; j < order.size(); j++) remap[order[j] + 1] = (uint8_t)(j + 1);
    for (auto& g : grid) g = remap[g];
    for (int k : order) { r.pal.push_back(pal[k]); r.counts.push_back(cnt[k + 1]); }

    r.W = W; r.H = H; r.grid = std::move(grid);
    r.rows.resize(H);
    for (int y = 0; y < H; y++) {
        std::string s;
        s.reserve(W);
        for (int x = 0; x < W; x++) {
            int v = r.grid[(size_t)y * W + x];
            if (v) {
                s += enc_sym(v - 1);
                if (!r.filled) { r.firstX = x; r.firstY = y; }
                r.filled++;
            } else s += '0';
        }
        r.rows[y] = std::move(s);
    }
    return r;
}

// Remplit un canvas CW x CH : l'image est mise au centre, tout le reste est vide ('0').
// Le texte a alors toujours CW colonnes et CH lignes : il couvre tout le canvas, donc assez de caracteres pour finir le print.
// Si l'image est deja plus grande que le canvas sur un cote, rien n'est ajoute de ce cote (on ne coupe jamais l'image).
inline void pad_to_canvas(EncodeResult& r, int CW, int CH) {
    if (r.W <= 0 || r.H <= 0) return;
    int NW = std::max(r.W, CW), NH = std::max(r.H, CH);
    if (NW == r.W && NH == r.H) return;
    int ox = (NW - r.W) / 2, oy = (NH - r.H) / 2;
    std::vector<uint8_t> g((size_t)NW * NH, 0);
    for (int y = 0; y < r.H; y++) memcpy(&g[(size_t)(y + oy) * NW + ox], &r.grid[(size_t)y * r.W], (size_t)r.W);
    std::vector<std::string> rows(NH);
    for (int y = 0; y < NH; y++) {
        rows[y].reserve(NW);
        for (int x = 0; x < NW; x++) {
            int v = g[(size_t)y * NW + x];
            rows[y] += v ? enc_sym(v - 1) : '0';
        }
    }
    r.origW = r.W; r.origH = r.H; r.padded = true;
    if (r.firstY >= 0) { r.firstX += ox; r.firstY += oy; }
    r.grid = std::move(g);
    r.rows = std::move(rows);
    r.W = NW; r.H = NH;
}

// Recalcule les lignes du texte a partir de la grille (les compteurs ne sont pas touches).
inline void rows_from_grid(EncodeResult& r) {
    r.rows.assign((size_t)r.H, std::string());
    for (int y = 0; y < r.H; y++) {
        std::string s;
        s.reserve((size_t)r.W);
        for (int x = 0; x < r.W; x++) {
            int v = r.grid[(size_t)y * r.W + x];
            if (v) s += enc_sym(v - 1);
            else s += '0';
        }
        r.rows[(size_t)y] = std::move(s);
    }
}

// Coupure entre deux lignes : le marker qui finit une ligne ne doit pas etre le MEME que celui par lequel commence la ligne suivante.
// Sinon le marker ne se leve pas : il reste pose pendant le retour a la ligne et trace un trait.
// Un 0 ne leve pas le marker : on compare donc le dernier pixel NON VIDE d'une ligne avec le premier pixel NON VIDE de la ligne non vide
// suivante (une ligne toute vide ne change rien : le marker reste pose).
// On casse chaque coupure en changeant le dernier pixel non vide de la premiere ligne :
//  - s'il reste un marker libre (moins de 61 couleurs), ce pixel prend un marker EN DOUBLE de la meme couleur : aucune erreur de couleur ;
//  - sinon il prend la couleur de palette la plus proche (un seul pixel, a peine different).
// Si une ligne n'a qu'un seul pixel, on evite aussi de creer une nouvelle coupure avec la ligne d'avant.
// Renvoie le nombre de coupures corrigees.
inline int break_row_joins(EncodeResult& r) {
    if (r.W < 1 || r.H < 2 || r.pal.empty()) return 0;
    const int W = r.W, H = r.H;
    auto firstNZ = [&](int y) { for (int x = 0; x < W; x++) if (r.grid[(size_t)y * W + x]) return x; return -1; };
    auto lastNZ = [&](int y) { for (int x = W - 1; x >= 0; x--) if (r.grid[(size_t)y * W + x]) return x; return -1; };
    std::unordered_map<int, std::vector<int>> dups;  // couleur (index) -> ses markers en double
    // un marker (index) different de cur et de other : un double deja cree, un nouveau double, ou la couleur voisine la plus proche
    auto pick = [&](int cur, int other) -> int {
        for (int d : dups[cur]) if (d != other) return d;
        if ((int)r.pal.size() < ENC_MAX_COLORS) {
            RGB same = r.pal[cur];
            r.pal.push_back(same);
            r.counts.push_back(0);
            int idx = (int)r.pal.size() - 1;
            dups[cur].push_back(idx);
            return idx;
        }
        int best = -1, bd = INT32_MAX;
        for (int k = 0; k < (int)r.pal.size(); k++) {
            if (k == cur || k == other) continue;
            int dr = r.pal[k][0] - r.pal[cur][0], dg = r.pal[k][1] - r.pal[cur][1], db = r.pal[k][2] - r.pal[cur][2];
            int d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = k; }
        }
        return best;
    };
    int changed = 0, pp = -1, p = -1;  // les deux dernieres lignes non vides (pp avant p)
    for (int y = 0; y < H; y++) {
        int fy = firstNZ(y);
        if (fy < 0) continue;
        if (p >= 0) {
            int lp = lastNZ(p);
            size_t ip = (size_t)p * W + lp;
            int mp = r.grid[ip], my = r.grid[(size_t)y * W + fy];
            if (mp == my) {
                int cur = mp - 1, other = -1;
                if (pp >= 0 && firstNZ(p) == lp) other = r.grid[(size_t)pp * W + lastNZ(pp)] - 1;
                int nw = pick(cur, other);
                if (nw >= 0) {
                    r.grid[ip] = (uint8_t)(nw + 1);
                    if ((int)r.counts.size() > cur) r.counts[cur]--;
                    if ((int)r.counts.size() > nw) r.counts[nw]++;
                    changed++;
                }
            }
        }
        pp = p;
        p = y;
    }
    if (changed) rows_from_grid(r);
    return changed;
}

// Autre moyen de casser les coupures : au lieu de changer un pixel de l'image, on ajoute UNE CASE EN PLUS a droite de la ligne
// (hors du canvas), avec un marker different de celui par lequel commence la ligne suivante. L'image ne change pas du tout.
// Meme regle que break_row_joins : on compare le dernier pixel non vide d'une ligne avec le premier pixel non vide de la ligne non vide suivante.
// Seules les lignes concernees recoivent la case en plus (elles font alors 1 caractere de plus que les autres).
// nMarkers = nombre de markers de la palette. Renvoie le nombre de cases ajoutees.
inline int add_clearance_cells(std::vector<std::string>& rows, int nMarkers) {
    const auto& codes = enc_codes();
    if (rows.size() < 2 || nMarkers < 2) return 0;
    nMarkers = std::min(nMarkers, (int)codes.size());
    auto firstNZ = [](const std::string& s) -> char { for (char c : s) if (c != '0') return c; return 0; };
    auto lastNZ = [](const std::string& s) -> char { for (size_t i = s.size(); i-- > 0;) if (s[i] != '0') return s[i]; return 0; };
    int added = 0;
    int p = -1;  // derniere ligne non vide
    for (int y = 0; y < (int)rows.size(); y++) {
        char f = firstNZ(rows[(size_t)y]);
        if (!f) continue;
        if (p >= 0 && lastNZ(rows[(size_t)p]) == f) {
            char e = 0;  // un marker de la palette different de f
            for (int k = 0; k < nMarkers; k++) if (enc_sym(k) != f) { e = enc_sym(k); break; }
            if (e) { rows[(size_t)p] += e; added++; }
        }
        p = y;
    }
    return added;
}

inline std::string rows_text(const EncodeResult& r) {
    std::string out;
    out.reserve((size_t)(r.W + 1) * r.H + 8);
    for (auto& row : r.rows) { out += enc_text_row(row); out += '\n'; }
    out += ENC_STOP;
    out += '\n';
    return out;
}

// ---- compression (version test) : format simple  :A.99:c.12: ---------------------------------
// Une ligne compressee = ':' puis, pour chaque suite du meme caractere, {Marker} '.' {Nombre} ':'
//     0000AAAAcc  ->  :0.4:A.4:c.2:
// Une seule facon d'ecrire : pas de caractere seul, pas de melange. Le lecteur coupe sur ':' et lit "{Marker}.{Nombre}".
// keepShort : si la ligne normale est plus courte que la compressee (beaucoup de pixels tous differents),
//             on garde la ligne normale (elle ne contient jamais ':').
// maxRun > 0 : une suite plus longue est coupee en morceaux de maxRun (ex. maxRun 20 : :7.27: devient :7.20:7.7:).
// Le jeu ne fait pas bien les suites tres longues d'un seul coup : la fin de la ligne n'est alors pas dessinee.
inline std::string rle_row(const std::string& row, int maxRun = 0) {
    std::string out = ":";
    for (size_t i = 0; i < row.size();) {
        size_t j = i;
        while (j < row.size() && row[j] == row[i]) j++;
        size_t left = j - i;
        size_t step = maxRun > 0 ? (size_t)maxRun : left;
        while (left > 0) {
            size_t k = std::min(left, step);
            out += enc_name(row[i]);   // le nom du marker : "A", ou "10" pour un marker a 2 chiffres
            out += '.';
            out += std::to_string(k);
            out += ':';
            left -= k;
        }
        i = j;
    }
    return out;
}

// l'inverse d'une ligne compressee (sert a verifier que rien n'est perdu)
inline bool rle_decode_row(const std::string& s, std::string& out) {
    out.clear();
    if (s.size() < 2 || s.front() != ':' || s.back() != ':') return false;
    for (size_t i = 1; i < s.size();) {
        size_t dot = i;  // le nom du marker va jusqu'au '.' (1 ou 2 caracteres : "A", "10")
        while (dot < s.size() && s[dot] != '.' && s[dot] != ':') dot++;
        if (dot == i || dot >= s.size() || s[dot] != '.') return false;
        char c = enc_sym_of(s.substr(i, dot - i));
        if (!c) return false;  // ce marker n'existe pas
        size_t j = dot + 1, n = 0;
        while (j < s.size() && s[j] >= '0' && s[j] <= '9' && n < 1000000) n = n * 10 + (s[j++] - '0');
        if (j == dot + 1 || j >= s.size() || s[j] != ':' || n < 1 || n > 100000) return false;
        out.append(n, c);
        i = j + 1;
    }
    return true;
}

inline std::vector<std::string> rle_lines(const std::vector<std::string>& rows, bool keepShort = false, int maxRun = 0) {
    std::vector<std::string> out;
    out.reserve(rows.size());
    for (auto& row : rows) {
        std::string enc = rle_row(row, maxRun);
        // une ligne avec un marker a 2 chiffres reste toujours compressee : en texte normal, "10" se lirait "1" puis "0"
        out.push_back(keepShort && !enc_has_wide(row) && row.size() <= enc.size() ? row : enc);
    }
    return out;
}

// les lignes du texte -> les lignes du dessin (une ligne qui ne commence pas par ':' est une ligne normale)
inline bool rle_decode_lines(const std::vector<std::string>& lines, int W, std::vector<std::string>& rows) {
    rows.clear();
    for (auto& ln : lines) {
        std::string row;
        if (!ln.empty() && ln[0] == ':') { if (!rle_decode_row(ln, row)) return false; }
        else if (ln.find(':') == std::string::npos) row = ln;
        else return false;
        if (W > 0 && (int)row.size() != W) return false;  // W = 0 : on ne controle pas la largeur (certaines lignes ont un 0 de plus)
        rows.push_back(std::move(row));
    }
    return true;
}

// Combien de cases fait une ligne du texte : on additionne les {Nombre} de chaque :{Marker}.{Nombre}:
// (une ligne normale : on compte ses caracteres). Renvoie -1 si la ligne compressee est abimee.
inline int line_cells(const std::string& line) {
    if (line.empty() || line[0] != ':') return (int)line.size();
    std::string row;
    return rle_decode_row(line, row) ? (int)row.size() : -1;
}

// Une ligne plus courte que la largeur du print : son dernier morceau est rallonge jusqu'au bout (on repete son dernier caractere).
// En compresse, c'est le {Nombre} du dernier :{Marker}.{Nombre}: qui augmente (ex. il manque 3 cases : :m.2: devient :m.5:).
// Une ligne vide devient une ligne de 0. Les lignes deja assez longues ne changent pas. Renvoie le nombre de lignes completees.
inline int fill_short_rows(std::vector<std::string>& rows, int target) {
    int n = 0;
    for (auto& r : rows) {
        if (target <= 0 || (int)r.size() >= target) continue;
        char c = r.empty() ? '0' : r.back();
        r.append((size_t)(target - (int)r.size()), c);
        n++;
    }
    return n;
}

// le numero d'un marker (0 = marker 1, "1") a partir de son caractere en memoire ; -1 pour '0' (vide) ou un caractere inconnu
inline int enc_index_of(char c) {
    if (c == '0') return -1;
    if (enc_is_wide(c)) { int k = 61 + ((unsigned char)c - 0x80); return k < (int)enc_codes().size() ? k : -1; }
    static const std::string ascii = "123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    size_t p = ascii.find(c);
    return p == std::string::npos ? -1 : (int)p;
}

// Le printer du jeu, refait ici : on relit le texte copie EXACTEMENT comme lui, sans rien savoir de l'image.
// Une ligne du texte = une ligne du dessin ; il ne lit que les maxChars premiers caracteres de chaque ligne ;
// :{Marker}.{Nombre}: = ce marker, {Nombre} cases ; une ligne sans ':' = 1 caractere par case ; 0 = rien ; ./stop = fin.
// Chaque case garde le numero du marker (-1 = vide, -2 = morceau illisible) : la couleur vient ensuite de l'import.
struct PrinterRead {
    int W = 0, H = 0;
    std::vector<int> cell;   // H lignes de W cases
    int badPieces = 0;       // morceaux illisibles (marker inconnu, nombre abime...)
    int cutLines = 0;        // lignes plus longues que maxChars : la fin n'est jamais lue
    bool stop = false;       // ./stop trouve
    std::vector<std::vector<int>> rows;
};
inline PrinterRead printer_read(const std::string& text, int maxChars) {
    PrinterRead pr;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t e = text.find('\n', pos);
        std::string ln = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        pos = e == std::string::npos ? text.size() + 1 : e + 1;
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        if (ln == ENC_STOP) { pr.stop = true; break; }
        if (ln.empty() && pos > text.size()) break;
        if (maxChars > 0 && (int)ln.size() > maxChars) { ln.resize((size_t)maxChars); pr.cutLines++; }
        std::vector<int> row;
        if (!ln.empty() && ln[0] == ':') {
            size_t i = 1;
            while (i < ln.size()) {
                size_t end = ln.find(':', i);
                if (end == std::string::npos) { pr.badPieces++; break; }   // dernier morceau coupe (ligne trop longue)
                std::string piece = ln.substr(i, end - i);
                i = end + 1;
                size_t dot = piece.find('.');
                int n = 0;
                bool ok = dot != std::string::npos && dot > 0 && dot + 1 < piece.size();
                for (size_t k = dot + 1; ok && k < piece.size(); k++) {
                    if (piece[k] < '0' || piece[k] > '9' || n > 100000) ok = false;
                    else n = n * 10 + (piece[k] - '0');
                }
                char c = ok ? enc_sym_of(piece.substr(0, dot)) : 0;
                if (!c || n < 1) { pr.badPieces++; continue; }
                row.insert(row.end(), (size_t)n, enc_index_of(c));
            }
        } else {
            for (char ch : ln) {
                char c = enc_sym_of(std::string(1, ch));
                if (!c) { pr.badPieces++; row.push_back(-2); }
                else row.push_back(enc_index_of(c));
            }
        }
        pr.W = std::max(pr.W, (int)row.size());
        pr.rows.push_back(std::move(row));
    }
    pr.H = (int)pr.rows.size();
    pr.cell.assign((size_t)pr.W * pr.H, -1);
    for (int y = 0; y < pr.H; y++)
        for (size_t x = 0; x < pr.rows[(size_t)y].size(); x++) pr.cell[(size_t)y * pr.W + x] = pr.rows[(size_t)y][x];
    pr.rows.clear();
    return pr;
}

// Nombre de caracteres d'une suite une fois compressee (:{Marker}.{Nombre}: sans le ':' du debut), decoupee en morceaux de maxRun.
inline int rle_run_chars(int v, int len, int maxRun) {
    int nameLen = (v == 0 || v - 1 < 61) ? 1 : 2;   // "0", "A" : 1 caractere ; "10".."68" : 2
    int step = maxRun > 0 ? maxRun : len, total = 0;
    while (len > 0) {
        int k = std::min(len, step), d = 1;
        for (int t = k; t >= 10; t /= 10) d++;
        total += nameLen + 1 + d + 1;
        len -= k;
    }
    return total;
}

// Le printer du jeu lit environ 300 caracteres par ligne : au-dela, il passe a la ligne suivante et la fin n'est jamais dessinee.
// Une ligne compressee trop longue est donc raccourcie : la plus petite suite (le plus petit detail) prend la couleur de sa voisine
// la plus proche, et on recommence jusqu'a ce que la ligne tienne dans maxChars. Le nombre de cases de la ligne ne change pas.
// Ne changent jamais : les cases vides (0), et la suite du premier et du dernier pixel non vide de chaque ligne (pour les coupures).
// Renvoie le nombre de pixels changes ; *rowsChanged = nombre de lignes raccourcies.
inline int fit_rows_to_limit(EncodeResult& r, int maxChars, int maxRun, int* rowsChanged = nullptr) {
    struct Run { int v, x, n; };
    int changedPx = 0, rowsCh = 0;
    std::vector<Run> runs;
    for (int y = 0; y < r.H; y++) {
        uint8_t* g = &r.grid[(size_t)y * r.W];
        auto build = [&]() {
            runs.clear();
            for (int x = 0; x < r.W;) {
                int v = g[x], s = x;
                while (x < r.W && g[x] == v) x++;
                runs.push_back({v, s, x - s});
            }
        };
        auto chars = [&]() { int t = 1; for (auto& q : runs) t += rle_run_chars(q.v, q.n, maxRun); return t; };
        build();
        int len = chars();
        if (len <= maxChars) continue;
        int fnz = -1, lnz = -1;
        for (int x = 0; x < r.W; x++) if (g[x]) { if (fnz < 0) fnz = x; lnz = x; }
        bool any = false;
        while (len > maxChars) {
            int best = -1, bestTo = 0;
            double bestCost = 1e300;
            for (int i = 0; i < (int)runs.size(); i++) {
                const Run& q = runs[(size_t)i];
                if (q.v == 0) continue;                                   // une case vide reste vide
                if ((fnz >= q.x && fnz < q.x + q.n) || (lnz >= q.x && lnz < q.x + q.n)) continue;  // debut / fin de ligne
                for (int side : {-1, 1}) {
                    int j = i + side;
                    if (j < 0 || j >= (int)runs.size() || runs[(size_t)j].v == 0) continue;
                    const RGB& a = r.pal[(size_t)q.v - 1];
                    const RGB& b = r.pal[(size_t)runs[(size_t)j].v - 1];
                    int dr = a[0] - b[0], dg = a[1] - b[1], db = a[2] - b[2];
                    double cost = (double)(dr * dr + dg * dg + db * db) * q.n + q.n * 0.001;  // petit detail, couleur proche = presque rien ne change
                    if (cost < bestCost) { bestCost = cost; best = i; bestTo = runs[(size_t)j].v; }
                }
            }
            if (best < 0) break;  // plus rien a fusionner (ex. des pixels separes par des 0)
            const Run q = runs[(size_t)best];
            for (int x = q.x; x < q.x + q.n; x++) g[x] = (uint8_t)bestTo;
            if ((int)r.counts.size() >= q.v && (int)r.counts.size() >= bestTo) { r.counts[(size_t)q.v - 1] -= q.n; r.counts[(size_t)bestTo - 1] += q.n; }
            changedPx += q.n;
            any = true;
            build();
            len = chars();
        }
        if (any) rowsCh++;
    }
    if (changedPx) rows_from_grid(r);
    if (rowsChanged) *rowsChanged = rowsCh;
    return changedPx;
}

inline std::string join_rows(const std::vector<std::string>& rows) {
    std::string out;
    for (auto& row : rows) { out += row; out += '\n'; }
    out += ENC_STOP;
    out += '\n';
    return out;
}

// Le texte qu'on copie doit etre exactement celui que le printer lit : ASCII seulement, pas de '\r',
// une ligne = une ligne du dessin (au plus maxChars caracteres), et ./stop a la toute fin.
// Renvoie "" si tout est bon, sinon la raison (affichee a l'ecran).
inline std::string print_text_problem(const std::string& text, int maxChars) {
    for (unsigned char c : text) if (c >= 0x80 || (c < 0x20 && c != '\n')) return "caractere interdit";
    const std::string tail = std::string(ENC_STOP) + "\n";
    if (text.size() < tail.size() || text.compare(text.size() - tail.size(), tail.size(), tail) != 0) return "./stop manquant a la fin";
    size_t pos = 0;
    int line = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        std::string ln = text.substr(pos, e - pos);
        pos = e + 1;
        line++;
        if (ln == ENC_STOP) return pos == text.size() ? std::string() : "./stop au milieu du texte";
        if (maxChars > 0 && (int)ln.size() > maxChars) return "ligne " + std::to_string(line) + " trop longue (" + std::to_string(ln.size()) + " car.)";
    }
    return "./stop manquant a la fin";
}

inline std::string hex_of(const RGB& c) {
    char b[8];
    snprintf(b, sizeof(b), "#%02X%02X%02X", c[0], c[1], c[2]);
    return b;
}

// juste les codes hex, une couleur par ligne (dans l'ordre 1, 2, 3...)
inline std::string palette_hex(const EncodeResult& r) {
    std::string out;
    for (auto& c : r.pal) { out += hex_of(c); out += '\n'; }
    return out;
}

// image du resultat : chaque pixel agrandi, le vide transparent
inline Img result_image(const EncodeResult& r, int k, bool emptyDark) {
    Img o;
    o.w = r.W * k; o.h = r.H * k;
    o.px.assign((size_t)o.w * o.h * 4, 0);
    for (int y = 0; y < o.h; y++)
        for (int x = 0; x < o.w; x++) {
            int v = r.grid[(size_t)(y / k) * r.W + (x / k)];
            uint8_t* q = &o.px[((size_t)y * o.w + x) * 4];
            if (v) { q[0] = r.pal[v - 1][0]; q[1] = r.pal[v - 1][1]; q[2] = r.pal[v - 1][2]; q[3] = 255; }
            else if (emptyDark) { q[0] = q[1] = q[2] = 22; q[3] = 255; }
        }
    return o;
}
