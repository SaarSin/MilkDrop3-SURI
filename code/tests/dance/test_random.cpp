// test_random.cpp
//
// Phase 17 M0: seeded PRNG (splitmix64 seeding + xoshiro128**) test vectors.

#include "../mini_test.h"
#include "dance/seeded_random.h"

using namespace dance;

TEST(TestRandom_SplitMixVector)
{
    uint64_t st = 0;
    CHECK(SplitMix64Next(&st) == 0xE220A8397B1DCDAFull);
    CHECK(SplitMix64Next(&st) == 0x6E789E6AA1B965F4ull);
}

TEST(TestRandom_XoshiroVector)
{
    SeededRandom r = SeededRandom::FromState(1, 2, 3, 4);
    CHECK(r.Next32() == 11520u);
    CHECK(r.Next32() == 0u);
    CHECK(r.Next32() == 5927040u);
    CHECK(r.Next32() == 70819200u);
}

TEST(TestRandom_Seed42)
{
    SeededRandom r(42);
    CHECK(r.Next32() == 1776835114u);
    CHECK(r.Next32() == 4165204688u);
    CHECK(r.Next32() == 17111135u);
}

TEST(TestRandom_SeedZeroNotStuck)
{
    SeededRandom r(0);
    bool anyNonZero = false;
    for (int i = 0; i < 8; ++i)
        if (r.Next32() != 0) anyNonZero = true;
    CHECK(anyNonZero);
}

TEST(TestRandom_UnitRange)
{
    SeededRandom r(123);
    double sum = 0;
    bool inRange = true;
    const int n = 100000;
    for (int i = 0; i < n; ++i)
    {
        double v = r.NextUnit();
        if (!(v >= 0.0 && v < 1.0)) inRange = false;
        sum += v;
    }
    CHECK(inRange);
    double mean = sum / n;
    CHECK(mean > 0.49 && mean < 0.51);
}

TEST(TestRandom_Deterministic)
{
    SeededRandom a(7), b(7), c(8);
    bool same = true;
    for (int i = 0; i < 1000; ++i)
        if (a.Next32() != b.Next32()) same = false;
    CHECK(same);

    SeededRandom a2(7);
    bool differs = false;
    for (int i = 0; i < 4; ++i)
        if (a2.Next32() != c.Next32()) differs = true;
    CHECK(differs);
}
