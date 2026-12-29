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
#include <functional>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

static const int ENC_MAX_COLORS = 120;  // 1-9, A-Z, a-z, puis 10 a 68 (le jeu a 121 markers en comptant le 0)
// Capacité maximale prise en charge. La limite choisie s'applique aussi à la relecture.
constexpr int PRINTER_READ_CHARS = 512;   // une case de la data table du jeu coupe au-dela de 512 caracteres
inline int print_line_limit(int requested) {
    return requested > 0 ? std::min(requested, PRINTER_READ_CHARS) : PRINTER_READ_CHARS;
}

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
    bool fewColors = false;          // « Pas plus de couleurs que l'image » : l'image avait peu de vraies couleurs, on n'a pris qu'elles
    int filled = 0;
    int firstX = -1, firstY = -1;    // premier pixel dessine (ligne, colonne), -1 = aucun
    bool hasBg = false;              // une couleur de fond a ete trouvee et mise en '0'
    RGB bg = {0, 0, 0};
    bool padded = false;             // l'image a ete mise au centre d'un canvas plus grand (rempli de '0')
    int origW = 0, origH = 0;        // taille de l'image avant le canvas
    std::vector<uint8_t> src;        // la couleur de chaque case AVANT le choix des markers (R, G, B) : sert a raccourcir
                                     // une ligne trop longue en restant au plus pres de l'image (fit_rows_smart)
};

struct BackgroundColor {
    RGB color;
    std::vector<size_t> markerIndices;  // indices dans la palette et enc_codes()
    int cells = 0, border = 0;
};

// Analyse la grille finale, sans les marges du canvas. Les doubles de Marker
// partagent une couleur. Une zone interieure isolee ne compte pas comme fond.
inline std::vector<BackgroundColor> print_backgrounds(const EncodeResult& r) {
    const int w = r.padded ? r.origW : r.W, h = r.padded ? r.origH : r.H;
    if (w <= 0 || h <= 0 || r.pal.empty()) return {};
    const int left = (r.W - w) / 2, top = (r.H - h) / 2;
    std::vector<BackgroundColor> colors;
    std::vector<int> group(r.pal.size() + 1, -1);
    for (size_t i = 0; i < r.pal.size(); ++i) {
        auto it = std::find_if(colors.begin(), colors.end(),
                               [&](const BackgroundColor& c) { return c.color == r.pal[i]; });
        group[i + 1] = (int)(it - colors.begin());
        if (it == colors.end()) colors.push_back({r.pal[i], {}});
    }

    std::vector<uint8_t> seen(r.grid.size()), used(group.size());
    std::queue<int> pending;
    int perimeter = 0;
    auto visit = [&](int pos, int id) {
        if (id < 0 || seen[pos] || group[r.grid[pos]] != id) return;
        seen[pos] = 1;
        used[r.grid[pos]] = 1;
        colors[id].cells++;
        pending.push(pos);
    };
    auto seed = [&](int x, int y) {
        int pos = (top + y) * r.W + left + x;
        int id = group[r.grid[pos]];
        ++perimeter;
        if (id >= 0) colors[id].border++;
        visit(pos, id);
    };
    for (int x = 0; x < w; ++x) {
        seed(x, 0);
        if (h > 1) seed(x, h - 1);
    }
    for (int y = 1; y < h - 1; ++y) {
        seed(0, y);
        if (w > 1) seed(w - 1, y);
    }
    while (!pending.empty()) {
        int pos = pending.front();
        pending.pop();
        int id = group[r.grid[pos]];
        int x = pos % r.W - left, y = pos / r.W - top;
        if (x > 0) visit(pos - 1, id);
        if (x + 1 < w) visit(pos + 1, id);
        if (y > 0) visit(pos - r.W, id);
        if (y + 1 < h) visit(pos + r.W, id);
    }
    for (size_t i = 1; i < used.size(); ++i)
        if (used[i]) colors[group[i]].markerIndices.push_back(i - 1);
    std::erase_if(colors, [&](const BackgroundColor& c) {
        return c.border * 50 < perimeter || c.cells * 100 < w * h;
    });
    std::stable_sort(colors.begin(), colors.end(), [](const auto& a, const auto& b) {
        return a.cells > b.cells;
    });
    return colors;
}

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

