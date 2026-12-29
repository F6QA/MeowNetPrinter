// Optimisation du dessin dans le budget de caractères de Luna, en une seule impression.
#pragma once
#include "encoder.h"
#include <atomic>
#include <thread>

namespace fidelity {
inline float distance2(const uint8_t* a, const uint8_t* b) {
    int dr = a[0] - b[0], dg = a[1] - b[1], db = a[2] - b[2];
    return (float)(dr * dr + dg * dg + db * db);
}

// Une instance par travailleur. Les pixels source et le masque restent immuables.
struct RowSolver {
    std::vector<float> errors, boundary;
    std::vector<int> start;
    std::vector<uint8_t> marker, trial;

    void improve(const EncodeResult& r, const std::vector<uint8_t>& original,
                 const std::vector<int>& counts, int y, uint8_t* output,
                 int limit, int maxRun, int tailCells, SkipMode skip) {
        const int W = r.W, K = (int)r.pal.size(), offset = y * W;
        const auto* row = original.data() + offset;
        int fixed = 1, total = 1, first = -1, tail = W;
        for (int x = 0; x < W;) {
            int a = x, c = row[x++];
            while (x < W && row[x] == c) ++x;
            int length = rle_run_chars(c, x - a, maxRun, skip);
            total += length;
            if (!c) fixed += length;
            else if (first < 0) first = a;
        }
        if (total <= limit || first < 0 || fixed >= limit) return;
        for (int x = W - 1, n = 0; x >= 0 && n < std::max(1, tailCells); --x)
            if (row[x]) { tail = x; ++n; }
        if (first + 1 >= tail) return;

        errors.resize((size_t)W * K);
        boundary.resize(W);
        start.resize(W);
        marker.resize(W);
        trial.resize(W);
        const bool graphic = !counts.empty() && counts[0] * 12 > r.filled;
        float best = 0;
        int dark = 0, light = 0, painted = 0;
        bool neutral = true;
        for (int x = first; x < W; ++x) {
            if (!row[x]) continue;
            int i = offset + x;
            const uint8_t* p = r.src.data() + 3 * i;
            int lo = std::min({p[0], p[1], p[2]}), hi = std::max({p[0], p[1], p[2]});
            neutral &= hi - lo <= 16;
            dark += hi <= 48;
            light += lo >= 207;
            ++painted;

            // Un contour net est un bon endroit pour changer de marker. Les pixels
            // proches de ceux du dessus/dessous stabilisent les traits verticaux.
            float contrast = 0, continuity = 0;
            boundary[x] = 1;
            auto neighbor = [&](int delta, bool vertical) {
                if (!original[i + delta]) return;
                float d = std::sqrt(distance2(p, p + 3 * delta));
                contrast += std::min(d / 150.f, 1.f);
                if (vertical) continuity += std::max(0.f, 1 - d / 100.f);
                else if (delta == -1) boundary[x] -= 0.38f * std::min(d / 240.f, 0.82f);
            };
            if (x > 0) neighbor(-1, false);
            if (x + 1 < W) neighbor(1, false);
            if (y > 0) neighbor(-W, true);
            if (y + 1 < r.H) neighbor(W, true);

            // Renforcer les aplats fréquents pour ne pas étaler une couleur du
            // bord sur tout le fond. Une photo utilise une erreur plus quadratique.
            int index = row[x] - 1;
            bool flat = index < (int)counts.size() && counts[index] * 12 > r.filled &&
                        distance2(p, r.pal[index].data()) < 144;
            float weight = graphic ? (1 + 0.25f * continuity + 0.16f * contrast) : 1.f;
            if (flat) weight *= 3.5f;
            // Un trait fin peu contrasté entre deux pixels du même aplat peut
            // disparaître en entier lors d'une fusion. Repérer le pic local de
            // contraste, sans renforcer les pixels de lissage le long d'un bord.
            float ridge = 0, contrast2 = 0;
            const auto* base = r.pal.front().data();
            if (graphic && !flat && x > 0 && x + 1 < W && row[x - 1] && row[x + 1]) {
                contrast2 = distance2(p, base);
                float radius = std::sqrt(contrast2);
                float side = std::sqrt(std::max(distance2(p - 3, base), distance2(p + 3, base)));
                if (radius > 25 && side <= radius + 10) {
                    ridge = std::max(0.f, 1.f - 0.009f * side) * std::clamp((200.f - radius) / 100.f, 0.f, 1.f);
                    weight *= 1.f + 1.5f * ridge;
                }
            }
            float* costs = errors.data() + x * K;
            for (int k = 0; k < K; ++k) {
                float d = distance2(p, r.pal[k].data());
                costs[k] = weight * (d + (graphic ? 40.f : 8.f) * std::sqrt(d + 64.f));
                if (ridge > 0 && distance2(base, r.pal[k].data()) < contrast2 * 0.15f)
                    costs[k] *= 1.f + 1.4f * ridge;
                if ((x == first || x >= tail) && k != index) costs[k] = 1.e23f;
            }
        }
        // Conserver le traitement de la silhouette pour les lettres noir sur blanc.
        if (neutral && dark && light && 2 * (dark + light) >= painted) return;
        // Réévaluer aussi les couleurs du tracé classique, sans lui ajouter de
        // caractères. L'ancien mélange arithmétique teint parfois un aplat entier.
        int baseline = 1;
        for (int x = 0; x < W;) {
            int a = x, c = output[x++];
            while (x < W && output[x] == c) ++x;
            int budget = rle_run_chars(c, x - a, maxRun, skip);
            baseline += budget;
            if (!c) continue;
            float loss = 1.e35f;
            int chosen = c;
            for (int k = 0; k < K; ++k) {
                if (rle_run_chars(k + 1, x - a, maxRun, skip) > budget) continue;
                float sum = 0;
                for (int j = a; j < x; ++j) sum += errors[j * K + k];
                if (sum < loss || (sum == loss && k + 1 == c)) { loss = sum; chosen = k + 1; }
            }
            std::fill(output + a, output + x, (uint8_t)chosen);
            best += loss;
        }
        if (baseline > limit) best = 1.e35f;

        // Programmation dynamique. Pour chaque couleur finale, choisir entre
        // prolonger le trait et démarrer un trait après le meilleur préfixe.
        // Chaque zone opaque est indépendante. Aucune transition ne traverse un 0.
        auto search = [&](float penalty) {
            float cost[ENC_MAX_COLORS];
            int begin[ENC_MAX_COLORS];
            float error = 0;
            int chars = fixed;
            for (int x = 0; x < W;) {
                if (!row[x]) { trial[x++] = 0; continue; }
                int left = x;
                std::fill_n(cost, K, 1.e30f);
                float prev = 0;
                while (x < W && row[x]) {
                    float price = penalty * boundary[x];
                    float narrow = prev + price, wide = narrow + price / (skip ? 5.f : 4.f);
                    float minimum = 1.e32f;
                    int id = 0;
                    const float* pixel = errors.data() + x * K;
                    for (int k = 0; k < K; ++k) {
                        float change = k < 61 ? narrow : wide;
                        if (change < cost[k]) { begin[k] = x; cost[k] = change; }
                        cost[k] += pixel[k];
                        if (cost[k] < minimum) { minimum = cost[k]; id = k; }
                    }
                    prev = minimum;
                    marker[x] = (uint8_t)(id + 1);
                    start[x] = begin[id];
                    ++x;
                }
                // La pénalité est une estimation. Seule la longueur exacte (h,
                // séparateurs, découpes et markers larges compris) valide un essai.
                for (int b = x; b > left;) {
                    int a = start[b - 1], m = marker[b - 1];
                    chars += rle_run_chars(m, b - a, maxRun, skip);
                    for (int j = a; j < b; ++j) {
                        trial[j] = (uint8_t)m;
                        error += errors[j * K + m - 1];
                    }
                    b = a;
                }
            }
            if (chars <= limit && error < best) {
                best = error;
                std::copy(trial.begin(), trial.end(), output);
            }
            return chars;
        };
        float low = 0, high = 15000;
        while (search(high) > limit && high < 2.e8f) {
            low = high;
            high *= 4;
        }
        for (int i = 0; i < 12; ++i) {
            float mid = (low + high) * 0.5f;
            if (search(mid) > limit) low = mid;
            else high = mid;
        }
    }
};
} // namespace fidelity

