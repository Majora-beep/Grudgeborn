#include "gb/sketch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace gb {
namespace {

constexpr int kWork = 600;   // the drawing is made this wide, and handed over at kOut
constexpr int kOut = 400;
constexpr float kCropW = 0.89f, kCropH = 0.725f;  // head and shoulders of the portrait

struct Plane {
    int w = 0, h = 0;
    std::vector<float> v;
    Plane() = default;
    Plane(int w_, int h_, float x = 0) : w(w_), h(h_), v(static_cast<std::size_t>(w_) * h_, x) {}
    float& at(int x, int y) { return v[static_cast<std::size_t>(y) * w + x]; }
    float at(int x, int y) const { return v[static_cast<std::size_t>(y) * w + x]; }
    float near(int x, int y) const { return at(std::clamp(x, 0, w - 1), std::clamp(y, 0, h - 1)); }
    float sample(float x, float y) const {
        x = std::clamp(x, 0.0f, static_cast<float>(w - 1));
        y = std::clamp(y, 0.0f, static_cast<float>(h - 1));
        const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
        const float fx = x - x0, fy = y - y0;
        const float a = at(x0, y0) * (1 - fx) + near(x0 + 1, y0) * fx, b = near(x0, y0 + 1) * (1 - fx) + near(x0 + 1, y0 + 1) * fx;
        return a * (1 - fy) + b * fy;
    }
};

template <class F> Plane each(const Plane& p, F f) {
    Plane o(p.w, p.h);
    for (std::size_t i = 0; i < p.v.size(); ++i) o.v[i] = f(p.v[i], i);
    return o;
}

float smooth(float x, float a, float b) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

int mirror(int i, int n) {
    if (n == 1) return 0;
    const int m = 2 * n;
    i = ((i % m) + m) % m;
    return i < n ? i : m - 1 - i;
}

// One pass along a line of n values `step` apart: a true Gaussian when it is narrow, three box passes when it is wide.
void blurLine(float* p, int n, std::size_t step, float sigma, std::vector<float>& in, std::vector<float>& out) {
    in.resize(n);
    out.resize(n);
    for (int i = 0; i < n; ++i) in[i] = p[i * step];
    if (sigma < 4.0f) {
        const int r = std::max(1, static_cast<int>(std::ceil(sigma * 3.5f)));
        std::array<float, 16> k{};
        float sum = 0;
        for (int i = 0; i <= r; ++i) sum += (k[i] = std::exp(-0.5f * i * i / (sigma * sigma))) * (i ? 2 : 1);
        for (int i = 0; i < n; ++i) {
            float a = in[i] * k[0];
            for (int j = 1; j <= r; ++j) a += k[j] * (in[mirror(i - j, n)] + in[mirror(i + j, n)]);
            out[i] = a / sum;
        }
        in.swap(out);
    } else {
        const int r = std::max(1, static_cast<int>(std::lround((std::sqrt(4 * sigma * sigma + 1) - 1) / 2)));
        for (int pass = 0; pass < 3; ++pass) {
            double s = 0;
            for (int j = -r; j <= r; ++j) s += in[mirror(j, n)];
            for (int i = 0; i < n; ++i) {
                out[i] = static_cast<float>(s / (2 * r + 1));
                s += in[mirror(i + r + 1, n)] - in[mirror(i - r, n)];
            }
            in.swap(out);
        }
    }
    for (int i = 0; i < n; ++i) p[i * step] = in[i];
}

Plane blur(Plane p, float sx, float sy) {
    std::vector<float> a, b;
    if (sx > 0)
        for (int y = 0; y < p.h; ++y) blurLine(&p.v[static_cast<std::size_t>(y) * p.w], p.w, 1, sx, a, b);
    if (sy > 0)
        for (int x = 0; x < p.w; ++x) blurLine(&p.v[x], p.h, p.w, sy, a, b);
    return p;
}
Plane blur(const Plane& p, float s) { return blur(p, s, s); }

struct Dice {
    std::uint64_t s;
    float normal() {  // near enough a bell curve: twelve bytes' worth of dice
        s += 0x9E3779B97F4A7C15ull;
        std::uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        const auto a = static_cast<float>((z & 0xFFFF) + ((z >> 16) & 0xFFFF) + ((z >> 32) & 0xFFFF) + (z >> 48));
        return (a / 65535.0f - 2.0f) * 1.732f;
    }
    Plane noise(int w, int h, float sx, float sy) {
        Plane p(w, h);
        for (auto& x : p.v) x = normal();
        p = blur(std::move(p), sx, sy);
        double m = 0, q = 0;
        for (float x : p.v) m += x, q += static_cast<double>(x) * x;
        m /= p.v.size();
        const double sd = std::sqrt(std::max(1e-12, q / p.v.size() - m * m));
        for (auto& x : p.v) x = static_cast<float>((x - m) / sd);
        return p;
    }
    Plane noise(int w, int h, float wide) { return noise(w, h, wide, wide); }
};

// Every point becomes the value a share `at` of its neighbourhood lies under (0.5: the median).
Plane ranked(const Plane& p, int size, float at) {
    Plane o(p.w, p.h);
    const int r = size / 2;
    std::vector<float> n(static_cast<std::size_t>(size) * size);
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            std::size_t k = 0;
            for (int j = -r; j <= r; ++j)
                for (int i = -r; i <= r; ++i) n[k++] = p.at(mirror(x + i, p.w), mirror(y + j, p.h));
            const auto pick = n.begin() + static_cast<std::ptrdiff_t>(at * (n.size() - 1));
            std::nth_element(n.begin(), pick, n.end());
            o.at(x, y) = *pick;
        }
    return o;
}
Plane median(const Plane& p, int size) { return ranked(p, size, 0.5f); }