// Partir des quatre bords pour conserver les lettres et les details de meme
// couleur que le fond. Un pixel efface sert aussi de marque de visite.
inline Img background_to_alpha(Img image, const RGB& bg, int tol) {
    const int w = image.w, h = image.h;
    if (w <= 0 || h <= 0) return image;
    std::queue<int> pending;
    auto visit = [&](int pos) {
        uint8_t* pixel = &image.px[(size_t)pos * 4];
        if (pixel[3] < 128) return;
        int dr = pixel[0] - bg[0], dg = pixel[1] - bg[1], db = pixel[2] - bg[2];
        if (dr * dr + dg * dg + db * db > tol * tol) return;
        pixel[3] = 0;
        pending.push(pos);
    };
    for (int x = 0; x < w; ++x) {
        visit(x);
        visit((h - 1) * w + x);
    }
    for (int y = 1; y < h - 1; ++y) {
        visit(y * w);
        visit(y * w + w - 1);
    }
    while (!pending.empty()) {
        int pos = pending.front();
        pending.pop();
        int x = pos % w;
        if (x > 0) visit(pos - 1);
        if (x + 1 < w) visit(pos + 1);
        if (pos >= w) visit(pos - w);
        if (pos + w < w * h) visit(pos + w);
    }
    return image;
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

enum PalMethod { PM_KMEANS = 0, PM_MEDIANCUT = 1, PM_MAXCOV = 2, PM_OCTREE = 3, PM_LINEAR = 4 };

// Median Cut : diviser la population sur le canal le plus etendu, sans
// separer en deux un aplat qui occupe la mediane.
inline std::vector<RGB> pick_palette_median(const Img& im, int K, float tol) {
    std::vector<RGB> pts;
    size_t N = (size_t)im.w * im.h;
    size_t step = std::max<size_t>(1, N / 80000);
    pts.reserve(std::min<size_t>(N, 80000));
    for (size_t i = 0; i < N; i += step) {
        const uint8_t* p = &im.px[i * 4];
        if (p[3] < 128) continue;
        pts.push_back({p[0], p[1], p[2]});
    }
    if (pts.empty() || K <= 0) return {};
    struct Box { size_t a, b; uint8_t r0, r1, g0, g1, b0, b1; double score; };
    auto make_box = [&](size_t a, size_t b) {
        uint8_t r0 = 255, r1 = 0, g0 = 255, g1 = 0, b0 = 255, b1 = 0;
        for (size_t i = a; i < b; i++) {
            r0 = std::min(r0, pts[i][0]); r1 = std::max(r1, pts[i][0]);
            g0 = std::min(g0, pts[i][1]); g1 = std::max(g1, pts[i][1]);
            b0 = std::min(b0, pts[i][2]); b1 = std::max(b1, pts[i][2]);
        }
        int dr = r1 - r0, dg = g1 - g0, db = b1 - b0;
        int span = std::max({dr, dg, db});
        double sc = span > tol ? (double)(b - a) * span : 0;
        return Box{a, b, r0, r1, g0, g1, b0, b1, sc};
    };
    std::vector<Box> boxes;
    boxes.push_back(make_box(0, pts.size()));
    while ((int)boxes.size() < K) {
        int best = -1;
        double bs = 0;
        for (int i = 0; i < (int)boxes.size(); i++) {
            if (boxes[i].b - boxes[i].a < 2) continue;
            if (boxes[i].score > bs) { bs = boxes[i].score; best = i; }
        }
        if (best < 0) break;
        Box bx = boxes[best];
        int dr = bx.r1 - bx.r0, dg = bx.g1 - bx.g0, db = bx.b1 - bx.b0;
        int ch = (dg >= dr && dg >= db) ? 1 : (dr >= db ? 0 : 2);
        std::sort(pts.begin() + bx.a, pts.begin() + bx.b, [ch](const RGB& x, const RGB& y) {
            return x[ch] < y[ch];
        });
        size_t mid = (bx.a + bx.b) / 2;
        size_t left = mid, right = mid;
        while (left > bx.a && pts[left - 1][ch] == pts[mid][ch]) --left;
        while (right < bx.b && pts[right][ch] == pts[mid][ch]) ++right;
        mid = left > bx.a && (right == bx.b || mid - left <= right - mid) ? left : right;
        boxes[best] = make_box(bx.a, mid);
        boxes.push_back(make_box(mid, bx.b));
    }
    std::sort(boxes.begin(), boxes.end(), [](const Box& x, const Box& y) { return (x.b - x.a) > (y.b - y.a); });
    std::vector<RGB> out;
    for (auto& bx : boxes) {
        double sr = 0, sg = 0, sb = 0, cnt = (double)(bx.b - bx.a);
        for (size_t i = bx.a; i < bx.b; i++) { sr += pts[i][0]; sg += pts[i][1]; sb += pts[i][2]; }
        out.push_back({(uint8_t)std::lround(sr / cnt), (uint8_t)std::lround(sg / cnt), (uint8_t)std::lround(sb / cnt)});
    }
    return out;
}

// Fast Octree (regroupement 3D des couleurs proches, net et rapide)
inline std::vector<RGB> pick_palette_octree(const Img& im, int K) {
    struct Cell { double n = 0, r = 0, g = 0, b = 0; };
    std::unordered_map<int, Cell> bins;
    size_t N = (size_t)im.w * im.h;
    size_t step = std::max<size_t>(1, N / 80000);
    for (size_t i = 0; i < N; i += step) {
        const uint8_t* p = &im.px[i * 4];
        if (p[3] < 128) continue;
        int key = ((p[0] >> 4) << 8) | ((p[1] >> 4) << 4) | (p[2] >> 4);
        Cell& c = bins[key];
        c.n++; c.r += p[0]; c.g += p[1]; c.b += p[2];
    }
    if (bins.empty() || K <= 0) return {};
    std::vector<Cell> nodes;
    nodes.reserve(bins.size());
    for (auto& [k, v] : bins) nodes.push_back(v);
    while ((int)nodes.size() > K) {
        std::sort(nodes.begin(), nodes.end(), [](const Cell& a, const Cell& b) { return a.n > b.n; });
        Cell last = nodes.back();
        nodes.pop_back();
        double lr = last.r / last.n, lg = last.g / last.n, lb = last.b / last.n;
        int best = 0;
        double bd = 1e30;
        for (int i = 0; i < (int)nodes.size(); i++) {
            double dr = nodes[i].r / nodes[i].n - lr, dg = nodes[i].g / nodes[i].n - lg, db = nodes[i].b / nodes[i].n - lb;
            double d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = i; }
        }
        nodes[best].n += last.n;
        nodes[best].r += last.r;
        nodes[best].g += last.g;
        nodes[best].b += last.b;
    }
    std::sort(nodes.begin(), nodes.end(), [](const Cell& a, const Cell& b) { return a.n > b.n; });
    std::vector<RGB> out;
    for (auto& c : nodes) out.push_back({(uint8_t)std::lround(c.r / c.n), (uint8_t)std::lround(c.g / c.n), (uint8_t)std::lround(c.b / c.n)});
    return out;
}

// Uniforme : ajuster la finesse de la grille RVB aux cases reellement occupees.
// Une image en niveaux de gris peut ainsi utiliser K nuances au lieu de la racine cubique de K.
inline std::vector<RGB> pick_palette_linear(const Img& im, int K) {
    struct Cell { int n = 0, r = 0, g = 0, b = 0; };
    std::vector<RGB> palette;
    int low = 1, high = 256;
    while (low <= high) {
        int levels = (low + high) / 2;
        std::unordered_map<int, Cell> bins;
        for (size_t i = 0; i < im.px.size(); i += 4) {
            const uint8_t* p = &im.px[i];
            if (p[3] < 128) continue;
            int key = ((p[0] * levels / 256) << 16) | ((p[1] * levels / 256) << 8) | (p[2] * levels / 256);
            Cell& cell = bins[key];
            if ((int)bins.size() > K) break;
            ++cell.n;
            cell.r += p[0];
            cell.g += p[1];
            cell.b += p[2];
        }
        if (bins.empty()) return {};
        if ((int)bins.size() > K) {
            high = levels - 1;
            continue;
        }
        if (bins.size() >= palette.size()) {
            palette.clear();
            for (const auto& entry : bins) {
                const Cell& c = entry.second;
                auto mean = [&](int sum) { return (uint8_t)((sum + c.n / 2) / c.n); };
                palette.push_back({mean(c.r), mean(c.g), mean(c.b)});
            }
        }
        low = levels + 1;
    }
    return palette;
}