inline int fit_rows_fidelity(EncodeResult& r, int limit, int maxRun, int* rowsChanged = nullptr,
                             int tailCells = 1, SkipMode skip = false) {
    if (r.pal.empty() || r.src.size() != r.grid.size() * 3 || maxRun == 1)
        return fit_rows_smart(r, limit, maxRun, rowsChanged, tailCells, skip);
    const auto original = r.grid;
    const auto counts = r.counts;
    // Garder le résultat classique comme candidat de secours pour chaque ligne.
    fit_rows_smart(r, limit, maxRun, nullptr, tailCells, skip);
    std::atomic<int> next{0};
    auto work = [&] {
        fidelity::RowSolver solver;
        for (int y; (y = next.fetch_add(1, std::memory_order_relaxed)) < r.H;)
            solver.improve(r, original, counts, y, r.grid.data() + y * r.W, limit, maxRun, tailCells, skip);
    };
    {
        int workers = std::min({8, (int)std::thread::hardware_concurrency(), 1 + r.filled / 20000});
        std::vector<std::jthread> pool;
        for (int i = 1; i < workers; ++i) pool.emplace_back(work);
        work();
    }
    int lines = 0, pixels = 0;
    r.counts.assign(r.pal.size(), 0);
    for (int y = 0; y < r.H; ++y) {
        int before = pixels;
        for (int x = 0; x < r.W; ++x) {
            size_t i = (size_t)y * r.W + x;
            pixels += r.grid[i] != original[i];
            if (r.grid[i]) ++r.counts[r.grid[i] - 1];
        }
        lines += pixels != before;
    }
    rows_from_grid(r);
    if (rowsChanged) *rowsChanged = lines;
    return pixels;
}