// Where a pen would draw a line: the difference of two blurs, sharpened (Winnemoeller's XDoG).
Plane lines(const Plane& p, float sigma, float eps, float phi) {
    const Plane a = blur(p, sigma), b = blur(p, sigma * 1.8f);
    return each(a, [&](float x, std::size_t i) {
        const float d = x - 0.975f * b.v[i];
        return d > eps ? 0.0f : -std::tanh(phi * (d - eps));
    });
}

Plane warp(const Plane& p, const Plane& dx, const Plane& dy, float amount) {
    Plane o(p.w, p.h);
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) o.at(x, y) = p.sample(x + dx.at(x, y) * amount, y + dy.at(x, y) * amount);
    return o;
}

// The outline of the figure against the empty ground.
Plane rim(const Plane& mask) {
    const Plane a = blur(mask, std::sqrt(2.4f * 2.4f + 1.2f * 1.2f));
    Plane o(a.w, a.h);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x)
            o.at(x, y) = std::min(1.0f, 8.0f * std::hypot((a.near(x + 1, y) - a.near(x - 1, y)) / 2, (a.near(x, y + 1) - a.near(x, y - 1)) / 2));
    return o;
}

float cubic(float t) {
    t = std::abs(t);
    return t < 1 ? 1.5f * t * t * t - 2.5f * t * t + 1 : t < 2 ? -0.5f * t * t * t + 2.5f * t * t - 4 * t + 2 : 0.0f;
}

}  // namespace

bool sketchable(const std::vector<std::uint8_t>& bgra, int w, int h) {
    if (w < 32 || h < 32 || bgra.size() < static_cast<std::size_t>(w) * h * 4) return false;
    auto solid = [&](int x, int y) { return bgra[(static_cast<std::size_t>(y) * w + x) * 4 + 3] > 128; };
    int covered = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) covered += solid(x, y);
    if (covered < w * h / 10) return false;  // nothing there, or nearly
    // From the crown to the chin nothing comes in from the side as far as his head, and neither side is taken up for most
    // of the way: something is held up before him then. Broad pauldrons, a raised hand or a haft over the shoulder only
    // touch the edge, and leave the face (or the helmet) free.
    const int rows = h * 42 / 100;
    int touched = 0, across = 0;
    for (int y = 0; y < rows; ++y) {
        int left = 1, right = w - 2;
        while (left < w && solid(left, y)) ++left;
        while (right >= 0 && solid(right, y)) --right;
        const int reach = std::max(left - 1, w - 2 - right);
        touched += reach > 0;
        across += reach * 10 > w * 3;
    }
    return touched * 2 < rows && across * 10 < rows;
}

