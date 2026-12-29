// Petit test de l'encodeur : combien de couleurs sont vraiment utilisees ?
// Compile avec :  cl /nologo /std:c++20 /O2 /utf-8 /EHsc /I..\src encoder_test.cpp
#include "automation.h"
#undef small   // macro de windows.h, nom de variable plus bas
#include "encoder.h"
#include "fidelity.h"
#include <chrono>
#include <cstdio>

static Img gradient(int w, int h) {  // une "photo" : degrade + formes
    Img im;
    im.w = w; im.h = h;
    im.px.resize((size_t)w * h * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t* p = &im.px[((size_t)y * w + x) * 4];
            float u = (float)x / w, v = (float)y / h;
            p[0] = (uint8_t)(255 * u);
            p[1] = (uint8_t)(255 * v);
            p[2] = (uint8_t)(255 * (1 - u) * (0.5f + 0.5f * v));
            if ((x - w / 2) * (x - w / 2) + (y - h / 3) * (y - h / 3) < (w / 12) * (w / 12)) { p[0] = 255; p[1] = 120; p[2] = 180; }
            p[3] = 255;
        }
    return im;
}

static Img flat16(int w, int h) {  // un dessin a 16 couleurs franches
    Img im;
    im.w = w; im.h = h;
    im.px.resize((size_t)w * h * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t* p = &im.px[((size_t)y * w + x) * 4];
            int k = (x * 4 / w) + 4 * (y * 4 / h);
            p[0] = (uint8_t)(k * 16); p[1] = (uint8_t)(255 - k * 12); p[2] = (uint8_t)((k * 53) % 256); p[3] = 255;
        }
    return im;
}