// Choisit les couleurs : chaque nouvelle couleur vient de la zone a la fois grosse ET tres differente,
// donc un petit detail (le nez rose) reste dans la palette. Ensuite les couleurs sont affinees
// (k-moyennes) pour que toutes servent vraiment, meme avec beaucoup de markers.
// autoTol > 0 (« Pas plus de couleurs que l'image ») : on s'arrete des que chaque couleur de l'image (sauf les 5 % de pixels
// les plus rares) a un marker a moins de autoTol ; le bruit ne prend pas de marker.
inline std::vector<RGB> pick_palette(const Img& im, int K, bool dominant, float autoTol = 0, bool maxCoverage = false) {
    struct Bin { double n = 0, r = 0, g = 0, b = 0; };
    std::unordered_map<int, Bin> bins;
    size_t N = (size_t)im.w * im.h;
    // En Max Coverage un accent d'un seul pixel compte aussi entre deux echantillons.
    size_t step = maxCoverage ? 1 : std::max<size_t>(1, N / 80000);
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
    double total = 0;
    for (auto& it : items) total += it.n;
    // auto : les groupes les plus rares (5 % des pixels en tout : bruit, pixels isoles) ne comptent pas pour s'arreter
    double minN = 0;
    if (autoTol > 0 && !maxCoverage) {
        std::vector<double> ns;
        for (auto& it : items) ns.push_back(it.n);
        std::sort(ns.begin(), ns.end(), std::greater<double>());
        double acc = 0;
        for (double v : ns) { acc += v; minN = v; if (acc >= total * 0.95) break; }
    }
    std::vector<std::array<float, 3>> chosen = {{items[first].c[0], items[first].c[1], items[first].c[2]}};
    std::vector<double> dist(items.size());
    for (size_t i = 0; i < items.size(); i++) dist[i] = d2(items[i].c, items[first].c);
    double ex = dominant ? 2.0 : 1.0;
    while ((int)chosen.size() < K) {
        if (autoTol > 0) {   // auto : toutes les vraies couleurs ont deja un marker assez proche -> on s'arrete
            double farthest = 0;
            for (size_t i = 0; i < items.size(); i++) if (items[i].n >= minN) farthest = std::max(farthest, dist[i]);
            if (farthest <= (double)autoTol * autoTol) break;
        }
        int best = -1;
        double bs = 0;
        for (size_t i = 0; i < items.size(); i++) {
            if (items[i].n < minN) continue;
            // Max Coverage privilegie la nuance la plus eloignee, meme si elle est rare.
            double sc = maxCoverage ? dist[i] : std::pow(items[i].n, ex) * dist[i];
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
    if (!maxCoverage && Kc > 1 && items.size() > Kc) {
        std::vector<int> assign(items.size(), 0);
        std::vector<double> err(items.size(), 0);
        for (int it = 0; it < 10; it++) {
            std::vector<double> sr(Kc, 0), sg(Kc, 0), sb(Kc, 0), sn(Kc, 0);
            for (size_t i = 0; i < items.size(); i++) {
                int bj = 0;
                double bd = 1e30;
                for (size_t j = 0; j < Kc; j++) {
                    double dr = items[i].c[0] - chosen[j][0], dg = items[i].c[1] - chosen[j][1], db = items[i].c[2] - chosen[j][2];
                    double rm = (items[i].c[0] + chosen[j][0]) * 0.5;
                    double d = ((512.0 + rm) * dr * dr) / 256.0 + 4.0 * dg * dg + ((767.0 - rm) * db * db) / 256.0;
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

// Renforce les details (masque flou) : chaque pixel s'eloigne un peu de la moyenne de ses voisins, ce qui rend les contours,
// les yeux et les textures plus nets avant le choix des markers. strength 0..100 (%). Les pixels transparents ne comptent pas.
inline void sharpen_details(Img& im, int strength) {
    if (strength <= 0 || im.w < 3 || im.h < 3) return;
    const int w = im.w, h = im.h;
    const float amount = 1.6f * strength / 100.f;
    std::vector<float> tmp((size_t)w * h * 3), blur((size_t)w * h * 3);
    auto opaque = [&](int x, int y) { return im.px[((size_t)y * w + x) * 4 + 3] >= 128; };
    for (int pass = 0; pass < 2; pass++) {   // flou [1 2 1] en horizontal puis en vertical
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float sum[3] = {0, 0, 0}, wt = 0;
                for (int d = -1; d <= 1; d++) {
                    int xx = pass == 0 ? x + d : x, yy = pass == 0 ? y : y + d;
                    if (xx < 0 || xx >= w || yy < 0 || yy >= h || !opaque(xx, yy)) continue;
                    float k = d == 0 ? 2.f : 1.f;
                    size_t j = (size_t)yy * w + xx;
                    for (int c = 0; c < 3; c++) sum[c] += k * (pass == 0 ? im.px[j * 4 + c] : tmp[j * 3 + c]);
                    wt += k;
                }
                size_t i = (size_t)y * w + x;
                for (int c = 0; c < 3; c++) (pass == 0 ? tmp : blur)[i * 3 + c] = wt > 0 ? sum[c] / wt : 0.f;
            }
    }
    for (size_t i = 0; i < (size_t)w * h; i++) {
        if (im.px[i * 4 + 3] < 128) continue;
        for (int c = 0; c < 3; c++) {
            float v = im.px[i * 4 + c], d = v - blur[i * 3 + c];
            if (fabsf(d) < 2.f) continue;   // pas de bruit dans les zones plates
            im.px[i * 4 + c] = (uint8_t)std::clamp((int)lroundf(v + amount * d), 0, 255);
        }
    }
}

inline EncodeResult encode_image(const Img& source, int W, int H0, int K, bool dominant, bool exact, bool removeBg, float autoTol = 0, bool dither = false, int palMethod = 0, int detail = 0) {
    EncodeResult r;
    if (source.w <= 0 || source.h <= 0) return r;
    K = std::clamp(K, 1, ENC_MAX_COLORS);
    W = std::clamp(W, 4, 2048);
    int H = H0 > 0 ? std::clamp(H0, 1, 2048) : std::clamp((int)std::lround((double)source.h * W / source.w), 1, 2048);
    Img src = shrink_big(source, 2048);
    if (removeBg && find_background(src, r.bg)) {
        r.hasBg = true;
        src = background_to_alpha(std::move(src), r.bg, 40);
    }

    Img px;
    std::vector<RGB> pal;
    if (exact) {
        px = resize_nearest(src, W, H);  // sans lissage : pas de nouvelles couleurs entre deux pixels
        r.exact = exact_palette(px, K, pal);
    }
    // « Pas plus de couleurs que l'image » : on cherche combien de vraies couleurs l'image a (le bruit et les bords flous ne comptent pas).
    // Seulement si elle en a vraiment peu (au plus 60 % du maximum, ex. un pixel art) : sinon (une photo) rien ne change.
    // Avec les couleurs exactes, on garde les pixels nets (pas de couleurs melangees aux bords, qui prendraient des markers).
    auto choose_pal = [&](const Img& img, float tol) -> std::vector<RGB> {
        if (palMethod == PM_MEDIANCUT) return pick_palette_median(img, K, tol);
        if (palMethod == PM_MAXCOV) return pick_palette(img, K, false, tol, true);
        if (palMethod == PM_OCTREE) return pick_palette_octree(img, K);
        if (palMethod == PM_LINEAR) return pick_palette_linear(img, K);
        return pick_palette(img, K, dominant, tol);
    };
    if (!r.exact) {
        bool adaptive = autoTol > 0 && palMethod != PM_LINEAR && palMethod != PM_OCTREE;
        if (!exact) px = resize_smooth(src, W, H);
        if (adaptive) {
            pal = choose_pal(px, autoTol);
            r.fewColors = (int)pal.size() * 10 <= K * 6;
        }
        if (!r.fewColors) {
            if (exact) px = resize_smooth(src, W, H);
            if (detail > 0) sharpen_details(px, detail);   // photos : contours et textures plus nets
            pal = choose_pal(px, 0);
        }
    }
    size_t N = (size_t)W * H;
    std::vector<uint8_t> grid(N, 0);
    if (!pal.empty()) {
        // distance perceptuelle (sensibilite de l'oeil humain au vert/rouge/bleu)
        auto col_dist = [](int r, int g, int b, const RGB& c) -> long long {
            long long rm = (r + c[0]) / 2;
            long long dr = r - c[0], dg = g - c[1], db = b - c[2];
            return ((512 + rm) * dr * dr) / 256 + 4 * dg * dg + ((767 - rm) * db * db) / 256;
        };
        auto nearest_pal = [&](int r, int g, int b) -> int {
            long long bd = INT64_MAX;
            int idx = 0;
            for (size_t k = 0; k < pal.size(); k++) {
                long long d = col_dist(r, g, b, pal[k]);
                if (d < bd) { bd = d; idx = (int)k; }
            }
            return idx;
        };

        // tramage doux optionnel (Floyd-Steinberg attenue) pour les degrades/photos uniquement
        bool doDither = dither && !r.exact && pal.size() > 2;
        if (doDither) {
            std::vector<float> buf(N * 3, 0.f);
            for (size_t i = 0; i < N; i++) {
                buf[i * 3 + 0] = (float)px.px[i * 4 + 0];
                buf[i * 3 + 1] = (float)px.px[i * 4 + 1];
                buf[i * 3 + 2] = (float)px.px[i * 4 + 2];
            }
            const float strength = 0.55f;
            auto add_err = [&](int x, int y, float er, float eg, float eb, float w) {
                if (x < 0 || x >= W || y < 0 || y >= H) return;
                size_t j = (size_t)y * W + x;
                if (px.px[j * 4 + 3] < 128) return;
                buf[j * 3 + 0] = std::clamp(buf[j * 3 + 0] + er * w, 0.f, 255.f);
                buf[j * 3 + 1] = std::clamp(buf[j * 3 + 1] + eg * w, 0.f, 255.f);
                buf[j * 3 + 2] = std::clamp(buf[j * 3 + 2] + eb * w, 0.f, 255.f);
            };
            for (int y = 0; y < H; y++) {
                const int dir = (y & 1) ? -1 : 1;   // un rang sur deux a l'envers : moins de lignes visibles
                for (int xi = 0; xi < W; xi++) {
                    int x = dir > 0 ? xi : W - 1 - xi;
                    size_t i = (size_t)y * W + x;
                    if (px.px[i * 4 + 3] < 128) continue;
                    int cr = std::clamp((int)std::lround(buf[i * 3 + 0]), 0, 255);
                    int cg = std::clamp((int)std::lround(buf[i * 3 + 1]), 0, 255);
                    int cb = std::clamp((int)std::lround(buf[i * 3 + 2]), 0, 255);
                    int idx = nearest_pal(cr, cg, cb);
                    grid[i] = (uint8_t)(idx + 1);
                    float er = std::clamp((cr - (int)pal[idx][0]) * strength, -56.f, 56.f);
                    float eg = std::clamp((cg - (int)pal[idx][1]) * strength, -56.f, 56.f);
                    float eb = std::clamp((cb - (int)pal[idx][2]) * strength, -56.f, 56.f);
                    add_err(x + dir, y,     er, eg, eb, 7.f / 16.f);
                    add_err(x - dir, y + 1, er, eg, eb, 3.f / 16.f);
                    add_err(x,       y + 1, er, eg, eb, 5.f / 16.f);
                    add_err(x + dir, y + 1, er, eg, eb, 1.f / 16.f);
                }
            }
        } else {
            std::unordered_map<uint32_t, int> cache;
            for (size_t i = 0; i < N; i++) {
                const uint8_t* p = &px.px[i * 4];
                if (p[3] < 128) continue;
                uint32_t key = (p[0] << 16) | (p[1] << 8) | p[2];
                auto it = cache.find(key);
                int idx;
                if (it == cache.end()) {
                    idx = nearest_pal(p[0], p[1], p[2]);
                    cache[key] = idx;
                } else idx = it->second;
                grid[i] = (uint8_t)(idx + 1);
            }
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
    r.src.resize(N * 3);
    for (size_t i = 0; i < N; i++) memcpy(&r.src[i * 3], &px.px[i * 4], 3);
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

// Les pixels transparents deviennent blancs (pour un format qui n'a pas de case vide).
inline Img flatten_on_white(Img im) {
    for (size_t i = 0; i + 3 < im.px.size(); i += 4) {
        const int a = im.px[i + 3];
        for (int k = 0; k < 3; k++) im.px[i + k] = (uint8_t)((im.px[i + k] * a + 255 * (255 - a) + 127) / 255);
        im.px[i + 3] = 255;
    }
    return im;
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
    if (r.src.size() == (size_t)r.W * r.H * 3) {   // les couleurs d'origine suivent l'image dans le canvas
        std::vector<uint8_t> s((size_t)NW * NH * 3, 0);
        for (int y = 0; y < r.H; y++) memcpy(&s[((size_t)(y + oy) * NW + ox) * 3], &r.src[(size_t)y * r.W * 3], (size_t)r.W * 3);
        r.src = std::move(s);
    }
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
// nCells (4 decembre 2026) : une seule case au bout ne suffit pas, le marker a a peine le temps de changer (retour du joueur,
// ":1.511:A.1:"). Le marker par lequel commence la ligne suivante ne doit donc apparaitre dans AUCUNE des nCells dernieres
// cases non vides de la ligne : ces cases-la prennent le marker en double (meme couleur), les autres ne changent pas.
//     nCells = 5 :  :1.512:  suivie de  :1.512:   ->   :1.507:A.5:
// Renvoie le nombre de coupures corrigees ; *pxChanged = nombre de pixels changes.
inline int break_row_joins(EncodeResult& r, int nCells = 1, int* pxChanged = nullptr) {
    if (pxChanged) *pxChanged = 0;
    if (r.W < 1 || r.H < 2 || r.pal.empty()) return 0;
    const int W = r.W, H = r.H;
    nCells = std::max(1, nCells);
    auto at = [&](int y, int x) -> uint8_t& { return r.grid[(size_t)y * W + x]; };
    auto firstNZ = [&](int y) { for (int x = 0; x < W; x++) if (at(y, x)) return x; return -1; };
    // debut de la fin de ligne : x de la nCells-ieme case non vide en partant de la droite (la premiere si la ligne en a moins)
    auto tailStart = [&](int y) { int xs = W, k = 0; for (int x = W - 1; x >= 0 && k < nCells; x--) if (at(y, x)) { xs = x; k++; } return xs; };
    std::unordered_map<int, std::vector<int>> dups;  // couleur (index) -> ses markers en double
    // un marker (index) different de cur et de ceux de avoid : un double deja cree, un nouveau double, ou la couleur voisine la plus proche
    auto pick = [&](int cur, const std::vector<int>& avoid) -> int {
        auto bad = [&](int k) { return std::find(avoid.begin(), avoid.end(), k) != avoid.end(); };
        for (int d : dups[cur]) if (!bad(d)) return d;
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
            if (k == cur || bad(k)) continue;
            int dr = r.pal[k][0] - r.pal[cur][0], dg = r.pal[k][1] - r.pal[cur][1], db = r.pal[k][2] - r.pal[cur][2];
            int d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = k; }
        }
        return best;
    };
    int changed = 0, px = 0, pp = -1, p = -1;  // les deux dernieres lignes non vides (pp avant p)
    std::vector<int> avoid;
    for (int y = 0; y < H; y++) {
        int fy = firstNZ(y);
        if (fy < 0) continue;
        if (p >= 0) {
            int my = at(y, fy), ws = tailStart(p);
            bool hit = false;
            for (int x = ws; x < W && !hit; x++) hit = at(p, x) == my;
            if (hit) {
                int cur = my - 1, fp = firstNZ(p);
                avoid.clear();
                // le premier pixel de la ligne p va changer : son nouveau marker ne doit pas etre dans la fin de la ligne pp
                if (pp >= 0 && fp >= ws && at(p, fp) == my)
                    for (int x = tailStart(pp); x < W; x++) if (at(pp, x)) avoid.push_back(at(pp, x) - 1);
                int nw = pick(cur, avoid);
                if (nw >= 0) {
                    for (int x = ws; x < W; x++) {
                        if (at(p, x) != my) continue;
                        at(p, x) = (uint8_t)(nw + 1);
                        if ((int)r.counts.size() > cur) r.counts[cur]--;
                        if ((int)r.counts.size() > nw) r.counts[nw]++;
                        px++;
                    }
                    changed++;
                }
            }
        }
        pp = p;
        p = y;
    }
    if (changed) rows_from_grid(r);
    if (pxChanged) *pxChanged = px;
    return changed;
}

// Nombre de cases au bout de la ligne en Auto (moyens Marker et Case +) : au moins 4, et plus pour un grand print.
// Le tableau est fait pour 128 colonnes : en 512, une case est 4 fois plus petite, donc 512 / 128 + 1 = 5 cases.
//     128 et 256 -> 4 ; 512 -> 5 ; 1024 -> 9
inline int join_cells_auto(int W) { return std::max(4, W / 128 + 1); }

// Autre moyen de casser les coupures : au lieu de changer un pixel de l'image, on ajoute UNE CASE EN PLUS a droite de la ligne
// (hors du canvas), avec un marker different de celui par lequel commence la ligne suivante. L'image ne change pas du tout.
// Meme regle que break_row_joins : on compare le dernier pixel non vide d'une ligne avec le premier pixel non vide de la ligne non vide suivante.
// Seules les lignes concernees recoivent la case en plus (elles font alors 1 caractere de plus que les autres).
// nMarkers = nombre de markers de la palette. nCells (4 decembre 2026) : comme pour break_row_joins, le marker du debut de la ligne
// suivante ne doit etre dans aucune des nCells dernieres cases non vides : on ajoute alors nCells cases d'un autre marker.
// Renvoie le nombre de lignes corrigees ; *cellsAdded = nombre de cases ajoutees.
inline int add_clearance_cells(std::vector<std::string>& rows, int nMarkers, int nCells = 1, int* cellsAdded = nullptr) {
    const auto& codes = enc_codes();
    if (cellsAdded) *cellsAdded = 0;
    if (rows.size() < 2 || nMarkers < 2) return 0;
    nMarkers = std::min(nMarkers, (int)codes.size());
    nCells = std::max(1, nCells);
    auto firstNZ = [](const std::string& s) -> char { for (char c : s) if (c != '0') return c; return 0; };
    auto inTail = [&](const std::string& s, char f) {   // f dans les nCells dernieres cases non vides
        int k = 0;
        for (size_t i = s.size(); i-- > 0 && k < nCells;) if (s[i] != '0') { if (s[i] == f) return true; k++; }
        return false;
    };
    int added = 0, cells = 0;
    int p = -1;  // derniere ligne non vide
    for (int y = 0; y < (int)rows.size(); y++) {
        char f = firstNZ(rows[(size_t)y]);
        if (!f) continue;
        if (p >= 0 && inTail(rows[(size_t)p], f)) {
            char e = 0;  // un marker de la palette different de f
            for (int k = 0; k < nMarkers; k++) if (enc_sym(k) != f) { e = enc_sym(k); break; }
            if (e) { rows[(size_t)p].append((size_t)nCells, e); added++; cells += nCells; }
        }
        p = y;
    }
    if (cellsAdded) *cellsAdded = cells;
    return added;
}

inline std::string rows_text(const EncodeResult& r) {
    std::string out;
    out.reserve((size_t)(r.W + 1) * r.H + 8);
    for (auto& row : r.rows) { out += enc_text_row(row); out += '\n'; }
    out += ENC_STOP;   // pas de saut de ligne apres : sinon le jeu ajoute une ligne vide en trop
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
constexpr int DEFAULT_SKIP_MIN = 10;
constexpr int MAX_SKIP_MIN = 2048;
// Un saut deplace le curseur sans remplir le segment. Meme un fond uni peut etre a peindre.
struct SkipMode {
    bool active;
    char background;
    int minimum;
    SkipMode(bool enabled, char bg = '0', int threshold = DEFAULT_SKIP_MIN)
        : active(enabled), background(bg), minimum(std::clamp(threshold, 1, MAX_SKIP_MIN)) {}
    operator bool() const { return active; }
    bool marks(char marker, int count) const {
        return active && count >= minimum && (marker == '0' || marker == background);
    }
};

struct SkipAdvice {
    int minimum = 0;      // 0 = aucune suite admissible
    int cells = 0;
};

// Avant l'ajustement des lignes, sur les cases du dessin (sans les ajouts de Case +).
// Garder au moins 99 % des cases sautables au seuil de base, avec le moins de tags h.
inline SkipAdvice recommend_skip(const std::vector<std::string>& rows, int maxRun, char background = '0') {
    const SkipMode eligible(true, background);
    std::array<int, MAX_SKIP_MIN + 1> cells{};
    int total = 0;
    for (const auto& row : rows) {
        for (size_t i = 0; i < row.size();) {
            size_t j = i + 1;
            while (j < row.size() && row[j] == row[i]) ++j;
            int left = (int)(j - i);
            while (left > 0) {
                int n = maxRun > 0 ? std::min(maxRun, left) : left;
                if (!eligible.marks(row[i], n)) break;
                cells[std::min(n, MAX_SKIP_MIN)] += n;
                total += n;
                left -= n;
            }
            i = j;
        }
    }
    if (!total) return {};
    int kept = 0;
    for (int n = MAX_SKIP_MIN; n >= DEFAULT_SKIP_MIN; --n) {
        kept += cells[n];
        if (100LL * kept >= 99LL * total) return {n, kept};
    }
    return {};
}

inline std::string rle_row(const std::string& row, int maxRun = 0, int* marked = nullptr, SkipMode skip = true) {
    std::string out = ":";
    if (marked) *marked = 0;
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
            if (marked) {
                out += '.';
                if (skip.marks(row[i], (int)k)) {
                    out += 'h';
                    *marked += (int)k;
                }
            }
            out += ':';
            left -= k;
        }
        i = j;
    }
    return out;
}

// Le deuxieme point est obligatoire en mode Skip, meme pour une seule case.
inline bool read_rle_piece(const std::string& line, size_t begin, size_t end, SkipMode skip, char& marker, int& count) {
    size_t dot = line.find('.', begin);
    if (dot >= end || dot == begin) return false;
    marker = enc_sym_of(line.substr(begin, dot - begin));
    if (!marker) return false;
    size_t pos = dot + 1;
    count = 0;
    while (pos < end && line[pos] >= '0' && line[pos] <= '9') {
        count = count * 10 + (line[pos++] - '0');
        if (count > 100000) return false;
    }
    if (count == 0) return false;
    if (skip) {
        if (pos >= end || line[pos++] != '.') return false;
        if (skip.marks(marker, count) && (pos >= end || line[pos++] != 'h')) return false;
    }
    return pos == end;
}

inline bool rle_decode_row(const std::string& s, std::string& out, SkipMode skip = false) {
    out.clear();
    if (s.size() < 2 || s.front() != ':' || s.back() != ':') return false;
    for (size_t i = 1; i < s.size();) {
        const size_t end = s.find(':', i);
        char marker;
        int count;
        if (end == std::string::npos || !read_rle_piece(s, i, end, skip, marker, count)) return false;
        out.append(count, marker);
        i = end + 1;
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

inline bool has_skip(const std::string& ln) {
    return ln.find(".h:") != std::string::npos;
}
inline bool skip_decode_row(const std::string& ln, int W, std::string& out, SkipMode skip = true) {
    return rle_decode_row(ln, out, skip) && (W <= 0 || (int)out.size() == W);
}

// Verifie chaque morceau d'une ligne compressee (format, 2 points si skipOn, somme == W) et la repare si besoin.
inline int verify_and_fix_rle_rows(std::vector<std::string>& rleRows, const std::vector<std::string>& textRows,
                                   int maxRun, SkipMode skipOn) {
    int fixed = 0;
    rleRows.resize(textRows.size());
    std::string decoded;
    for (size_t i = 0; i < textRows.size(); i++) {
        if (!rle_decode_row(rleRows[i], decoded, skipOn) || decoded != textRows[i]) {
            int marked;
            rleRows[i] = rle_row(textRows[i], maxRun, skipOn ? &marked : nullptr, skipOn);
            fixed++;
        }
    }
    return fixed;
}
inline bool skip_decode_lines(const std::vector<std::string>& lines, int W, std::vector<std::string>& rows, SkipMode skip = true) {
    rows.clear();
    for (auto& ln : lines) {
        std::string r;
        if (!skip_decode_row(ln, W, r, skip)) return false;
        rows.push_back(std::move(r));
    }
    return true;
}
inline int skip_line_cells(const std::string& ln, int W, SkipMode skip = true) { std::string r; return skip_decode_row(ln, W, r, skip) ? (int)r.size() : -1; }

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
inline PrinterRead printer_read(const std::string& text, int maxChars, SkipMode skip = false) {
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
                char marker;
                int count;
                if (read_rle_piece(ln, i, end, skip, marker, count))
                    row.insert(row.end(), (size_t)count, enc_index_of(marker));
                else
                    pr.badPieces++;
                i = end + 1;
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
inline int rle_run_chars(int v, int len, int maxRun, SkipMode skip = false) {
    int nameLen = (v == 0 || v - 1 < 61) ? 1 : 2;   // "0", "A" : 1 caractere ; "10".."68" : 2
    int step = maxRun > 0 ? maxRun : len, total = 0;
    while (len > 0) {
        int k = std::min(len, step), d = 1;
        for (int t = k; t >= 10; t /= 10) d++;
        total += nameLen + 1 + d + 1;
        if (skip) total += skip.marks(v ? enc_sym(v - 1) : '0', k) ? 2 : 1;
        len -= k;
    }
    return total;
}

// Au-dela de la limite, le printer ne lit pas la fin de la ligne.
// Une ligne compressee trop longue est donc raccourcie : la plus petite suite (le plus petit detail) prend la couleur de sa voisine
// la plus proche, et on recommence jusqu'a ce que la ligne tienne dans maxChars. Le nombre de cases de la ligne ne change pas.
// Ne changent jamais : les cases vides (0), et la suite du premier et du dernier pixel non vide de chaque ligne (pour les coupures).
// tailCells : les suites qui touchent les tailCells dernieres cases non vides ne changent pas non plus (moyen Marker sur plusieurs cases).
// Renvoie le nombre de pixels changes ; *rowsChanged = nombre de lignes raccourcies.
inline int fit_rows_to_limit(EncodeResult& r, int maxChars, int maxRun, int* rowsChanged = nullptr, int tailCells = 1, SkipMode skip = false) {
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
        auto chars = [&]() { int t = 1; for (auto& q : runs) t += rle_run_chars(q.v, q.n, maxRun, skip); return t; };
        build();
        int len = chars();
        if (len <= maxChars) continue;
        int fnz = -1, ws = r.W;   // ws : debut de la fin de ligne gardee
        for (int x = 0; x < r.W; x++) if (g[x]) { fnz = x; break; }
        for (int x = r.W - 1, k = 0; x >= 0 && k < std::max(1, tailCells); x--) if (g[x]) { ws = x; k++; }
        bool any = false;
        while (len > maxChars) {
            int best = -1, bestTo = 0;
            double bestCost = 1e300;
            for (int i = 0; i < (int)runs.size(); i++) {
                const Run& q = runs[(size_t)i];
                if (q.v == 0) continue;                                   // une case vide reste vide
                if ((fnz >= q.x && fnz < q.x + q.n) || q.x + q.n > ws) continue;  // debut / fin de ligne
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

// Sur les lignes de texte noir et blanc, garder d'abord le contour des traits.
// Les caracteres encore disponibles servent au lissage des bords des lettres.
inline bool fit_ink_row(const std::vector<RGB>& palette, const uint8_t* src, uint8_t* row, int width,
                        int first, int tail, int limit, int maxRun, SkipMode skip, int& changed) {
    if (first < 0 || first + 1 >= tail) return false;
    auto gray = [&](int x) {
        const uint8_t* p = src + x * 3;
        return (p[0] + 2 * p[1] + p[2] + 2) / 4;
    };
    int dark = 0, light = 0, filled = 0;
    for (int x = 0; x < width; ++x) {
        if (!row[x]) continue;
        const uint8_t* p = src + x * 3;
        if (std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]}) > 16) return false;
        ++filled;
        dark += gray(x) <= 48;
        light += gray(x) >= 207;
    }
    if (!dark || !light || (dark + light) * 2 < filled) return false;

    // Eviter qu'un gris de la palette tire vers une couleur de la photo.
    // Une nuance sombre doit rester sombre, et inversement.
    std::array<int, 256> markers{};
    auto marker = [&](int level) {
        if (markers[level]) return markers[level];
        int best = INT32_MAX;
        for (size_t i = 0; i < palette.size(); ++i) {
            const auto& c = palette[i];
            int low = std::min({c[0], c[1], c[2]}), high = std::max({c[0], c[1], c[2]});
            if (level < 128 ? high >= 128 : low < 128) continue;
            int dr = c[0] - level, dg = c[1] - level, db = c[2] - level;
            int tint = dr - dg, tint2 = dg - db;
            int error = dr * dr + 2 * dg * dg + db * db + 20 * (tint * tint + tint2 * tint2);
            if (error < best) {
                best = error;
                markers[level] = (int)i + 1;
            }
        }
        return markers[level];
    };
    if (!marker(0) || !marker(255)) return false;

    struct Edge { int begin, end, color; double gain; };
    std::vector<Edge> edges;
    std::vector<uint8_t> candidate(row, row + width);
    for (int x = first + 1; x < tail;) {
        if (!row[x]) { ++x; continue; }
        int start = x, sum = 0, extreme = gray(x);
        bool ink = gray(x) < 128;
        while (x < tail && row[x] && (gray(x) < 128) == ink) {
            int value = gray(x++);
            extreme = ink ? std::min(extreme, value) : std::max(extreme, value);
            sum += value;
        }
        double mean = (double)sum / (x - start);
        int tone = std::clamp((int)std::lround(127.5 + (mean - 127.5) * 1.2), 0, 255);
        // Eviter qu'un bord gris teinte tout l'espace blanc entre deux lettres
        // ou le coeur noir d'un trait. Le lissage est remis localement ensuite.
        if (extreme <= 6) tone = 0;
        if (extreme >= 249) tone = 255;
        int base = marker(tone);
        std::fill(candidate.begin() + start, candidate.begin() + x, (uint8_t)base);

        for (int i = start; i < x;) {
            if (std::abs(gray(i) - tone) < 32) { ++i; continue; }
            int begin = i, total = 0;
            while (i < x && std::abs(gray(i) - gray(begin)) < 24 && std::abs(gray(i) - tone) > 12)
                total += gray(i++);
            int level = total / (i - begin);
            int color = marker(level);
            int before = palette[base - 1][1] - level, after = palette[color - 1][1] - level;
            int gain = (before * before - after * after) * (i - begin);
            // Un detail au milieu d'un trait demande deux changements de marker.
            if (gain > 0) edges.push_back({begin, i, color, gain / (begin == start || i == x ? 1.0 : 2.0)});
        }
    }
    auto fits = [&]() {
        int chars = 1;
        for (int x = 0; x < width;) {
            int start = x;
            while (x < width && candidate[x] == candidate[start]) ++x;
            chars += rle_run_chars(candidate[start], x - start, maxRun, skip);
            if (chars > limit) return false;
        }
        return true;
    };
    if (!fits()) return false;
    std::stable_sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.gain > b.gain; });
    for (const auto& edge : edges) {
        auto begin = candidate.begin() + edge.begin, end = candidate.begin() + edge.end;
        uint8_t old = *begin;
        std::fill(begin, end, (uint8_t)edge.color);
        if (!fits()) std::fill(begin, end, old);
    }
    for (int x = 0; x < width; ++x) changed += candidate[x] != row[x];
    std::copy(candidate.begin(), candidate.end(), row);
    return true;
}

// Ajustement des lignes trop longues en comparant chaque fusion a l'original.
// Avant : le plus petit detail prenait la couleur de son voisin, puis on recommencait : les couleurs derivaient (trainees).
// Ici : on fusionne les deux morceaux VOISINS qui abiment le moins l'image d'origine (r.src, les couleurs avant le choix
// des markers), par caractere gagne ; le morceau fusionne prend la couleur de palette la plus proche de sa couleur MOYENNE.
// Sur une photo en 1024 : 39 % de cases changees au lieu de 49 %, erreur moyenne 3,8 au lieu de 4,4 (2,3 sans limite).
// Ne changent jamais : les cases vides (0), le nombre de cases de la ligne, et la couleur du premier et du dernier pixel
// non vide (pour les coupures entre lignes). Sans r.src (taille differente), on fait comme avant.
inline int fit_rows_smart(EncodeResult& r, int maxChars, int maxRun, int* rowsChanged = nullptr, int tailCells = 1, SkipMode skip = false) {
    if (r.src.size() != (size_t)r.W * r.H * 3) return fit_rows_to_limit(r, maxChars, maxRun, rowsChanged, tailCells, skip);
    const int W = r.W, K = (int)r.pal.size();
    int changedPx = 0, rowsCh = 0;
    std::vector<std::array<double, 3>> P((size_t)K);
    std::vector<double> P2((size_t)K);
    for (int k = 0; k < K; k++) {
        P[k] = {(double)r.pal[k][0], (double)r.pal[k][1], (double)r.pal[k][2]};
        P2[k] = P[k][0] * P[k][0] + P[k][1] * P[k][1] + P[k][2] * P[k][2];
    }
    auto nearest = [&](const double* m) {   // la couleur de palette la plus proche (1..K)
        int best = 0;
        double bd = 1e300;
        for (int k = 0; k < K; k++) {
            double a = P[k][0] - m[0], b = P[k][1] - m[1], c = P[k][2] - m[2], d = a * a + b * b + c * c;
            if (d < bd) { bd = d; best = k; }
        }
        return best + 1;
    };
    // erreur d'un morceau de n cases (somme des couleurs s) peint avec la couleur c, a une constante pres
    auto cost = [&](double n, const double* s, int c) {
        const auto& p = P[(size_t)c - 1];
        return n * P2[(size_t)c - 1] - 2 * (p[0] * s[0] + p[1] * s[1] + p[2] * s[2]);
    };
    struct Seg { int x, n, c; double s[3]; bool lock, zero, alive; int prev, next, ver; };
    struct Cand { double score; int i, vi, vj, c; };
    auto later = [](const Cand& a, const Cand& b) { return a.score > b.score; };
    std::vector<Seg> segs;
    for (int y = 0; y < r.H; y++) {
        uint8_t* g = &r.grid[(size_t)y * W];
        const uint8_t* sp = &r.src[(size_t)y * W * 3];
        int fnz = -1, ws = W;   // ws : debut de la fin de ligne gardee (les tailCells dernieres cases non vides)
        for (int x = 0; x < W; x++) if (g[x]) { fnz = x; break; }
        for (int x = W - 1, k = 0; x >= 0 && k < std::max(1, tailCells); x--) if (g[x]) { ws = x; k++; }
        // les morceaux de depart = les suites de la ligne
        segs.clear();
        int total = 1;
        for (int x = 0; x < W;) {
            int v = g[x], s0 = x;
            Seg q{};
            while (x < W && g[x] == v) { q.s[0] += sp[x * 3]; q.s[1] += sp[x * 3 + 1]; q.s[2] += sp[x * 3 + 2]; x++; }
            q.x = s0; q.n = x - s0; q.c = v; q.zero = v == 0; q.alive = true;
            q.lock = v && ((fnz >= s0 && fnz < x) || x > ws);   // premier pixel / fin de ligne : couleur fixe
            segs.push_back(q);
            total += rle_run_chars(v, q.n, maxRun, skip);
        }
        if (total <= maxChars) continue;
        if (fit_ink_row(r.pal, sp, g, W, fnz, ws, maxChars, maxRun, skip, changedPx)) {
            ++rowsCh;
            continue;
        }
        const int S = (int)segs.size();
        for (int i = 0; i < S; i++) { segs[(size_t)i].prev = i - 1; segs[(size_t)i].next = i + 1 < S ? i + 1 : -1; }
        // ce que coute la fusion du morceau i avec le suivant (erreur ajoutee par caractere gagne)
        auto eval = [&](int i, Cand& out) {
            int j = segs[(size_t)i].next;
            if (j < 0) return false;
            const Seg& a = segs[(size_t)i];
            const Seg& b = segs[(size_t)j];
            if (a.zero || b.zero) return false;   // une case vide reste vide
            double s[3] = {a.s[0] + b.s[0], a.s[1] + b.s[1], a.s[2] + b.s[2]}, n = a.n + b.n;
            int c;
            if (a.lock && b.lock) { if (a.c != b.c) return false; c = a.c; }
            else if (a.lock) c = a.c;
            else if (b.lock) c = b.c;
            else { double m[3] = {s[0] / n, s[1] / n, s[2] / n}; c = nearest(m); }
            int saved = rle_run_chars(a.c, a.n, maxRun, skip) + rle_run_chars(b.c, b.n, maxRun, skip) - rle_run_chars(c, a.n + b.n, maxRun, skip);
            if (saved <= 0) return false;
            double d = std::max(0.0, cost(n, s, c) - cost(a.n, a.s, a.c) - cost(b.n, b.s, b.c));
            out = {d / saved, i, a.ver, b.ver, c};
            return true;
        };
        std::priority_queue<Cand, std::vector<Cand>, decltype(later)> pq(later);
        Cand cd;
        for (int i = 0; i < S; i++) if (eval(i, cd)) pq.push(cd);
        while (total > maxChars && !pq.empty()) {
            Cand t = pq.top();
            pq.pop();
            Seg& a = segs[(size_t)t.i];
            if (!a.alive || a.ver != t.vi) continue;   // ce morceau a change depuis : on a deja recalcule
            int j = a.next;
            if (j < 0 || !segs[(size_t)j].alive || segs[(size_t)j].ver != t.vj) continue;
            Seg& b = segs[(size_t)j];
            total -= rle_run_chars(a.c, a.n, maxRun, skip) + rle_run_chars(b.c, b.n, maxRun, skip);
            a.n += b.n;
            for (int k = 0; k < 3; k++) a.s[k] += b.s[k];
            a.c = t.c; a.lock = a.lock || b.lock; a.next = b.next;
            if (b.next >= 0) segs[(size_t)b.next].prev = t.i;
            b.alive = false;
            a.ver++;
            total += rle_run_chars(a.c, a.n, maxRun, skip);
            if (a.prev >= 0 && eval(a.prev, cd)) pq.push(cd);
            if (eval(t.i, cd)) pq.push(cd);
        }
        int before = changedPx;
        for (auto& q : segs) {
            if (!q.alive) continue;
            for (int x = q.x; x < q.x + q.n; x++) if (g[x] != q.c) { g[x] = (uint8_t)q.c; changedPx++; }
        }
        if (changedPx > before) rowsCh++;
    }
    if (changedPx) {
        rows_from_grid(r);
        std::fill(r.counts.begin(), r.counts.end(), 0);
        for (auto v : r.grid) if (v && (int)r.counts.size() >= v) r.counts[(size_t)v - 1]++;
    }
    if (rowsChanged) *rowsChanged = rowsCh;
    return changedPx;
}

inline std::string join_rows(const std::vector<std::string>& rows) {
    std::string out;
    for (auto& row : rows) { out += row; out += '\n'; }
    out += ENC_STOP;   // pas de saut de ligne apres : sinon le jeu ajoute une ligne vide en trop
    return out;
}

// ---- format de Encoder.py (version /DCV2_HORIZONTAL) ------------------------------------------
// Toute l'image est une seule suite de cases : ligne par ligne pour Luna, colonne par colonne (comme le script Python) pour Ooflord.
// Un morceau = {Symbole}{Nombre}: ou {Nombre} = les cases EN PLUS de la premiere : 1 case = "①0:", 5 cases = "①4:".
// Les morceaux entiers sont ranges dans des lignes de maxChars caracteres : une ligne du texte n'est PAS une ligne du dessin.
constexpr int SYM_COLORS = 100;   // ① a ⑳, ⑴ a ⒇, ⒈ a ⒛, ⒜ a ⒵, Ⓐ a Ⓝ : ils se suivent dans Unicode (U+2460 a U+24C3)
inline std::string sym_name(int idx) {
    const int cp = 0x2460 + idx;
    return {(char)0xE2, (char)(0x80 | ((cp >> 6) & 63)), (char)(0x80 | (cp & 63))};
}
// nombre de caracteres d'un texte UTF-8 (un symbole = 3 octets mais 1 caractere)
inline int text_chars(const std::string& s) {
    return (int)std::count_if(s.begin(), s.end(), [](char c) { return ((unsigned char)c & 0xC0) != 0x80; });
}
// echange lignes et colonnes : les cases d'un dessin W x H rangees colonne par colonne (deux fois = le dessin d'origine)
template <class T>
inline std::vector<T> turned(const std::vector<T>& cells, int W, int H) {
    std::vector<T> out(cells.size());
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) out[(size_t)x * H + y] = cells[(size_t)y * W + x];
    return out;
}
// grid : les cases dans l'ordre du printer, 1 = premiere couleur (jamais 0 : ce format n'a pas de case vide)
inline std::vector<std::string> sym_lines(const std::vector<uint8_t>& grid, int maxChars) {
    std::vector<std::string> lines;
    int used = 0;
    for (size_t i = 0, j; i < grid.size(); i = j) {
        for (j = i + 1; j < grid.size() && grid[j] == grid[i];) j++;
        const std::string count = std::to_string(j - i - 1);
        const int n = (int)count.size() + 2;
        if (lines.empty() || used + n > maxChars) { lines.emplace_back(); used = 0; }
        lines.back() += sym_name(grid[i] - 1) + count + ':';
        used += n;
    }
    return lines;
}
// relit ce texte comme le printer : les cases se suivent et passent a la ligne du dessin toutes les W cases
inline PrinterRead sym_read(const std::string& text, int W, int maxChars) {
    PrinterRead pr;
    pr.stop = true;   // pas de ./stop dans ce format
    for (size_t pos = 0; pos < text.size();) {
        const size_t e = std::min(text.find('\n', pos), text.size());
        const std::string ln = text.substr(pos, e - pos);
        pos = e + 1;
        if (text_chars(ln) > maxChars) pr.cutLines++;
        for (size_t i = 0; i < ln.size();) {
            const size_t end = std::min(ln.find(':', i), ln.size());
            int idx = -1, count = 0;
            if (end >= i + 3) idx = ((ln[i + 1] & 63) << 6 | (ln[i + 2] & 63)) - (0x2460 & 0xFFF);
            if (idx < 0 || idx >= SYM_COLORS || ln.compare(i, 3, sym_name(idx)) != 0) idx = -1;
            const bool digits = end > i + 3 && end <= i + 10 && std::all_of(ln.begin() + i + 3, ln.begin() + end, [](char c) { return c >= '0' && c <= '9'; });
            if (digits) count = std::stoi(ln.substr(i + 3, end - i - 3)) + 1;
            if (end == ln.size() || idx < 0 || !digits) pr.badPieces++;
            else pr.cell.insert(pr.cell.end(), (size_t)count, idx);
            i = end + 1;
        }
    }
    if (W <= 0) return pr;
    if (pr.cell.size() % W) pr.badPieces++;   // la derniere ligne du dessin n'est pas complete
    pr.W = W;
    pr.H = (int)((pr.cell.size() + W - 1) / W);
    pr.cell.resize((size_t)pr.W * pr.H, -1);
    return pr;
}
// count lignes a partir de first, puis une ligne vide comme Encoder.py : le printer y passe a la data table suivante.
// Il faut les deux sauts de ligne : avec un seul, le jeu ne fait pas la ligne vide.
inline std::string join_part(const std::vector<std::string>& rows, size_t first, size_t count) {
    std::string out;
    for (size_t i = first; i < std::min(rows.size(), first + count); i++) out += rows[i] + '\n';
    return out + '\n';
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
inline Img result_image(const EncodeResult& r, int k, bool emptyDark, bool beforePalette = false) {
    Img o;
    beforePalette = beforePalette && r.src.size() == r.grid.size() * 3;
    o.w = r.W * k; o.h = r.H * k;
    o.px.assign((size_t)o.w * o.h * 4, 0);
    for (int y = 0; y < o.h; y++)
        for (int x = 0; x < o.w; x++) {
            size_t i = (size_t)(y / k) * r.W + (x / k);
            int v = r.grid[i];
            uint8_t* q = &o.px[((size_t)y * o.w + x) * 4];
            if (v) {
                const uint8_t* rgb = beforePalette ? r.src.data() + 3 * i : r.pal[v - 1].data();
                q[0] = rgb[0]; q[1] = rgb[1]; q[2] = rgb[2]; q[3] = 255;
            }
            else if (emptyDark) { q[0] = q[1] = q[2] = 22; q[3] = 255; }
        }
    return o;
}