SketchPicture drawSketch(const std::vector<std::uint8_t>& bgra, int w, int h, std::uint32_t seed, const SketchStyle& st) {
    if (!sketchable(bgra, w, h)) return {};
    // The crop: head and shoulders, the head in the middle.
    const int cw = static_cast<int>(w * kCropW), ch = std::min(h, static_cast<int>(h * kCropH));
    int top = 0;
    auto alpha = [&](int x, int y) { return bgra[(static_cast<std::size_t>(y) * w + x) * 4 + 3]; };
    for (bool found = false; top < h && !found; top += !found)
        for (int x = 0; x < w && !found; ++x) found = alpha(x, top) > 128;
    double sx = 0, n = 0;
    for (int y = top; y < std::min(h, top + h * 28 / 100); ++y)
        for (int x = 0; x < w; ++x)
            if (alpha(x, y) > 128) sx += x, ++n;
    const int x0 = std::clamp(static_cast<int>(n ? sx / n : w / 2) - cw / 2, 0, w - cw), y0 = std::clamp(top - h / 50, 0, h - ch);

    const int W = kWork, H = kWork * ch / cw;
    // Light and mask, enlarged. Blood on him is the day's, not his: the paper leaves it out.
    Plane L(W, H), A(W, H), red(W, H);
    const float scale = static_cast<float>(cw) / W;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float fx = x0 + (x + 0.5f) * scale - 0.5f, fy = y0 + (y + 0.5f) * scale - 0.5f;
            const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
            std::array<float, 4> c{};
            for (int j = -1; j <= 2; ++j)
                for (int i = -1; i <= 2; ++i) {
                    const float k = cubic(fx - (ix + i)) * cubic(fy - (iy + j));
                    const auto* p = &bgra[(static_cast<std::size_t>(std::clamp(iy + j, 0, h - 1)) * w + std::clamp(ix + i, 0, w - 1)) * 4];
                    const float a = p[3] / 255.0f;
                    for (int q = 0; q < 3; ++q) c[q] += k * p[q] / 255.0f * a;
                    c[3] += k * a;
                }
            const float a = std::clamp(c[3], 0.0f, 1.0f), inv = a > 0.02f ? 1 / a : 0.0f;
            const float b = std::clamp(c[0] * inv, 0.0f, 1.0f), g = std::clamp(c[1] * inv, 0.0f, 1.0f), r = std::clamp(c[2] * inv, 0.0f, 1.0f);
            A.at(x, y) = a;
            L.at(x, y) = 0.3f * r + 0.59f * g + 0.11f * b;
            red.at(x, y) = smooth(r - std::max(g, b) * 1.9f, 0.05f, 0.2f);
        }
    {
        const Plane soft = blur(L, 12);
        for (std::size_t i = 0; i < L.v.size(); ++i) L.v[i] += (soft.v[i] - L.v[i]) * red.v[i];
    }
    // The full range from dark to light, then the lighting evened out so that a face in shadow is still a face.
    std::vector<float> in;
    for (std::size_t i = 0; i < L.v.size(); ++i)
        if (A.v[i] > 0.5f) in.push_back(L.v[i]);
    if (in.size() < 100) return {};
    auto part = [&](double f) {
        const auto k = static_cast<std::ptrdiff_t>(f * (in.size() - 1));
        std::nth_element(in.begin(), in.begin() + k, in.end());
        return in[k];
    };
    const float lo = part(0.02), hi = std::max(part(0.98), lo + 0.02f);
    for (auto& x : L.v) x = std::pow(std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f), 0.62f);
    {
        const Plane weight = blur(A, 45), mean = blur(each(L, [&](float x, std::size_t i) { return x * A.v[i]; }), 45);
        for (std::size_t i = 0; i < L.v.size(); ++i) {
            const float x = std::clamp(L.v[i] + 0.38f * (0.58f - mean.v[i] / (weight.v[i] + 1e-3f)), 0.0f, 1.0f);
            L.v[i] = x * A.v[i] + (1 - A.v[i]);
        }
    }

    Dice dice{ 0xC4A2C0A1ull ^ (static_cast<std::uint64_t>(seed) << 20) };
    // The drawing runs out toward the chest and the shoulders.
    Plane fade = dice.noise(W, H, 20);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float e = fade.at(x, y) * 10, cx = std::abs(x - W / 2.0f) / (W / 2.0f);
            fade.at(x, y) = smooth(H * (1 - 0.30f * cx * cx) - y + e, 0, H * 0.17f) * smooth(W / 2.0f - std::abs(x - W / 2.0f) + e, 4, 70);
        }
    Plane grain = dice.noise(W, H, 0.9f);
    {
        const Plane coarse = dice.noise(W, H, 2.0f);
        for (std::size_t i = 0; i < grain.v.size(); ++i) grain.v[i] = 0.6f * grain.v[i] + 0.5f * coarse.v[i];
    }
    // The lines, gone over four times by a hand that never lands twice in the same place.
    // Scales are drawn by their masses. Their bright edges go first (the darker third of every spot is what counts), then
    // only broad shapes are left: the brow, the muzzle, the mouth.
    if (st.scaly) L = blur(ranked(L, 13, 0.30f), 2.4f);
    const Plane drawn = lines(st.scaly ? L : median(L, 7), st.scaly ? 3.4f : 2.0f, st.scaly ? 0.0f : 0.009f, 28);
    Plane keep(W, H, 1);
    for (int k = 0; k < 4; ++k) {
        const float loose = k ? st.loose : 0, dark = k ? st.weight * 0.52f : st.weight;
        const Plane dx = dice.noise(W, H, 46), dy = dice.noise(W, H, 46);
        const Plane li = warp(drawn, dx, dy, loose), ma = warp(A, dx, dy, loose), ri = rim(warp(A, dx, dy, loose * 1.6f));
        for (std::size_t i = 0; i < keep.v.size(); ++i)
            keep.v[i] *= 1 - dark * std::clamp(std::max(li.v[i] * ma.v[i], ri.v[i]) * (0.92f + 0.34f * grain.v[i]), 0.0f, 1.0f);
    }
    // The side of the stick over the darks, all in one direction, and a thumb's smudge.
    const Plane t = blur(L, 3);
    const Plane tone = each(t, [&](float x, std::size_t) { return std::pow(std::clamp(((st.scaly ? 0.78f : 0.70f) - x) / 0.55f, 0.0f, 1.0f), 1.25f); });
    const Plane smudge = blur(each(tone, [&](float x, std::size_t i) { return x * A.v[i]; }), 10);
    const Plane streak = dice.noise(W + H, W + H, 18, 1.0f);
    const float ca = std::cos(38 * std::numbers::pi_v<float> / 180), sa = std::sin(38 * std::numbers::pi_v<float> / 180), mid = (W + H) / 2.0f;
    Plane ink(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * W + x;
            const float px = x - W / 2.0f, py = y - H / 2.0f;
            const float s = streak.sample(mid + px * ca - py * sa, mid + px * sa + py * ca);  // rising to the right
            const float shade = smooth(tone.v[i] * 1.2f + 0.15f * grain.v[i] + 0.19f * s - 0.24f, 0, 0.85f) * A.v[i] * st.shade;
            ink.v[i] = std::clamp(std::max(1 - keep.v[i] * (1 - shade * 0.85f), smudge.v[i] * 0.20f * st.shade), 0.0f, 1.0f) * fade.v[i];
        }

    SketchPicture out{ kOut, kOut * H / W, {} };
    out.ink.resize(static_cast<std::size_t>(out.width) * out.height);
    ink = blur(std::move(ink), 0.55f, 0.55f);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x)
            out.ink[static_cast<std::size_t>(y) * out.width + x] = static_cast<std::uint8_t>(
                std::lround(255 * std::clamp(ink.sample((x + 0.5f) * W / out.width - 0.5f, (y + 0.5f) * H / out.height - 0.5f), 0.0f, 1.0f)));
    return out;
}

}  // namespace gb
