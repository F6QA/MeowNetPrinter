// Petit test de l'encodeur : combien de couleurs sont vraiment utilisees ?
// Compile avec :  cl /nologo /std:c++20 /O2 /utf-8 /EHsc /I..\src encoder_test.cpp
#include "encoder.h"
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
    {   // le texte copie (comme le bouton « Copier le texte ») : ce que le printer lit doit etre le dessin, sans erreur
        int fails = 0;
        for (int K : {16, 61, 120}) for (int compressed : {0, 1}) {
            if (!compressed && K > 61) continue;   // markers a 2 chiffres : toujours compresse
            EncodeResult r = encode_image(g, 256, 0, K, false, false, false);
            pad_to_canvas(r, 256, 256);
            fit_rows_to_limit(r, 280, 20);
            std::vector<std::string> lines = compressed ? rle_lines(r.rows, false, 20) : r.rows;
            std::string text = join_rows(lines);
            std::string prob = print_text_problem(text, 280);
            PrinterRead pr = printer_read(text, 300);
            int diff = 0;
            for (int y = 0; y < r.H; y++)
                for (int x = 0; x < r.W; x++) diff += pr.cell[(size_t)y * pr.W + x] != (r.grid[(size_t)y * r.W + x] ? r.grid[(size_t)y * r.W + x] - 1 : -1);
            bool ok = prob.empty() && pr.W == r.W && pr.H == r.H && diff == 0 && pr.badPieces == 0 && pr.cutLines == 0 && pr.stop;
            fails += !ok;
            printf("texte copie K=%3d %s : %dx%d, texte %zu car., %s, cases differentes %d\n", K, compressed ? "compresse" : "normal  ", pr.W, pr.H, text.size(), ok ? "ok" : prob.c_str(), diff);
        }
        // le controle refuse ce qui casserait la copie
        bool refuses = !print_text_problem("0A\n./stop", 280).empty() && !print_text_problem("0\xC3\xA9\n./stop\n", 280).empty() && !print_text_problem("0\r\n./stop\n", 280).empty() && !print_text_problem(std::string(300, 'A') + "\n./stop\n", 280).empty();
        printf("controle du texte refuse les fautes : %s ; cas normal : %s\n", refuses ? "oui" : "NON", fails ? "ECHEC" : "ok");
        if (!refuses || fails) return 1;
    }
    return 0;
}
