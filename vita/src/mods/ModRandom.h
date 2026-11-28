#pragma once
// ModRandom and the parts of HitObjectGenerationUtils it needs: objects are moved to new
// positions that keep each one's distance from the previous, with angles chosen at random
// (Angle sharpness shapes how sharp they are). The same seed gives the same map as osu!droid,
// since Kotlin's Random(seed) (XorWow) is reproduced exactly.

#include <cstdint>

namespace odv {

class Beatmap;
struct Mod;

// kotlin.random.Random(seed): XorWowRandom(seed, seed shr 31).
class KotlinRandom {
public:
    explicit KotlinRandom(int32_t seed);
    int32_t nextInt();
    int32_t nextBits(int bitCount);
    double nextDouble();

private:
    int32_t x_, y_, z_, w_, v_, addend_;
};

// A seed for a play that has none chosen (Random.nextInt()).
int32_t newRandomSeed();

// ModRandom.applyToBeatmap. Without a seed in `mod`, `fallbackSeed` is used.
void applyRandom(const Mod& mod, Beatmap& beatmap, int32_t fallbackSeed);

} // namespace odv
