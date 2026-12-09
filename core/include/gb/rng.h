#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gb {

// PCG32: small, fast, and identical on every machine, so a world seed always
// grows the same history (bug reports can be replayed from a save's seed).
class Rng {
public:
    explicit Rng(std::uint64_t seed = 0x853c49e6748fea9bULL, std::uint64_t stream = 0xda3e39cb94b95bdbULL);

    std::uint32_t next();
    float unit();                              // [0,1)
    int range(int lo, int hi);                 // inclusive
    float range(float lo, float hi);
    bool chance(float p);
    float signedUnit() { return unit() * 2.0f - 1.0f; }

    template <class T>
    const T& pick(const std::vector<T>& v) { return v[static_cast<std::size_t>(range(0, static_cast<int>(v.size()) - 1))]; }
    template <class T>
    const T& pick(std::span<const T> v) { return v[static_cast<std::size_t>(range(0, static_cast<int>(v.size()) - 1))]; }

    // Index by weight; weights need not sum to 1.
    std::size_t weighted(std::span<const float> weights);

    std::uint64_t state() const { return state_; }
    std::uint64_t inc() const { return inc_; }
    void restore(std::uint64_t state, std::uint64_t inc) { state_ = state; inc_ = inc; }

private:
    std::uint64_t state_ = 0, inc_ = 0;
};

}  // namespace gb