#pragma comment(lib, "user32.lib")   // clics et fenetres de automation.h
#pragma comment(lib, "crypt32.lib")  // secret_lock de common.h
int main() {
    const auto& codes = enc_codes();
    printf("caracteres disponibles : %zu (dernier = %s)\n", codes.size(), codes.back().c_str());
    Img g = gradient(800, 600);
    for (int K : {16, 50, 61}) {
        auto t0 = std::chrono::steady_clock::now();
        EncodeResult r = encode_image(g, 256, 0, K, false, false, false);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        bool pink = false;
        for (auto& c : r.pal) if (c[0] > 230 && c[1] > 100 && c[1] < 140 && c[2] > 160) pink = true;
        printf("degrade, %3d demandees -> %3zu utilisees, rose garde: %s, premier pixel ligne %d, %.0f ms\n", K, r.pal.size(), pink ? "oui" : "non", r.firstY, ms);
    }
    Img f = flat16(400, 400);
    EncodeResult a = encode_image(f, 128, 128, 120, false, true, false);
    EncodeResult b = encode_image(f, 128, 128, 120, false, false, false);
    printf("dessin 16 couleurs, exactes : %zu utilisees (exact=%d) ; lisse : %zu utilisees\n", a.pal.size(), (int)a.exact, b.pal.size());
    // en memoire, chaque ligne garde 1 caractere par pixel (meme les markers a 2 chiffres) : 128 pixels = 128 caracteres
    EncodeResult c = encode_image(g, 128, 128, 120, false, false, false);
    int bad = 0;
    for (auto& row : c.rows) if ((int)row.size() != 128) bad++;
    printf("lignes de 128 caracteres : %s\n", bad ? "NON" : "oui");
    // fond bleu fonce (pas blanc) avec un carre rouge et un rond jaune : le fond doit devenir '0'
    Img bgimg;
    bgimg.w = bgimg.h = 100;
    bgimg.px.resize(100 * 100 * 4);
    for (int y = 0; y < 100; y++)
        for (int x = 0; x < 100; x++) {
            uint8_t* p = &bgimg.px[((size_t)y * 100 + x) * 4];
            p[0] = 20 + (x + y) % 5; p[1] = 30; p[2] = 90; p[3] = 255;  // un peu de bruit, comme un jpg
            if (x >= 20 && x < 45 && y >= 30 && y < 60) { p[0] = 230; p[1] = 30; p[2] = 40; }
            if ((x - 70) * (x - 70) + (y - 50) * (y - 50) < 150) { p[0] = 250; p[1] = 220; p[2] = 40; }
        }
    // compression simple :A.99:c.12: (version test)
    {
        std::string ex = std::string(99, 'A') + std::string(12, 'c');
        const std::pair<std::string, std::string> cases[] = {{"0000AAAAcc", ":0.4:A.4:c.2:"}, {"444444444", ":4.9:"}, {"AB", ":A.1:B.1:"}, {"0", ":0.1:"},
                                                             {"AAAAAAAAAA", ":A.10:"}, {ex, ":A.99:c.12:"}, {"1122233", ":1.2:2.3:3.2:"}};
        int ok = 0, n = 0;
        for (auto& c : cases) {
            std::string got = rle_row(c.first), back;
            bool good = got == c.second && rle_decode_row(got, back) && back == c.first;
            if (!good) printf("  compression : '%s' -> '%s' (attendu '%s')\n", c.first.c_str(), got.c_str(), c.second.c_str());
            ok += good; n++;
        }
        printf("compression simple : %d/%d cas ok (exemple : %s)\n", ok, n, rle_row(ex).c_str());
        // un texte abime doit etre refuse, pas lu de travers
        const char* wrong[] = {":A.99", "A.99:", ":A99:", ":A.:", "::", ":", ":.3:", ":A.0:", ":A.3:B", ":AB.3:"};
        int refused = 0;
        for (auto w : wrong) { std::string b; if (!rle_decode_row(w, b)) refused++; }
        printf("textes abimes refuses : %d/%d\n", refused, (int)(sizeof(wrong) / sizeof(wrong[0])));
        // test au hasard : il faut TOUJOURS retrouver le meme dessin, avec ou sans "garder la ligne normale"
        uint32_t seed = 12345;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
        int bad = 0, total = 0, plainKept = 0, colonInPlain = 0;
        size_t rawAll = 0, packAll = 0, keepAll = 0;
        for (int t = 0; t < 600; t++) {
            int W = 1 + rnd() % 70, H = 1 + rnd() % 30, K = 1 + rnd() % 6, mode = rnd() % 4;
            std::vector<std::string> gr;
            for (int y = 0; y < H; y++) {
                std::string s;
                for (int x = 0; x < W; x++) {
                    char ch;
                    if (mode == 0) ch = rnd() % 2 ? '0' : (char)('1' + rnd() % K);                    // du bruit
                    else if (mode == 1) ch = (x / 5 + y / 3) % 2 ? '0' : (char)('1' + (x / 5) % K);   // des blocs
                    else if (mode == 2) ch = "Az"[(x + y) % 2];                                        // damier
                    else ch = (x < W / 3) ? '0' : (char)('a' + (y / 4) % K);                           // des bandes
                    s += ch;
                }
                gr.push_back(s);
            }
            for (bool keep : {false, true}) {
                auto lines = rle_lines(gr, keep);
                std::vector<std::string> back;
                total++;
                if (!rle_decode_lines(lines, W, back) || back != gr) bad++;
                for (size_t i = 0; i < lines.size(); i++) {
                    if (keep && lines[i][0] != ':') plainKept++;
                    if (lines[i][0] != ':' && lines[i].find(':') != std::string::npos) colonInPlain++;
                    if (keep && lines[i].size() > gr[i].size() && lines[i][0] == ':' && gr[i].size() <= lines[i].size()) bad++;  // jamais plus long que la ligne normale
                }
                for (auto& s : gr) if (!keep) rawAll += s.size() + 1;
                for (auto& s : lines) (keep ? keepAll : packAll) += s.size() + 1;
            }
        }
        printf("test au hasard : %d compressions, %d erreurs, %d lignes normales gardees, ':' dans une ligne normale : %d\n", total, bad, plainKept, colonInPlain);
        printf("  (au hasard : %zu caracteres -> %zu compresse, %zu en gardant les lignes normales)\n", rawAll, packAll, keepAll);
        // un vrai dessin : degrade 256 px
        EncodeResult e = encode_image(g, 256, 0, 16, false, false, true);
        size_t raw = 0;
        for (auto& r : e.rows) raw += r.size() + 1;
        for (bool keep : {false, true}) {
            auto lines = rle_lines(e.rows, keep);
            size_t pk = 0;
            for (auto& s : lines) pk += s.size() + 1;
            std::vector<std::string> back3;
            printf("degrade 256 px, %-26s : %zu -> %zu caracteres, identique : %s\n", keep ? "(garder lignes normales)" : "(tout compresse)", raw, pk,
                   rle_decode_lines(lines, e.W, back3) && back3 == e.rows ? "oui" : "NON");
        }
    }
    // canvas complet : une image 6x4 au centre d'un canvas 10x8
    {
        Img small;
        small.w = 6; small.h = 4;
        small.px.resize(6 * 4 * 4);
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 6; x++) {
                uint8_t* p = &small.px[((size_t)y * 6 + x) * 4];
                p[0] = (x < 3) ? 255 : 20; p[1] = (y < 2) ? 40 : 200; p[2] = 60; p[3] = 255;
            }
        EncodeResult e = encode_image(small, 6, 4, 4, false, false, false);
        std::string before = e.rows[0];
        int fx = e.firstX, fy = e.firstY;
        pad_to_canvas(e, 10, 8);
        bool dims = e.W == 10 && e.H == 8 && (int)e.rows.size() == 8 && e.padded && e.origW == 6 && e.origH == 4;
        bool rowsOk = true;
        for (auto& r : e.rows) if ((int)r.size() != 10) rowsOk = false;
        bool center = e.rows[0] == "0000000000" && e.rows[2].substr(2, 6) == before && e.rows[2].substr(0, 2) == "00" && e.rows[2].substr(8) == "00";
        bool first = e.firstX == fx + 2 && e.firstY == fy + 2;
        EncodeResult e2 = encode_image(small, 6, 4, 4, false, false, false);
        pad_to_canvas(e2, 4, 4);   // canvas plus petit que l'image : on ne coupe rien
        printf("canvas complet : taille %s, lignes toutes de 10 %s, image au centre %s, premier pixel decale %s, plus petit que l'image : %s\n", dims ? "ok" : "NON", rowsOk ? "ok" : "NON",
               center ? "ok" : "NON", first ? "ok" : "NON", (e2.W == 6 && e2.H == 4 && !e2.padded) ? "ok (rien coupe)" : "NON");
    }
    // coupure entre deux lignes : meme marker a la fin de la ligne N et au debut de la ligne N+1
    {
        // 1) il reste des markers libres : le dernier pixel de la ligne 0 prend un marker EN DOUBLE (meme couleur), aucune erreur de couleur
        EncodeResult j;
        j.W = 4; j.H = 2;
        j.grid = {1, 1, 2, 2, 2, 2, 1, 1};
        j.pal = {{10, 10, 10}, {200, 40, 40}};
        j.counts = {4, 4};
        rows_from_grid(j);
        int n1 = break_row_joins(j);
        bool ok1 = n1 == 1 && j.pal.size() == 3 && j.pal[2] == j.pal[1] && j.rows[0] == "1123" && j.rows[1] == "2211" && j.rows[0].back() != j.rows[1][0];
        bool cnt1 = j.counts[0] == 4 && j.counts[1] == 3 && j.counts[2] == 1;
        printf("coupure, marker libre (en double) : %s ; compteurs %s\n", ok1 ? "ok" : "NON", cnt1 ? "ok" : "NON");
        // 2) palette pleine (61) : le pixel prend la couleur voisine la plus proche
        EncodeResult k;
        k.W = 3; k.H = 2;
        k.grid = {1, 2, 3, 3, 2, 2};
        for (int c = 0; c < ENC_MAX_COLORS; c++) k.pal.push_back({(uint8_t)(c * 2), 0, 0});   // palette pleine (61, ou 120 en version test)
        k.counts.assign(ENC_MAX_COLORS, 0);
        k.counts[0] = 1; k.counts[1] = 3; k.counts[2] = 2;
        rows_from_grid(k);
        int n2 = break_row_joins(k);
        bool ok2 = n2 == 1 && (int)k.pal.size() == ENC_MAX_COLORS && k.rows[0] == "122" && k.rows[1] == "322" && k.counts[2] == 1 && k.counts[1] == 4;
        printf("coupure, palette pleine (couleur voisine) : %s\n", ok2 ? "ok" : "NON");
        // 3) rien a corriger : la 1ere et la 2e ligne ont des markers differents, ou un 0
        EncodeResult z;
        z.W = 3; z.H = 3;
        z.grid = {1, 2, 3, 2, 1, 0, 0, 2, 2};
        z.pal = {{1, 1, 1}, {2, 2, 2}, {3, 3, 3}};
        z.counts = {2, 3, 2};
        rows_from_grid(z);
        printf("coupure, rien a corriger : %s\n", break_row_joins(z) == 0 && z.rows[0] == "123" ? "ok" : "NON");
        // 3b) un 0 ne leve pas le marker : 1 00 / 000 / 00 1 -> le meme marker 1 est pose a la fin de la ligne 0 et au debut de la ligne 2
        EncodeResult zz;
        zz.W = 3; zz.H = 3;
        zz.grid = {1, 0, 0, 0, 0, 0, 0, 0, 1};
        zz.pal = {{10, 10, 10}, {200, 40, 40}};
        zz.counts = {2, 0};
        rows_from_grid(zz);
        int nzz = break_row_joins(zz);
        printf("coupure a travers des 0 et une ligne vide : %s (%s %s %s)\n", nzz == 1 && zz.rows[0] == "300" && zz.rows[1] == "000" && zz.rows[2] == "001" ? "ok" : "NON",
               zz.rows[0].c_str(), zz.rows[1].c_str(), zz.rows[2].c_str());
        // 3c) des lignes d'un seul pixel, toujours le meme marker : on ne doit pas en creer de nouvelles coupures
        EncodeResult ch;
        ch.W = 3; ch.H = 4;
        ch.grid = {1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0};
        ch.pal = {{10, 10, 10}, {200, 40, 40}};
        ch.counts = {4, 0};
        rows_from_grid(ch);
        int nch = break_row_joins(ch);
        bool chainOk = true;
        int prevLast = 0;
        for (int y = 0; y < ch.H; y++) {
            int fnz = 0, lnz = 0;
            for (int x = 0; x < ch.W; x++) { int v = ch.grid[(size_t)y * ch.W + x]; if (v) { if (!fnz) fnz = v; lnz = v; } }
            if (!fnz) continue;
            if (prevLast && prevLast == fnz) chainOk = false;
            prevLast = lnz;
        }
        printf("coupures en chaine (lignes d'un seul pixel) : %s (%d corrigees : %s %s %s %s)\n", chainOk && nch == 3 ? "ok" : "NON", nch, ch.rows[0].c_str(), ch.rows[1].c_str(), ch.rows[2].c_str(), ch.rows[3].c_str());
        // 4) au hasard : jamais deux lignes de suite avec le meme marker a la coupure, les compteurs restent justes
        uint32_t s2 = 777;
        auto rn = [&]() { s2 = s2 * 1664525u + 1013904223u; return s2 >> 8; };
        int tests = 0, bad = 0, fixed = 0, dups = 0;
        for (int t = 0; t < 300; t++) {
            EncodeResult q;
            q.W = 2 + rn() % 20; q.H = 2 + rn() % 12;
            int P = 1 + rn() % 61;
            for (int c = 0; c < P; c++) q.pal.push_back({(uint8_t)rn(), (uint8_t)rn(), (uint8_t)rn()});
            q.counts.assign(P, 0);
            q.grid.assign((size_t)q.W * q.H, 0);
            for (auto& v : q.grid) v = (rn() % 5 == 0) ? 0 : (uint8_t)(1 + rn() % P);
            for (auto v : q.grid) if (v) q.counts[v - 1]++;
            long before = 0;
            for (int c : q.counts) before += c;
            rows_from_grid(q);
            int fx = break_row_joins(q);
            fixed += fx;
            if ((int)q.pal.size() > P) dups++;
            long after = 0;
            for (int c : q.counts) after += c;
            bool ok = before == after && fx <= q.H - 1 && (int)q.pal.size() <= ENC_MAX_COLORS && (int)q.counts.size() == (int)q.pal.size();
            int prevLast = 0;   // dernier pixel non vide de la derniere ligne non vide
            for (int y = 0; y < q.H; y++) {
                int fnz = 0, lnz = 0;
                for (int x = 0; x < q.W; x++) { int v = q.grid[(size_t)y * q.W + x]; if (v) { if (!fnz) fnz = v; lnz = v; } }
                if (!fnz) continue;
                if (prevLast && prevLast == fnz) ok = false;   // meme marker de part et d'autre de la coupure : raté
                prevLast = lnz;
            }
            std::vector<std::string> keep = q.rows;
            rows_from_grid(q);
            if (keep != q.rows) ok = false;   // les lignes du texte suivent bien la grille
            tests++;
            if (!ok) bad++;
        }
        printf("coupures au hasard : %d essais, %d erreurs, %d coupures corrigees, %d fois avec un marker en double\n", tests, bad, fixed, dups);
    }
    // coupure sur plusieurs cases (4 decembre 2026) : :1.12: puis :1.12: -> :1.7:2.5: (le marker 2 = le meme 1 en double)
    {
        EncodeResult j;
        j.W = 12; j.H = 2;
        j.grid.assign(24, 1);
        j.pal = {{10, 10, 10}};
        j.counts = {24};
        rows_from_grid(j);
        int px = 0, n = break_row_joins(j, 5, &px);
        bool ok = n == 1 && px == 5 && j.rows[0] == "111111122222" && j.rows[1] == std::string(12, '1') && j.pal.size() == 2 && j.pal[1] == j.pal[0];
        printf("coupure sur 5 cases : %s (%s, %d pixels)\n", ok ? "ok" : "NON", rle_row(j.rows[0]).c_str(), px);
        // melange : seules les cases du marker de la ligne suivante changent, les autres gardent leur couleur
        EncodeResult m;
        m.W = 8; m.H = 2;
        m.grid = {1, 1, 2, 1, 2, 1, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0};
        m.pal = {{10, 10, 10}, {200, 40, 40}};
        m.counts = {6, 3};
        rows_from_grid(m);
        int pm = 0, nm = break_row_joins(m, 5, &pm);
        printf("coupure sur 5 cases, melange : %s (%s)\n", nm == 1 && pm == 3 && m.rows[0] == "11232323" ? "ok" : "NON", m.rows[0].c_str());
        // auto selon la largeur
        printf("cases auto : %s (128 %d, 256 %d, 512 %d, 1024 %d)\n",
               join_cells_auto(128) == 4 && join_cells_auto(256) == 4 && join_cells_auto(512) == 5 && join_cells_auto(1024) == 9 ? "ok" : "NON",
               join_cells_auto(128), join_cells_auto(256), join_cells_auto(512), join_cells_auto(1024));
        // au hasard, 1 a 9 cases : le marker du debut de la ligne suivante n'est jamais dans les N dernieres cases non vides
        uint32_t s5 = 31337;
        auto rn = [&]() { s5 = s5 * 1664525u + 1013904223u; return s5 >> 8; };
        int tests = 0, bad = 0;
        for (int t = 0; t < 500; t++) {
            EncodeResult q;
            q.W = 2 + rn() % 24; q.H = 2 + rn() % 12;
            int P = 1 + rn() % (t % 2 ? 6 : ENC_MAX_COLORS), N = 1 + rn() % 9;   // une fois sur deux palette pleine (couleur voisine)
            for (int c = 0; c < P; c++) q.pal.push_back({(uint8_t)rn(), (uint8_t)rn(), (uint8_t)rn()});
            q.counts.assign(P, 0);
            q.grid.assign((size_t)q.W * q.H, 0);
            for (auto& v : q.grid) v = (rn() % 4 == 0) ? 0 : (uint8_t)(1 + rn() % std::min(P, 3));
            for (auto v : q.grid) if (v) q.counts[v - 1]++;
            std::vector<uint8_t> before = q.grid;
            rows_from_grid(q);
            int pxq = 0;
            break_row_joins(q, N, &pxq);
            bool ok = (int)q.pal.size() <= ENC_MAX_COLORS;
            int changedQ = 0;
            for (size_t i = 0; i < before.size(); i++) {
                if ((before[i] == 0) != (q.grid[i] == 0)) ok = false;   // une case vide reste vide
                if (before[i] != q.grid[i]) changedQ++;
            }
            if (changedQ != pxq) ok = false;
            long cnt = 0;
            for (int c : q.counts) cnt += c;
            long nz = 0;
            for (auto v : q.grid) if (v) nz++;
            if (cnt != nz) ok = false;
            int prev = -1;
            for (int y = 0; y < q.H; y++) {
                int f = 0;
                for (int x = 0; x < q.W; x++) if (q.grid[(size_t)y * q.W + x]) { f = q.grid[(size_t)y * q.W + x]; break; }
                if (!f) continue;
                if (prev >= 0)
                    for (int x = q.W - 1, k = 0; x >= 0 && k < N; x--) {
                        int v = q.grid[(size_t)prev * q.W + x];
                        if (!v) continue;
                        if (v == f) ok = false;
                        k++;
                    }
                prev = y;
            }
            tests++;
            if (!ok) bad++;
        }
        printf("coupures sur N cases au hasard : %d essais, %d erreurs\n", tests, bad);
        // Case + sur 4 cases
        std::vector<std::string> c1 = {"1122", "2211"};
        int cc = 0, ca = add_clearance_cells(c1, 3, 4, &cc);
        printf("case en plus sur 4 cases : %s (%s %s)\n", ca == 1 && cc == 4 && c1[0] == "11221111" && c1[1] == "2211" ? "ok" : "NON", c1[0].c_str(), c1[1].c_str());
        // la mise a la limite de 280 ne touche pas les cases du bout
        EncodeResult f;
        f.W = 200; f.H = 2;
        f.pal = {{0, 0, 0}, {255, 255, 255}, {250, 250, 250}};
        f.counts = {0, 0, 0};
        f.grid.assign(400, 3);   // la ligne 1 commence par le marker 3
        for (int x = 0; x < 200; x++) f.grid[x] = (uint8_t)(x % 2 ? 2 : 3);
        for (auto v : f.grid) f.counts[v - 1]++;
        rows_from_grid(f);
        break_row_joins(f, 6);
        std::string tailBefore = f.rows[0].substr(194);
        fit_rows_to_limit(f, 120, 0, nullptr, 6);
        std::string l0 = rle_row(f.rows[0]);
        printf("limite + cases du bout : %s (%zu car., fin %s)\n", l0.size() <= 120 && f.rows[0].substr(194) == tailBefore ? "ok" : "NON", l0.size(), f.rows[0].substr(194).c_str());
    }
    // suites longues : decoupees en morceaux de maxRun (le jeu ne fait pas bien une suite trop longue d'un coup)
    {
        std::string twentyFive(25, 'A');
        std::string s1 = rle_row(twentyFive, 20), b1;
        bool ok1 = s1 == ":A.20:A.5:" && rle_decode_row(s1, b1) && b1 == twentyFive;
        bool ok2 = rle_row("AAAA", 0) == ":A.4:";
        std::string mix = std::string(40, '1') + std::string(3, '2');
        std::string s3 = rle_row(mix, 20), b3;
        bool ok3 = s3 == ":1.20:1.20:2.3:" && rle_decode_row(s3, b3) && b3 == mix;
        uint32_t s4 = 99;
        auto rq = [&]() { s4 = s4 * 1664525u + 1013904223u; return s4 >> 8; };
        int badS = 0;
        for (int t = 0; t < 300; t++) {
            int M = 1 + rq() % 12;
            int W2 = 1 + rq() % 90;
            std::string row;
            for (int x = 0; x < W2; x++) row += (char)('0' + rq() % 3);
            std::string enc = rle_row(row, M), back;
            bool good = rle_decode_row(enc, back) && back == row;
            for (size_t i = 1; i < enc.size(); i++) {
                if (enc[i] != '.') continue;
                size_t j = i + 1;
                int n = 0;
                while (j < enc.size() && enc[j] >= '0' && enc[j] <= '9') n = n * 10 + (enc[j++] - '0');
                if (n > M) good = false;
            }
            if (!good) badS++;
        }
        printf("suites longues : %s ; sans decoupe %s ; melange %s ; au hasard : %d erreurs sur 300\n", ok1 ? "ok" : "NON", ok2 ? "ok" : "NON", ok3 ? "ok" : "NON", badS);
    }
    // moyen 2 : une case EN PLUS a droite de la ligne (l'image ne change pas)
    {
        std::vector<std::string> r1 = {"1122", "2211", "0110"};
        int a1 = add_clearance_cells(r1, 3);
        std::vector<std::string> w1 = {"11221", "22112", "0110"};
        printf("case en plus, cas simple : %s (%d ajoutees : %s %s %s)\n", (r1 == w1 && a1 == 2) ? "ok" : "NON", a1, r1[0].c_str(), r1[1].c_str(), r1[2].c_str());
        std::vector<std::string> r2 = {"100", "000", "001"};
        int a2 = add_clearance_cells(r2, 3);
        printf("case en plus, a travers des 0 et une ligne vide : %s (%s %s %s)\n", (r2 == std::vector<std::string>{"1002", "000", "001"} && a2 == 1) ? "ok" : "NON", r2[0].c_str(), r2[1].c_str(), r2[2].c_str());
        std::vector<std::string> r3 = {"12", "13"};
        printf("case en plus, rien a ajouter : %s\n", (add_clearance_cells(r3, 3) == 0 && r3[0] == "12") ? "ok" : "NON");
        // au hasard : jamais deux lignes de suite avec le meme marker a la coupure, et l'image (le debut de chaque ligne) ne change jamais
        uint32_t s3 = 4242;
        auto rm = [&]() { s3 = s3 * 1664525u + 1013904223u; return s3 >> 8; };
        const auto& codes = enc_codes();
        int tests = 0, bad = 0, added = 0;
        for (int t = 0; t < 300; t++) {
            int W = 1 + rm() % 20, H = 2 + rm() % 12, P = 2 + rm() % 60;
            std::vector<std::string> rows(H);
            for (auto& r : rows) {
                for (int x = 0; x < W; x++) r += (rm() % 5 == 0) ? std::string("0") : codes[rm() % P];
            }
            std::vector<std::string> keep = rows;
            int n = add_clearance_cells(rows, P);
            added += n;
            bool ok = n <= H - 1;
            int prevLast = 0;
            for (int y = 0; y < H; y++) {
                if (rows[y].substr(0, W) != keep[y]) ok = false;                 // l'image n'a pas change
                if ((int)rows[y].size() > W + 1) ok = false;                      // au plus 1 caractere en plus
                if ((int)rows[y].size() == W + 1) {
                    bool inPal = false;
                    for (int k = 0; k < P; k++) if (codes[k][0] == rows[y].back()) inPal = true;
                    if (!inPal) ok = false;                                       // le marker en plus existe dans la palette
                }
                int fnz = 0, lnz = 0;
                for (char c : rows[y]) if (c != '0') { if (!fnz) fnz = c; lnz = c; }
                if (!fnz) continue;
                if (prevLast && prevLast == fnz) ok = false;
                prevLast = lnz;
            }
            tests++;
            if (!ok) bad++;
        }
        printf("cases en plus au hasard : %d essais, %d erreurs, %d cases ajoutees\n", tests, bad, added);
        // le texte compresse d'un texte avec des lignes de largeurs differentes se relit a l'identique
        std::vector<std::string> mixed = {"11221", "22112", "0110", "1002", "000"};
        auto lines = rle_lines(mixed, false);
        std::vector<std::string> back;
        printf("lignes de largeurs differentes, compresse relu a l'identique : %s\n", (rle_decode_lines(lines, 0, back) && back == mixed) ? "oui" : "NON");
    }
    // verification des lignes : total des {Nombre} = largeur ; une ligne trop courte est completee par son dernier morceau
    {
        const char* user = ":5.20:5.1:D.1:5.10:D.8:5.6:D.4:5.4:V.1:5.1:V.3:5.1:D.2:5.2:c.1:V.1:5.1:A.1:V.2:q.11:b.1:q.1:c.1:9.1:v.1:N.1:h.10:N.1:G.1:Z.1:S.1:P.4:S.1:D.1:S.1:b.1:P.2:M.1:U.2:F.1:j.1:E.1:I.3:E.1:F.1:A.1:M.1:t.1:i.1:m.2:";
        bool c1 = line_cells(user) == 128;
        bool c2 = line_cells("00AB") == 4 && line_cells(":A.3") == -1 && line_cells("") == 0;
        std::vector<std::string> rows = {"1122", "12", "", "0", "11223"};
        int f = fill_short_rows(rows, 4);
        bool c3 = f == 3 && rows[0] == "1122" && rows[1] == "1222" && rows[2] == "0000" && rows[3] == "0000" && rows[4] == "11223";
        bool c4 = rle_row(rows[1]) == ":1.1:2.3:";   // le dernier morceau :2.1: est devenu :2.3:
        uint32_t s5 = 31;
        auto rf = [&]() { s5 = s5 * 1664525u + 1013904223u; return s5 >> 8; };
        int badF = 0;
        for (int t = 0; t < 300; t++) {
            int target = 1 + rf() % 140;
            std::vector<std::string> rr(1 + rf() % 10), keep;
            for (auto& r : rr) { int w = rf() % (target + 5); for (int x = 0; x < w; x++) r += (char)('0' + rf() % 4); }
            keep = rr;
            fill_short_rows(rr, target);
            for (size_t i = 0; i < rr.size(); i++) {
                if (rr[i].substr(0, keep[i].size()) != keep[i]) badF++;                                   // le debut ne change jamais
                if ((int)keep[i].size() < target && line_cells(rle_row(rr[i], 20)) != target) badF++;     // la ligne fait bien la largeur
                if ((int)keep[i].size() >= target && rr[i] != keep[i]) badF++;                            // une ligne assez longue ne change pas
            }
        }
        printf("verif des lignes : ta ligne = 128 %s ; comptage %s ; completer %s ; dernier morceau rallonge %s ; au hasard : %d erreurs sur 300\n",
               c1 ? "ok" : "NON", c2 ? "ok" : "NON", c3 ? "ok" : "NON", c4 ? "ok" : "NON", badF);
    }
    // lignes trop longues pour le jeu (environ 300 caracteres lus par ligne) : on les raccourcit sans changer le nombre de cases
    {
        bool calc = true;   // le calcul de la longueur colle a rle_row
        for (int v : {0, 1, 5, 61, 62, 120}) for (int n : {1, 9, 10, 25, 99, 100, 256}) for (int m : {0, 20}) {
            if (v > ENC_MAX_COLORS) continue;
            std::string row(n, v ? enc_sym(v - 1) : '0');
            if ((int)rle_row(row, m).size() != 1 + rle_run_chars(v, n, m)) calc = false;
        }
        EncodeResult big;   // une "photo" pleine de bruit : des lignes de 500+ caracteres une fois compressees
        big.W = 256; big.H = 60;
        uint32_t s7 = 555;
        auto rz = [&]() { s7 = s7 * 1664525u + 1013904223u; return s7 >> 8; };
        for (int c = 0; c < ENC_MAX_COLORS; c++) big.pal.push_back({(uint8_t)rz(), (uint8_t)rz(), (uint8_t)rz()});
        big.counts.assign(ENC_MAX_COLORS, 0);
        big.grid.resize((size_t)big.W * big.H);
        for (auto& v : big.grid) { v = (uint8_t)(1 + (rz() % 3 ? (rz() % ENC_MAX_COLORS) : 0)); big.counts[v - 1]++; }
        rows_from_grid(big);
        size_t before = 0;
        for (auto& r : big.rows) before = std::max(before, rle_row(r, 20).size());
        std::vector<std::string> keepRows = big.rows;
        long sumBefore = 0;
        for (int c : big.counts) sumBefore += c;
        int rowsCh = 0;
        int px = fit_rows_to_limit(big, 280, 20, &rowsCh);
        size_t after = 0;
        bool ends = true, width = true;
        for (int y = 0; y < big.H; y++) {
            after = std::max(after, rle_row(big.rows[y], 20).size());
            if ((int)big.rows[y].size() != 256) width = false;
            if (big.rows[y].front() != keepRows[y].front() || big.rows[y].back() != keepRows[y].back()) ends = false;   // debut et fin de ligne gardes
        }
        long sumAfter = 0;
        for (int c : big.counts) sumAfter += c;
        std::vector<std::string> again = big.rows;
        rows_from_grid(big);
        printf("lignes trop longues : calcul %s ; degrade 256 : ligne max %zu -> %zu car. (max 280), %d lignes raccourcies, %d px changes ; 256 cases %s ; debut/fin gardes %s ; compteurs %s ; grille %s\n",
               calc ? "ok" : "NON", before, after, rowsCh, px, width ? "ok" : "NON", ends ? "ok" : "NON", sumBefore == sumAfter ? "ok" : "NON", again == big.rows ? "ok" : "NON");
        // les 0 ne changent jamais
        EncodeResult z;
        z.W = 7; z.H = 1;
        z.grid = {1, 0, 2, 0, 3, 0, 4};
        z.pal = {{0, 0, 0}, {10, 10, 10}, {20, 20, 20}, {30, 30, 30}};
        z.counts = {1, 1, 1, 1};
        rows_from_grid(z);
        int pz = fit_rows_to_limit(z, 5, 0);
        printf("lignes trop longues, pixels separes par des 0 : %s\n", pz == 0 && z.rows[0] == "1020304" ? "ok (rien change)" : "NON");
    }
    // les markers : 61 (1-9 A-Z a-z) ; version test : 120 (puis 10 a 68 apres le z)
    {
        const auto& cd = enc_codes();
        printf("markers : %zu (max %d), le 61e = %s, le dernier = %s\n", cd.size(), ENC_MAX_COLORS, cd[60].c_str(), cd.back().c_str());
        bool namesOk = true;   // chaque nom -> son caractere en memoire -> le meme nom
        for (int i = 0; i < (int)cd.size(); i++) if (enc_name(enc_sym(i)) != cd[(size_t)i] || enc_sym_of(cd[(size_t)i]) != enc_sym(i)) namesOk = false;
        printf("noms des markers aller-retour : %s\n", namesOk ? "ok" : "NON");
#ifdef CV2_TEST
        bool tbl = cd.size() == 120 && cd[61] == "10" && cd[119] == "68" && cd[60] == "z";
        std::string row = {enc_sym(61), enc_sym(61), '0', enc_sym(119), 'A'};   // 10 10 0 68 A
        std::string enc = rle_row(row), back;
        bool r1 = enc == ":10.2:0.1:68.1:A.1:" && rle_decode_row(enc, back) && back == row && line_cells(enc) == 5;
        bool r2 = enc_text_row(row) == "1010068A";                      // en texte normal : illisible, d'ou la compression obligatoire
        auto kept = rle_lines({row, "AAB"}, true);
        bool r3 = kept[0][0] == ':' && kept[1] == "AAB";                // une ligne avec un marker a 2 chiffres n'est jamais gardee normale
        std::string b2;
        bool r4 = !rle_decode_row(":69.1:", b2) && !rle_decode_row(":100.1:", b2) && rle_decode_row(":10.1:", b2) && b2.size() == 1;
        printf("table 120 : %s ; compresse %s (%s) ; texte normal %s ; jamais normale %s ; noms inconnus refuses %s\n", tbl ? "ok" : "NON", r1 ? "ok" : "NON",
               enc.c_str(), r2 ? "ok" : "NON", r3 ? "ok" : "NON", r4 ? "ok" : "NON");
        // au hasard avec les 120 markers : on retrouve toujours le meme dessin, chaque ligne fait sa largeur
        uint32_t s6 = 2024;
        auto rw = [&]() { s6 = s6 * 1664525u + 1013904223u; return s6 >> 8; };
        int badW = 0;
        for (int t = 0; t < 500; t++) {
            int W = 1 + rw() % 140;
            std::string rr;
            for (int x = 0; x < W; x++) rr += (rw() % 6 == 0) ? '0' : enc_sym((int)(rw() % 120));
            std::string e = rle_row(rr, 1 + rw() % 25), bk;
            if (!rle_decode_row(e, bk) || bk != rr || line_cells(e) != W) badW++;
        }
        printf("120 markers au hasard : %d erreurs sur 500\n", badW);
        // une vraie image avec 120 couleurs
        EncodeResult big = encode_image(g, 128, 128, 120, false, false, false);
        int wide = 0;
        for (auto& r : big.rows) if (enc_has_wide(r)) wide++;
        auto bl = rle_lines(big.rows, false, 20);
        std::vector<std::string> bb;
        int badL = 0;
        for (auto& l : bl) if (line_cells(l) != 128) badL++;
        printf("degrade 120 couleurs : %zu utilisees, %d lignes avec un marker a 2 chiffres, relu a l'identique %s, lignes pas a 128 : %d\n", big.pal.size(), wide,
               rle_decode_lines(bl, 128, bb) && bb == big.rows ? "oui" : "NON", badL);
#endif
    }
    for (bool on : {true, false}) {
        EncodeResult e = encode_image(bgimg, 100, 100, 10, false, false, on);
        printf("fond %s : trouve=%d #%02X%02X%02X, %zu couleurs, coin = '%c', pixels pleins %d\n", on ? "vide" : "garde", (int)e.hasBg,
               e.bg[0], e.bg[1], e.bg[2], e.pal.size(), e.rows[0][0], e.filled);
    }
    {   // Deux bandes noires et des lettres noires sur fond blanc, comme sur le print des chats.
        Img banner;
        banner.w = 32;
        banner.h = 12;
        banner.px.assign(banner.w * banner.h * 4, 255);
        for (int y = 0; y < banner.h; ++y) {
            for (int x = 0; x < banner.w; ++x) {
                bool band = y < 2 || y >= 10;
                bool letter = y >= 3 && y <= 8 && (x == 7 || x == 20 || (y == 5 && x > 7 && x < 20));
                if (band || letter) {
                    auto pixel = banner.px.begin() + (y * banner.w + x) * 4;
                    std::fill_n(pixel, 3, band && y == 1 ? 8 : 0);
                }
            }
        }
        for (bool exact : {false, true}) {
            auto result = encode_image(banner, banner.w, banner.h, 8, false, exact, true);
            if (!result.hasBg || result.filled != 8 * banner.w) return 1;
            for (int y = 0; y < banner.h; ++y) {
                int marked;
                std::string decoded;
                auto line = rle_row(result.rows[y], 1000, &marked);
                if (!skip_decode_row(line, banner.w, decoded)) return 1;
                for (int x = 0; x < banner.w; ++x) {
                    if (y < 2 || y >= 10) {
                        if (decoded[x] != '0') return 1;
                    } else {
                        int index = enc_index_of(decoded[x]);
                        if (index < 0 || result.pal[index][0] != banner.px[(y * banner.w + x) * 4]) return 1;
                    }
                }
            }
        }
        printf("Fond vide et lettres de meme couleur : ok\n");
    }
    {   // Petites lettres antialiasees : la reduction doit garder la silhouette, les vides et les deux bouts.
        Img text;
        text.w = 256;
        text.h = 1;
        const uint8_t stroke[] = {255, 252, 216, 145, 95, 21, 0, 0, 2, 17, 74, 120, 166, 207, 240, 255};
        for (int x = 0; x < text.w; ++x) {
            uint8_t v = stroke[x % 16];
            text.px.insert(text.px.end(), {v, v, v, (uint8_t)(x == 127 ? 0 : 255)});
        }
        auto r = encode_image(text, text.w, 1, 16, false, true, false);
        auto before = r.grid;
        int marked = 0;
        if (rle_row(r.rows[0], 1000, &marked).size() <= 280) return 1;
        fit_rows_smart(r, 280, 1000, nullptr, 4, true);
        auto line = rle_row(r.rows[0], 1000, &marked);
        std::string decoded;
        if (line.size() > 280 || !skip_decode_row(line, text.w, decoded) || decoded != r.rows[0]) return 1;
        for (int x = 0; x < text.w; ++x) {
            if ((x == 0 || x >= text.w - 4 || !before[x]) && r.grid[x] != before[x]) return 1;
            if (before[x] && (!r.grid[x] || (r.pal[r.grid[x] - 1][0] < 128) != (text.px[x * 4] < 128))) return 1;
        }
        printf("Contours du texte et limite de 280 caracteres : ok\n");
    }
    {   // Une petite zone coloree a sa place en Max Coverage, meme a cote d'un grand degrade.
        Img strip;
        strip.w = 256;
        strip.h = 1;
        for (int i = 0; i < strip.w; ++i) {
            uint8_t v = (uint8_t)i;
            strip.px.insert(strip.px.end(), {v, v, v, 255});
        }
        auto linear = encode_image(strip, 256, 1, 32, false, false, false, 12, false, PM_LINEAR);
        if (linear.pal.size() != 32) return 1;
        strip.px[0] = 255;
        auto median = encode_image(strip, 256, 1, 4, false, false, false, 12, false, PM_MEDIANCUT);
        auto coverage = encode_image(strip, 256, 1, 4, false, false, false, 12, false, PM_MAXCOV);
        if (coverage.pal == median.pal || coverage.pal[coverage.grid[0] - 1] != RGB{255, 0, 0}) return 1;
        // Un seul pixel rouge entre deux positions de l'echantillonnage habituel sur une grande image.
        Img large;
        large.w = large.h = 512;
        large.px.assign(512 * 512 * 4, 255);
        large.px[5] = large.px[6] = 0;
        auto accents = pick_palette(large, 2, false, 12, true);
        if (std::find(accents.begin(), accents.end(), RGB{255, 0, 0}) == accents.end()) return 1;
        printf("Palettes uniforme, Median Cut et Max Coverage : ok\n");
    }
    {   // le printer refait dans l'appli : il relit le texte (compresse) et retrouve chaque case
        uint32_t s7 = 77;
        auto rp = [&]() { s7 = s7 * 1664525u + 1013904223u; return s7 >> 8; };
        std::vector<std::string> rows;
        for (int y = 0; y < 60; y++) {
            std::string r;
            for (int x = 0; x < 128;) {
                int len = 1 + rp() % 9;
                char c = (rp() % 5 == 0) ? '0' : enc_sym((int)(rp() % ENC_MAX_COLORS));
                for (int k = 0; k < len && x < 128; k++, x++) r += c;
            }
            rows.push_back(r);
        }
        auto lines = rle_lines(rows, false, 20);
        PrinterRead pr = printer_read(join_rows(lines), 0);
        int diff = 0;
        for (int y = 0; y < 60; y++)
            for (int x = 0; x < 128; x++) diff += pr.cell[(size_t)y * pr.W + x] != enc_index_of(rows[(size_t)y][(size_t)x]);
        printf("printer relit le texte compresse : %dx%d, %d cases differentes, %d morceaux illisibles, stop=%d\n", pr.W, pr.H, diff, pr.badPieces, (int)pr.stop);
        // une ligne de plus de 300 caracteres : la fin n'est pas lue, le dernier morceau coupe est illisible
        std::string longLine;
        for (int i = 0; i < 80; i++) longLine += ":A.1:B.1";
        longLine += ":";
        PrinterRead cut = printer_read(longLine + "\n./stop\n", 300);
        printf("ligne de %zu car. lue a 300 : coupees=%d, cases lues=%d (attendu 74), illisibles=%d\n", longLine.size(), cut.cutLines, cut.W, cut.badPieces);
        PrinterRead odd = printer_read(":A.3:%.2:B.x:C.2:\nA0B\n./stop\n", 300);
        printf("morceaux faux : illisibles=%d (attendu 2), largeur=%d (attendu 5), case 1,1 = %d (attendu -1)\n", odd.badPieces, odd.W, odd.cell[(size_t)odd.W + 1]);
    }
    // nouvelle facon de raccourcir les lignes (fit_rows_smart) : memes regles que l'ancienne, mais moins d'erreur
    {
        Img im;   // une "photo" : degrade + grain + des trous transparents (cases vides)
        im.w = 512; im.h = 200;
        im.px.resize((size_t)im.w * im.h * 4);
        uint32_t s9 = 99;
        auto grain = [&]() { s9 = s9 * 1664525u + 1013904223u; return (int)((s9 >> 8) % 41) - 20; };
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) {
                uint8_t* p = &im.px[((size_t)y * im.w + x) * 4];
                p[0] = (uint8_t)std::clamp(x / 2 + grain(), 0, 255);
                p[1] = (uint8_t)std::clamp(y + 40 + grain(), 0, 255);
                p[2] = (uint8_t)std::clamp(200 - x / 3 + grain(), 0, 255);
                p[3] = ((x / 37 + y / 23) % 7 == 0) ? 0 : 255;
            }
        EncodeResult a = encode_image(im, 512, 0, 120, false, false, false);
        break_row_joins(a);
        EncodeResult b = a, orig = a;
        int maxBefore = 0;
        for (auto& l : rle_lines(a.rows, false, 1000)) maxBefore = std::max(maxBefore, (int)l.size());
        int rowsA = 0, rowsB = 0;
        int pa = fit_rows_to_limit(a, 280, 1000, &rowsA);
        int pb = fit_rows_smart(b, 280, 1000, &rowsB);
        auto lines = rle_lines(b.rows, false, 1000);
        int maxAfter = 0, badWidth = 0;
        for (auto& l : lines) { maxAfter = std::max(maxAfter, (int)l.size()); if (line_cells(l) != b.W) badWidth++; }
        std::vector<std::string> back;
        bool reread = rle_decode_lines(lines, 0, back) && back == b.rows;
        bool zeros = true, ends = true, joins = true;
        int prevLast = -1;
        for (int y = 0; y < b.H; y++) {
            int fnz = -1, lnz = -1;
            for (int x = 0; x < b.W; x++) {
                size_t i = (size_t)y * b.W + x;
                if ((orig.grid[i] == 0) != (b.grid[i] == 0)) zeros = false;   // une case vide reste vide, une pleine reste pleine
                if (b.grid[i]) { if (fnz < 0) fnz = x; lnz = x; }
            }
            if (fnz < 0) continue;
            if (b.grid[(size_t)y * b.W + fnz] != orig.grid[(size_t)y * b.W + fnz] || b.grid[(size_t)y * b.W + lnz] != orig.grid[(size_t)y * b.W + lnz]) ends = false;
            if (prevLast >= 0 && prevLast == b.grid[(size_t)y * b.W + fnz]) joins = false;   // pas le meme marker a la coupure
            prevLast = b.grid[(size_t)y * b.W + lnz];
        }
        long cnt = 0, filled = 0;
        for (int c : b.counts) cnt += c;
        for (auto v : b.grid) filled += v != 0;
        auto err = [&](const EncodeResult& r) {   // erreur moyenne par rapport aux couleurs d'origine
            double se = 0; size_t n = 0;
            for (size_t i = 0; i < r.grid.size(); i++) {
                if (!r.grid[i]) continue;
                for (int c = 0; c < 3; c++) { double d = (double)r.pal[(size_t)r.grid[i] - 1][c] - r.src[i * 3 + c]; se += d * d; }
                n++;
            }
            return n ? std::sqrt(se / (3.0 * n)) : 0.0;
        };
        double ea = err(a), eb = err(b), e0 = err(orig);
        // une ligne qui tient deja ne bouge pas ; sans les couleurs d'origine, on fait exactement comme avant
        EncodeResult small = orig;
        int ps = fit_rows_smart(small, 100000, 1000);
        EncodeResult noSrc = orig, oldWay = orig;
        noSrc.src.clear();
        fit_rows_smart(noSrc, 280, 1000);
        fit_rows_to_limit(oldWay, 280, 1000);
        printf("raccourcir mieux : ligne max %d -> %d car. (max 280), %d lignes, largeur fausse %d, relu %s ; vides %s ; debut/fin %s ; coupures %s ; compteurs %s\n",
               maxBefore, maxAfter, rowsB, badWidth, reread ? "ok" : "NON", zeros ? "ok" : "NON", ends ? "ok" : "NON", joins ? "ok" : "NON", cnt == filled ? "ok" : "NON");
        printf("raccourcir mieux : erreur %.2f (avant raccourci) ; ancienne %.2f (%d px changes) ; nouvelle %.2f (%d px changes) -> %s ; ligne courte %s ; sans couleurs d'origine = ancienne %s\n",
               e0, ea, pa, eb, pb, eb < ea ? "MIEUX" : "PAS MIEUX", ps == 0 ? "ok" : "NON", noSrc.grid == oldWay.grid ? "ok" : "NON");
    }
    {   // Traits fins colores, fond gris, trous transparents et une ligne deja courte.
        Img logo = gradient(320, 8);
        for (int y = 0; y < logo.h; ++y) {
            for (int x = 0; x < logo.w; ++x) {
                uint8_t* p = logo.px.data() + 4 * (y * logo.w + x);
                int d = (x + y) % 12;
                if (!y || d >= 4) p[0] = p[1] = p[2] = 225;
                else {
                    p[0] = (d == 0 || d == 3) ? 148 : 0;
                    p[1] = (uint8_t)(70 + 3 * ((x / 12 + y * 22) % 51));
                    p[2] = 250;
                }
                if (x < 24 || (x >= 146 && x < 166) || x >= 300) p[3] = 0;
            }
        }
        auto base = encode_image(logo, logo.w, logo.h, 120, false, true, false);
        if (base.pal.size() <= 61) return 1;
        auto reference = result_image(base, 1, false, true);
        for (bool enabled : {false, true}) {
            SkipMode mode(enabled, '0', 10);
            auto fitted = base;
            int rows = 0;
            int px = fit_rows_fidelity(fitted, 280, 19, &rows, 3, mode);
            if (!px || rows != logo.h - 1 || fitted.rows[0] != base.rows[0]) return 1;
            if (result_image(fitted, 1, false, true).px != reference.px) return 1;
            std::vector<int> counts(base.pal.size());
            int changed = 0;
            for (int y = 0; y < logo.h; ++y) {
                int marked = 0;
                auto code = rle_row(fitted.rows[y], 19, enabled ? &marked : nullptr, mode);
                std::string back;
                if (code.size() > 280 || has_skip(code) != enabled ||
                    !skip_decode_row(code, logo.w, back, mode) || back != fitted.rows[y]) return 1;
                for (int x = 0; x < logo.w; ++x) {
                    int i = y * logo.w + x;
                    auto v = fitted.grid[i];
                    if ((v == 0) != (base.grid[i] == 0) || back[x] != (v ? enc_sym(v - 1) : '0')) return 1;
                    if ((x == 24 || x >= 297) && v != base.grid[i]) return 1;
                    if (v) ++counts[v - 1];
                    changed += v != base.grid[i];
                }
            }
            if (changed != px || counts != fitted.counts) return 1;
            auto again = fitted;
            if (fit_rows_fidelity(again, 280, 19, nullptr, 3, mode) || again.grid != fitted.grid) return 1;
            auto classic = base;
            fit_rows_smart(classic, 280, 19, nullptr, 3, mode);
            auto error = [&](const EncodeResult& r) {
                int sum = 0;
                for (size_t i = 0; i < r.grid.size(); ++i) if (r.grid[i])
                    for (int c = 0; c < 3; ++c)
                        sum += std::abs(r.pal[r.grid[i] - 1][c] - r.src[3 * i + c]);
                return sum;
            };
            printf("Erreur absolue du logo, Skip %d : %d -> %d\n", enabled, error(classic), error(fitted));
            if (error(fitted) >= error(classic)) return 1;
        }
        printf("Haute fidelite, Skip, transparence, marqueurs doubles et apercu source OK\n");
    }
    {   // Le conseil tient compte de la decoupe reelle et ignore les couleurs non autorisees.
        auto advice = recommend_skip({std::string(990, '0'), std::string(10, '0'), std::string(2048, '2')}, 0);
        if (advice.minimum != 990 || advice.cells != 990) return 1;
        auto split = recommend_skip({std::string(1024, '0')}, 1000);
        if (split.minimum != 24 || split.cells != 1024) return 1;
        if (recommend_skip({"000000000AAAAAA000000000"}, 0).minimum ||
            recommend_skip({std::string(512, '1')}, 0).cells ||
            recommend_skip({std::string(512, '0')}, 9).minimum) return 1;
        std::string eyes = std::string(61, '1') + std::string(72, '2') + std::string(231, '1');
        auto bg = recommend_skip({eyes}, 1000, '1');
        if (bg.minimum != 61 || bg.cells != 292) return 1;
        SkipMode mode(true, '1', bg.minimum);
        int marked = 0;
        std::string code = rle_row(eyes, 1000, &marked, mode), restored;
        if (code != ":1.61.h:2.72.:1.231.h:" || marked != bg.cells ||
            !skip_decode_row(code, (int)eyes.size(), restored, mode) || restored != eyes) return 1;
        printf("Skip auto et protection des couleurs : ok\n");
    }
    {   // Skip par morceau, y compris les corrections de retour a la ligne.
        auto check = [](const std::string& row, int limit, const std::string& expected, int cells) {
            int marked = 0;
            auto line = rle_row(row, limit, &marked);
            std::string back;
            auto pr = printer_read(join_rows({line}), PRINTER_READ_CHARS, true);
            if (line != expected || marked != cells || has_skip(line) != (cells > 0) ||
                !skip_decode_row(line, (int)row.size(), back) || back != row ||
                pr.W != (int)row.size() || pr.H != 1 || pr.badPieces || !pr.stop) return false;
            for (size_t i = 0; i < row.size(); ++i)
                if (pr.cell[i] != enc_index_of(row[i])) return false;
            return true;
        };
        bool ok = check("000000000", 0, ":0.9.:", 0)
               && check("A0000000000B", 0, ":A.1.:0.10.h:B.1.:", 10)
               && check(std::string(25, '0'), 10, ":0.10.h:0.10.h:0.5.:", 20)
               && check(std::string(25, 'h'), 10, ":h.10.:h.10.:h.5.:", 0)
               && check(std::string(10, enc_sym(61)), 0, ":10.10.:", 0)
               && check(std::string(512, '1'), 1000, ":1.512.:", 0)
               && check(std::string(507, '1') + "jjjjj", 1000, ":1.507.:j.5.:", 0)
               && check(std::string(72, '2') + std::string(231, '0') + std::string(72, '2'),
                        1000, ":2.72.:0.231.h:2.72.:", 231);
        std::vector<std::string> rows(2, std::string(512, '1'));
        add_clearance_cells(rows, 2, 5);
        ok = ok && check(rows[0], 1000, ":1.512.:2.5.:", 0);
        auto unsafe = printer_read(join_rows({":2.72.h:"}), PRINTER_READ_CHARS, true);
        ok = ok && unsafe.badPieces == 1;
        SkipMode custom(true, '1', 5);
        int hits = 0;
        std::string sample = "00001111122222000000", restored;
        auto tagged = rle_row(sample, 0, &hits, custom);
        ok = ok && tagged == ":0.4.:1.5.h:2.5.:0.6.h:" && hits == 11 &&
             skip_decode_row(tagged, 20, restored, custom) && restored == sample &&
             !printer_read(join_rows({tagged}), 512, custom).badPieces &&
             rle_row("0000000000", 0, &hits, SkipMode(true, '0', 11)) == ":0.10.:" &&
             rle_row("0000000000", 4, &hits, custom) == ":0.4.:0.4.:0.2.:" &&
             rle_row("0", 0, &hits, SkipMode(true, '0', 1)) == ":0.1.h:";
        SkipMode bg(true, '1');
        int marked = 0;
        std::string eye = std::string(61, '1') + std::string(72, '2');
        auto code = rle_row(eye, 1000, &marked, bg);
        std::string decoded;
        ok = ok && code == ":1.61.h:2.72.:" && marked == 61 &&
             skip_decode_row(code, 133, decoded, bg) && decoded == eye &&
             code.size() == 1 + rle_run_chars(1, 61, 1000, bg) + rle_run_chars(2, 72, 1000, bg);
        printf("Skip 10+ : %s\n", ok ? "ok" : "NON");
        if (!ok) return 1;
    }
    {   // Ligne 171 : le texte coupe a 512 se termine par "l.1", sans le deuxieme point.
        std::string line = ":";
        for (int i = 0; i < 96; ++i) line += "A.1.:";
        line += "10.1.:o.1.:25.1.:0.4.:21.1.:l.1.:3.1.:";
        auto cut = printer_read(join_rows({line}), print_line_limit(512), true);
        std::string decoded;
        bool ok = print_line_limit(0) == 512 && print_line_limit(1000) == 512 && print_line_limit(280) == 280
               && print_line_limit(1024) == 512 && print_line_limit(2048) == 512 && print_line_limit(0) == 512
               && line.substr(509, 5) == "l.1.:" && cut.cutLines == 1 && cut.badPieces == 1
               && !skip_decode_row(":l.1:", 1, decoded) && !skip_decode_row(":l.1", 1, decoded)
               && !skip_decode_row(":l.1.h:", 1, decoded) && !skip_decode_row(":h.10.h:", 10, decoded)
               && skip_decode_row(":l.1.:h.10.:", 11, decoded);
        std::vector<std::string> broken = {":l.1:"};
        ok = ok && verify_and_fix_rle_rows(broken, {"l"}, 1000, true) == 1 && broken[0] == ":l.1.:";
        // Une ligne de 512 caracteres exactement doit conserver son dernier separateur.
        std::string exact = ":10.1.:";
        for (int i = 0; i < 101; ++i) exact += "A.1.:";
        auto full = printer_read(join_rows({exact}), print_line_limit(512), true);
        ok = ok && exact.size() == 512 && !full.cutLines && !full.badPieces && full.W == 102 && full.stop;
        ok = ok && join_rows({"1"}) == "1\n./stop";   // pas de saut de ligne apres ./stop (sinon ligne vide en trop dans le jeu)
        printf("Limite Luna et morceaux Skip incomplets : %s\n", ok ? "ok" : "NON");
        if (!ok) return 1;
    }
    {
        // La data table du jeu coupe a 512 caracteres : une ligne plus longue est toujours vue comme coupee.
        std::string plain(512, '0');
        plain[200] = 'a';
        plain.back() = 'z';
        auto read = printer_read(join_rows({plain, plain}), print_line_limit(1024));
        if (read.W != 512 || read.H != 2 || !read.stop || read.cutLines || read.badPieces ||
            read.cell[200] != enc_index_of('a') || read.cell.back() != enc_index_of('z')) return 1;
        if (printer_read(join_rows({plain + "1"}), print_line_limit(1024)).cutLines != 1) return 1;
        // 1 + 100 * 5 + 9 = 510 (sous 512). Le h et le dernier separateur doivent rester intacts.
        std::string data = ":";
        for (int i = 0; i < 100; ++i) data += "1.1.:";
        data += "0.1000.h:";
        auto skip = printer_read(join_rows({data}), print_line_limit(512), true);
        if (data.size() != 510 || skip.W != 1100 || skip.badPieces || skip.cutLines ||
            !skip.stop || skip.cell[99] != 0 || skip.cell[100] != -1 || skip.cell.back() != -1) return 1;
        printf("Lecture limitee a 512 caracteres et Skip complet OK\n");
    }
    {   // preset des clics : exact en 1920x1080, mis a la taille du jeu ailleurs, 16:9 seulement
        const auto p = preset_steps(), q = preset_steps({1920, -200, 1920 + 1280, 520}), b = preset_steps({-2560, 0, 0, 1440}), k = preset_steps({0, 0, 3840, 2160});
        auto at = [](const Step& s, int x, int y) { return s.type == ST_CLICK && s.hasPos && s.x == x && s.y == y; };
        bool ok = p.size() == 9 && q.size() == 9 && at(p[0], 960, 534) && at(p[1], 286, 362) && at(p[2], 1368, 858) && at(p[3], 1352, 670)
               && p[4].key == "Ctrl+A" && p[5].type == ST_TYPE && p[5].fmt == "hex" && at(p[6], 1366, 768) && p[7].key == "Échap"
               && at(p[8], 887, 531) && p[8].right && !p[0].right;
        ok = ok && at(q[0], 1920 + 640, 156) && at(q[2], 1920 + 912, 372);
        ok = ok && b.size() == 18 && at(b[0], -1280, 720) && at(b[4], -2560 + 1874, 1191) && at(b[8], -2560 + 1788, 908) && b[8].dbl
                && b[1].wait == 0.5f && b[10].type == ST_TYPE && b[14].key == "F" && b[16].right && at(k[0], 1920, 1080) && at(k[6], 2700, 1356);
        for (auto* steps : {&p, &b}) for (auto& s : *steps) { std::vector<WORD> v; std::string err; if (s.type == ST_KEY) ok = ok && parse_combo(s.key, v, err); }
        ok = ok && preset_fits({0, 0, 1920, 1080}) && preset_fits({-2560, 0, 0, 1440}) && preset_fits({0, 0, 1366, 768})
                && !preset_fits({0, 0, 1920, 1200}) && !preset_fits({0, 0, 3440, 1440}) && !preset_fits({0, 0, 1920, 1017}) && !preset_fits({0, 0, 0, 0});
        printf("Presets des clics 1920x1080 et 2560x1440 : %s\n", ok ? "ok" : "NON");
        if (!ok) return 1;
    }
    {   // cle de licence : relue telle quelle, jamais en clair dans le fichier, et rien si le fichier est abime
        const std::string key = "test?key-É123";
        const std::string saved = secret_lock(key);
        bool ok = saved.size() > 40 && saved.find_first_not_of("0123456789abcdef") == std::string::npos && secret_open(saved) == key;
        ok = ok && secret_lock("").empty() && secret_open("").empty() && secret_open("abc").empty() && secret_open(saved.substr(0, saved.size() - 8)).empty();
        printf("Cle de licence chiffree : %s\n", ok ? "ok" : "NON");
        if (!ok) return 1;
    }
    {   // touche stop : son nom se relit dans la config, et jamais une touche que l'appli envoie elle-meme
        bool ok = g_stopKey == VK_F9 && stop_key_ok(VK_F9, preset_steps()) && stop_key_ok(VK_END, preset_steps()) && stop_key_ok('P', {});
        for (int vk = 1; vk < 255; vk++) for (bool en : {false, true}) { auto n = vk_name(vk, en); ok = ok && (n.empty() || vk_of(n) == vk); }
        for (int vk : {-1, 0, (int)VK_F6, (int)VK_F7, (int)VK_F8, (int)'V', (int)VK_CONTROL, (int)VK_LWIN}) ok = ok && !stop_key_ok(vk, {});
        ok = ok && !stop_key_ok('A', preset_steps()) && !stop_key_ok(VK_ESCAPE, preset_steps()) && !stop_key_ok('F', preset_steps({0, 0, 2560, 1440}));
        std::vector<WORD> v; std::string err;
        ok = ok && !parse_combo("F9", v, err) && parse_combo("F10", v, err);
        g_stopKey = VK_F10;
        ok = ok && parse_combo("F9", v, err) && !parse_combo("F10", v, err) && err.find("F10") != std::string::npos;
        g_stopKey = VK_F9;
        printf("Touche stop modifiable : %s\n", ok ? "ok" : "NON");
        if (!ok) return 1;
    }
    {   // format de Encoder.py a l'horizontale : ligne par ligne, suites qui passent a la ligne du dessin, 512 caracteres max
        bool ok = sym_name(0) == "①" && sym_name(19) == "⑳" && sym_name(20) == "⑴" && sym_name(60) == "⒜" && sym_name(99) == "Ⓝ";
        // 3 x 2 :  1 1 2 / 2 2 3
        ok = ok && sym_lines({1, 1, 2, 2, 2, 3}, 512) == std::vector<std::string>{"①1:②2:③0:"};
        ok = ok && sym_lines({1, 1, 2, 2, 2, 3}, 6) == std::vector<std::string>{"①1:②2:", "③0:"};   // un morceau n'est jamais coupe
        ok = ok && sym_lines(std::vector<uint8_t>{1, 2, 1, 2}, INT_MAX) == std::vector<std::string>{"①0:②0:①0:②0:"};   // aucune limite : une seule ligne
        const std::vector<uint8_t> flat{1, 1, 2, 2, 2, 3};   // printer d'Ooflord : le meme dessin, colonne par colonne
        ok = ok && sym_lines(turned(flat, 3, 2), 512) == std::vector<std::string>{"①0:②0:①0:②1:③0:"} && turned(turned(flat, 3, 2), 2, 3) == flat;
        ok = ok && join_part({"a", "b", "c"}, 1, 140) == "b\nc\n\n" && join_part({"a", "b", "c"}, 0, 2) == "a\nb\n\n";
        std::vector<uint8_t> grid(300 * 200);
        for (size_t i = 0; i < grid.size(); i++) grid[i] = (uint8_t)(i < 1500 ? 7 : i * i % 100 + 1);
        const auto lines = sym_lines(grid, 512);
        size_t longest = 0;
        for (auto& l : lines) longest = std::max(longest, (size_t)text_chars(l));
        auto read = sym_read(join_part(lines, 0, lines.size()), 300, 512);
        ok = ok && longest <= 512 && longest > 500 && read.W == 300 && read.H == 200 && !read.badPieces && !read.cutLines;
        for (size_t i = 0; ok && i < grid.size(); i++) ok = read.cell[i] == grid[i] - 1;
        for (const char* bad : {"①1", "①:", "①x:", "a1:", "①1:②", "①2:"}) ok = ok && sym_read(bad, 2, 512).badPieces > 0;
        Img im;
        im.w = 2; im.h = 1;
        im.px = {10, 20, 30, 0, 10, 20, 30, 255};
        ok = ok && flatten_on_white(im).px == std::vector<uint8_t>{255, 255, 255, 255, 10, 20, 30, 255};
        printf("Format Encoder.py horizontal : %s\n", ok ? "ok" : "NON");
        if (!ok) return 1;
    }
    {   // couleurs auto : un pixel art bruite (6 vraies couleurs + bruit + bords flous) prend environ 6 markers, pas 120
        Img im;
        im.w = im.h = 96;
        im.px.assign((size_t)96 * 96 * 4, 255);
        const int cols[6][3] = {{252, 123, 83}, {210, 93, 58}, {34, 29, 35}, {251, 246, 242}, {229, 216, 210}, {250, 200, 60}};
        unsigned seed = 12345;
        auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) % 7) - 3; };
        for (int y = 0; y < 96; y++)
            for (int x = 0; x < 96; x++) {
                const int* c = cols[((x / 16) + (y / 16) * 2) % 6];
                uint8_t* q = &im.px[((size_t)y * 96 + x) * 4];
                for (int k = 0; k < 3; k++) q[k] = (uint8_t)std::clamp(c[k] + rnd(), 0, 255);
            }
        EncodeResult a = encode_image(im, 40, 0, 120, false, true, false, 10.f);   // 40 : des cases a cheval sur deux blocs (bords flous)
        EncodeResult b = encode_image(im, 40, 0, 120, false, true, false, 0.f);
        EncodeResult c = encode_image(im, 40, 0, 4, false, true, false, 10.f);
        // une "photo" (degrade avec beaucoup de couleurs) : auto ne change RIEN
        Img ph;
        ph.w = ph.h = 128;
        ph.px.assign((size_t)128 * 128 * 4, 255);
        for (int y = 0; y < 128; y++)
            for (int x = 0; x < 128; x++) {
                uint8_t* q = &ph.px[((size_t)y * 128 + x) * 4];
                q[0] = (uint8_t)(x * 2); q[1] = (uint8_t)(y * 2); q[2] = (uint8_t)((x + y) % 256);
            }
        EncodeResult pa = encode_image(ph, 128, 0, 120, false, true, false, 10.f);
        EncodeResult pb = encode_image(ph, 128, 0, 120, false, true, false, 0.f);
        bool photoSame = !pa.fewColors && pa.grid == pb.grid && pa.pal == pb.pal;
        printf("couleurs auto : %d couleurs (sans auto : %d) %s ; max 4 -> %d ; photo inchangee %s (%d couleurs)\n", (int)a.pal.size(), (int)b.pal.size(),
               a.fewColors && a.pal.size() <= 8 ? "ok" : "NON", (int)c.pal.size(), photoSame ? "ok" : "NON", (int)pa.pal.size());
    }
    return 0;
}
