#include "gb/rng.h"

namespace gb {

Rng::Rng(std::uint64_t seed, std::uint64_t stream) {
    inc_ = (stream << 1u) | 1u;
    next();
    state_ += seed;
    next();
}

std::uint32_t Rng::next() {
    const std::uint64_t old = state_;
    state_ = old * 6364136223846793005ULL + inc_;
    const auto xorshifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
    const auto rot = static_cast<std::uint32_t>(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((~rot + 1u) & 31u));
}

float Rng::unit() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }

int Rng::range(int lo, int hi) {
    if (hi <= lo) return lo;
    const auto span = static_cast<std::uint32_t>(hi - lo + 1);
    return lo + static_cast<int>(next() % span);
}

float Rng::range(float lo, float hi) { return lo + (hi - lo) * unit(); }

bool Rng::chance(float p) { return unit() < p; }

std::size_t Rng::weighted(std::span<const float> weights) {
    float total = 0;
    for (float w : weights) total += w > 0 ? w : 0;
    if (total <= 0) return 0;
    float r = unit() * total;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const float w = weights[i] > 0 ? weights[i] : 0;
        if (r < w) return i;
        r -= w;
    }
    return weights.size() - 1;
}

}  // namespace gb
