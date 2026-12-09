// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trimdtests/Defs.h"

#include "trimd/TRiMD.h"

#include <cstdint>
#include <cstring>
#include <type_traits>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

// Type list mirrors the F512 alias chain in TRiMD.h: each available F256 (and
// the native AVX-512 type when enabled) gets a T512 variant exercised here.
// scalar fallback is always present.
#if defined(TRIMD_ENABLE_AVX512) && defined(TRIMD_ENABLE_AVX) && defined(TRIMD_ENABLE_SSE) && defined(TRIMD_ENABLE_NEON)
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>,
                                   trimd::fallback::T512<trimd::sse::F256>,
                                   trimd::fallback::T512<trimd::avx::F256>,
                                   trimd::fallback::T512<trimd::neon::F256>,
                                   trimd::avx512::F512>;
#elif defined(TRIMD_ENABLE_AVX512) && defined(TRIMD_ENABLE_AVX) && defined(TRIMD_ENABLE_SSE)
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>,
                                   trimd::fallback::T512<trimd::sse::F256>,
                                   trimd::fallback::T512<trimd::avx::F256>,
                                   trimd::avx512::F512>;
#elif defined(TRIMD_ENABLE_AVX) && defined(TRIMD_ENABLE_SSE) && defined(TRIMD_ENABLE_NEON)
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>,
                                   trimd::fallback::T512<trimd::sse::F256>,
                                   trimd::fallback::T512<trimd::avx::F256>,
                                   trimd::fallback::T512<trimd::neon::F256>>;
#elif defined(TRIMD_ENABLE_AVX) && defined(TRIMD_ENABLE_SSE)
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>,
                                   trimd::fallback::T512<trimd::sse::F256>,
                                   trimd::fallback::T512<trimd::avx::F256>>;
#elif defined(TRIMD_ENABLE_AVX)
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>, trimd::fallback::T512<trimd::avx::F256>>;
#elif defined(TRIMD_ENABLE_SSE)
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>, trimd::fallback::T512<trimd::sse::F256>>;
#elif defined(TRIMD_ENABLE_NEON)
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>, trimd::fallback::T512<trimd::neon::F256>>;
#else
using T512Types = ::testing::Types<trimd::fallback::T512<trimd::scalar::F256>>;
#endif

template<typename TF512>
static TF512 frombits(uint32_t b0,
                      uint32_t b1,
                      uint32_t b2,
                      uint32_t b3,
                      uint32_t b4,
                      uint32_t b5,
                      uint32_t b6,
                      uint32_t b7,
                      uint32_t b8,
                      uint32_t b9,
                      uint32_t b10,
                      uint32_t b11,
                      uint32_t b12,
                      uint32_t b13,
                      uint32_t b14,
                      uint32_t b15) {
    return TF512{trimd::bitcast<float>(b0),
                 trimd::bitcast<float>(b1),
                 trimd::bitcast<float>(b2),
                 trimd::bitcast<float>(b3),
                 trimd::bitcast<float>(b4),
                 trimd::bitcast<float>(b5),
                 trimd::bitcast<float>(b6),
                 trimd::bitcast<float>(b7),
                 trimd::bitcast<float>(b8),
                 trimd::bitcast<float>(b9),
                 trimd::bitcast<float>(b10),
                 trimd::bitcast<float>(b11),
                 trimd::bitcast<float>(b12),
                 trimd::bitcast<float>(b13),
                 trimd::bitcast<float>(b14),
                 trimd::bitcast<float>(b15)};
}

// Returns a 16-element mask where only `oneAt` is 0xFFFFFFFF and the rest are 0.
template<typename TF512>
static TF512 maskOneSet(std::size_t oneAt) {
    uint32_t bits[16] = {};
    bits[oneAt] = 0xFFFFFFFFu;
    return frombits<TF512>(bits[0],
                           bits[1],
                           bits[2],
                           bits[3],
                           bits[4],
                           bits[5],
                           bits[6],
                           bits[7],
                           bits[8],
                           bits[9],
                           bits[10],
                           bits[11],
                           bits[12],
                           bits[13],
                           bits[14],
                           bits[15]);
}

// Same pattern but inverted: `zeroAt` is 0, rest are 0xFFFFFFFF.
template<typename TF512>
static TF512 maskOneClear(std::size_t zeroAt) {
    uint32_t bits[16] = {0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu,
                         0xFFFFFFFFu};
    bits[zeroAt] = 0u;
    return frombits<TF512>(bits[0],
                           bits[1],
                           bits[2],
                           bits[3],
                           bits[4],
                           bits[5],
                           bits[6],
                           bits[7],
                           bits[8],
                           bits[9],
                           bits[10],
                           bits[11],
                           bits[12],
                           bits[13],
                           bits[14],
                           bits[15]);
}

// Bit-level equality via storage round-trip. Plain SIMD stores preserve all 32
// bits per lane (no FP semantics applied), so this matches per-storage memcmp.
template<typename T>
static bool equal(const T& lhs, const T& rhs) {
    float l[T::size()] = {};
    float r[T::size()] = {};
    lhs.unalignedStore(l);
    rhs.unalignedStore(r);
    return std::memcmp(l, r, sizeof(l)) == 0;
}

template<typename T>
class T512Test : public ::testing::Test {
protected:
    using T512 = T;

    void SetUp() override {
#ifdef TRIMD_ENABLE_AVX512
        if (std::is_same<T512, trimd::avx512::F512>::value) {
            const trimd::CPUFeatures features = trimd::getCPUFeatures();
            if (!features.AVX512) {
                GTEST_SKIP() << "AVX-512 not supported on this CPU";
            }
        }
#endif  // TRIMD_ENABLE_AVX512
    }
};

TYPED_TEST_SUITE(T512Test, T512Types, );

TYPED_TEST(T512Test, CheckSize) {
    ASSERT_EQ(TestFixture::T512::size(), 16ul);
}

TYPED_TEST(T512Test, Equality) {
    using F512 = typename TestFixture::T512;

    F512 v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 vsame{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};

    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);
    ASSERT_TRUE(equal(v == vsame, allset));

    // Verify each lane is independently mask-driven: differ in exactly one lane,
    // expect that lane bit clear in the equality mask.
    for (std::size_t lane = 0; lane < 16; ++lane) {
        F512 diff = vsame;
        float bumped[16];
        diff.unalignedStore(bumped);
        bumped[lane] += 0.5f;
        diff.unalignedLoad(bumped);
        ASSERT_TRUE(equal(v == diff, maskOneClear<F512>(lane))) << "lane " << lane;
    }

    // A NaN lane is equal to nothing, itself included, on every backend.
    for (std::size_t lane = 0; lane < 16; ++lane) {
        F512 withNaN = vsame;
        float lanes[16];
        withNaN.unalignedStore(lanes);
        lanes[lane] = std::numeric_limits<float>::quiet_NaN();
        withNaN.unalignedLoad(lanes);
        ASSERT_TRUE(equal(v == withNaN, maskOneClear<F512>(lane))) << "lane " << lane;
        ASSERT_TRUE(equal(withNaN == withNaN, maskOneClear<F512>(lane))) << "lane " << lane;
    }
}

TYPED_TEST(T512Test, Inequality) {
    using F512 = typename TestFixture::T512;

    F512 v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 vsame{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};

    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    ASSERT_TRUE(equal(v != vsame, allclear));

    for (std::size_t lane = 0; lane < 16; ++lane) {
        F512 diff = vsame;
        float bumped[16];
        diff.unalignedStore(bumped);
        bumped[lane] += 0.5f;
        diff.unalignedLoad(bumped);
        ASSERT_TRUE(equal(v != diff, maskOneSet<F512>(lane))) << "lane " << lane;
    }

    // A NaN lane differs from everything, itself included, on every backend (the unordered comparison).
    for (std::size_t lane = 0; lane < 16; ++lane) {
        F512 withNaN = vsame;
        float lanes[16];
        withNaN.unalignedStore(lanes);
        lanes[lane] = std::numeric_limits<float>::quiet_NaN();
        withNaN.unalignedLoad(lanes);
        ASSERT_TRUE(equal(v != withNaN, maskOneSet<F512>(lane))) << "lane " << lane;
        ASSERT_TRUE(equal(withNaN != withNaN, maskOneSet<F512>(lane))) << "lane " << lane;
    }
}

TYPED_TEST(T512Test, LessThan) {
    using F512 = typename TestFixture::T512;

    F512 v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 v1same = v1;
    F512 vlarger{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    F512 vsmaller{0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f, 8.5f, 9.5f, 10.5f, 11.5f, 12.5f, 13.5f, 14.5f, 15.5f};

    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);

    ASSERT_TRUE(equal(v1 < v1same, allclear));
    ASSERT_TRUE(equal(v1 < vlarger, allset));
    ASSERT_TRUE(equal(v1 < vsmaller, allclear));
}

TYPED_TEST(T512Test, LessThanOrEqual) {
    using F512 = typename TestFixture::T512;

    F512 v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 v1same = v1;
    F512 vlarger{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    F512 vsmaller{0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f, 8.5f, 9.5f, 10.5f, 11.5f, 12.5f, 13.5f, 14.5f, 15.5f};

    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);

    ASSERT_TRUE(equal(v1 <= v1same, allset));
    ASSERT_TRUE(equal(v1 <= vlarger, allset));
    ASSERT_TRUE(equal(v1 <= vsmaller, allclear));
}

TYPED_TEST(T512Test, GreaterThan) {
    using F512 = typename TestFixture::T512;

    F512 v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 v1same = v1;
    F512 vlarger{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    F512 vsmaller{0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f, 8.5f, 9.5f, 10.5f, 11.5f, 12.5f, 13.5f, 14.5f, 15.5f};

    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);

    ASSERT_TRUE(equal(v1 > v1same, allclear));
    ASSERT_TRUE(equal(v1 > vlarger, allclear));
    ASSERT_TRUE(equal(v1 > vsmaller, allset));
}

TYPED_TEST(T512Test, GreaterThanOrEqual) {
    using F512 = typename TestFixture::T512;

    F512 v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 v1same = v1;
    F512 vlarger{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    F512 vsmaller{0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f, 8.5f, 9.5f, 10.5f, 11.5f, 12.5f, 13.5f, 14.5f, 15.5f};

    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);

    ASSERT_TRUE(equal(v1 >= v1same, allset));
    ASSERT_TRUE(equal(v1 >= vlarger, allclear));
    ASSERT_TRUE(equal(v1 >= vsmaller, allset));
}

TYPED_TEST(T512Test, BitwiseAND) {
    using F512 = typename TestFixture::T512;
    F512 v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 zeros{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(equal(v & allclear, zeros));

    // Per-lane bit-mask preserves only the lane the mask has set.
    for (std::size_t lane = 0; lane < 16; ++lane) {
        F512 mask = maskOneSet<F512>(lane);
        float expected[16] = {};
        expected[lane] = static_cast<float>(lane + 1);
        F512 e;
        e.unalignedLoad(expected);
        ASSERT_TRUE(equal(v & mask, e)) << "lane " << lane;
    }
}

TYPED_TEST(T512Test, BitwiseOR) {
    using F512 = typename TestFixture::T512;
    F512 v1{0.0f, 2.0f, 0.0f, 4.0f, 0.0f, 6.0f, 0.0f, 8.0f, 0.0f, 10.0f, 0.0f, 12.0f, 0.0f, 14.0f, 0.0f, 16.0f};
    F512 v2{1.0f, 0.0f, 3.0f, 0.0f, 5.0f, 0.0f, 7.0f, 0.0f, 9.0f, 0.0f, 11.0f, 0.0f, 13.0f, 0.0f, 15.0f, 0.0f};
    F512 expected{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    ASSERT_TRUE(equal(v1 | v2, expected));
}

TYPED_TEST(T512Test, BitwiseXOR) {
    using F512 = typename TestFixture::T512;
    F512 v1{0.0f, 2.0f, 0.0f, 4.0f, 0.0f, 6.0f, 0.0f, 8.0f, 0.0f, 10.0f, 0.0f, 12.0f, 0.0f, 14.0f, 0.0f, 16.0f};
    F512 v2{0.0f, 0.0f, 3.0f, 0.0f, 5.0f, 0.0f, 7.0f, 8.0f, 0.0f, 0.0f, 11.0f, 0.0f, 13.0f, 0.0f, 15.0f, 16.0f};
    F512 expected{0.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 0.0f, 0.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 0.0f};
    ASSERT_TRUE(equal(v1 ^ v2, expected));
}

TYPED_TEST(T512Test, BitwiseNOT) {
    using F512 = typename TestFixture::T512;
    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);

    ASSERT_TRUE(equal(~allclear, allset));
    ASSERT_TRUE(equal(~allset, allclear));
}

TYPED_TEST(T512Test, ConstructFromArgs) {
    typename TestFixture::T512
        v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512
        expected{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    ASSERT_TRUE(equal(v, expected));
}

TYPED_TEST(T512Test, ConstructFromSingleValue) {
    typename TestFixture::T512 v{42.0f};
    typename TestFixture::T512
        expected{42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f, 42.0f};
    ASSERT_TRUE(equal(v, expected));
}

TYPED_TEST(T512Test, FromAlignedSource) {
    alignas(TestFixture::T512::alignment()) const float expected[] =
        {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    auto v = TestFixture::T512::fromAlignedSource(expected);

    alignas(TestFixture::T512::alignment()) float result[TestFixture::T512::size()];
    v.alignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T512::size());
}

TYPED_TEST(T512Test, AlignedLoadStore) {
    alignas(TestFixture::T512::alignment()) const float expected[] =
        {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512 v;
    v.alignedLoad(expected);

    alignas(TestFixture::T512::alignment()) float result[TestFixture::T512::size()];
    v.alignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T512::size());
}

TYPED_TEST(T512Test, FromUnalignedSource) {
    const float expected[] =
        {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    auto v = TestFixture::T512::fromUnalignedSource(expected);

    float result[TestFixture::T512::size()];
    v.unalignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T512::size());
}

TYPED_TEST(T512Test, UnalignedLoadStore) {
    const float expected[] =
        {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512 v;
    v.unalignedLoad(expected);

    float result[TestFixture::T512::size()];
    v.unalignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T512::size());
}

TYPED_TEST(T512Test, LoadSingleValue) {
    const float source[] =
        {42.0f, 43.0f, 44.0f, 45.0f, 46.0f, 47.0f, 48.0f, 49.0f, 50.0f, 51.0f, 52.0f, 53.0f, 54.0f, 55.0f, 56.0f, 57.0f};
    auto v = TestFixture::T512::loadSingleValue(source);
    typename TestFixture::T512
        expected{42.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(equal(v, expected));
}

TYPED_TEST(T512Test, Sum) {
    typename TestFixture::T512
        v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    // 1 + 2 + ... + 16 = 136
    ASSERT_EQ(v.sum(), 136.0f);
}

#if defined(TRIMD_ENABLE_AVX512)
// avx512::F512::sum() adds lane i with lane i + 8, then with lane i + 4, i + 2 and i + 1, on every compiler: over these
// seeded vectors, of both signs across 24 binades, its bits are the scalar tree's, and each of eight other orders rounds
// differently on 18 vectors or more. Every lane and sum is finite: no order fixes the sign or payload of a NaN.
TEST(T512SumTest, AVX512AddsInTheHalvingTree) {
    if (!trimd::getCPUFeatures().AVX512) {
        GTEST_SKIP() << "AVX-512 not supported on this CPU";
    }
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    for (std::size_t vector = 0ul; vector < 64ul; ++vector) {
        float values[16];
        volatile float level[16];
        for (std::size_t i = 0ul; i < 16ul; ++i) {
            state ^= state >> 12u;
            state ^= state << 25u;
            state ^= state >> 27u;
            const std::uint32_t bits = static_cast<std::uint32_t>((state * 0x2545F4914F6CDD1Dull) >> 32u);
            values[i] = trimd::bitcast<float>((bits & 0x807FFFFFu) | ((115u + ((bits >> 23u) & 0xFFu) % 24u) << 23u));
            level[i] = values[i];
        }
        for (std::size_t width = 8ul; width != 0ul; width /= 2ul) {
            for (std::size_t i = 0ul; i < width; ++i) {
                level[i] = level[i] + level[i + width];
            }
        }
        const float expected = level[0];
        const float summed = trimd::avx512::F512::fromUnalignedSource(values).sum();
        ASSERT_EQ(trimd::bitcast<std::uint32_t>(summed), trimd::bitcast<std::uint32_t>(expected)) << "vector " << vector;
    }
}
#endif  // TRIMD_ENABLE_AVX512

TYPED_TEST(T512Test, CompoundAssignmentAdd) {
    typename TestFixture::T512
        v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512
        v2{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    typename TestFixture::T512
        expected{3.0f, 5.0f, 7.0f, 9.0f, 11.0f, 13.0f, 15.0f, 17.0f, 19.0f, 21.0f, 23.0f, 25.0f, 27.0f, 29.0f, 31.0f, 33.0f};
    v1 += v2;
    ASSERT_TRUE(equal(v1, expected));
}

TYPED_TEST(T512Test, CompoundAssignmentSub) {
    typename TestFixture::T512
        v1{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    typename TestFixture::T512
        v2{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512
        expected{1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    v1 -= v2;
    ASSERT_TRUE(equal(v1, expected));
}

TYPED_TEST(T512Test, CompoundAssignmentMul) {
    typename TestFixture::T512
        v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512 v2{2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f};
    typename TestFixture::T512
        expected{2.0f, 4.0f, 6.0f, 8.0f, 10.0f, 12.0f, 14.0f, 16.0f, 18.0f, 20.0f, 22.0f, 24.0f, 26.0f, 28.0f, 30.0f, 32.0f};
    v1 *= v2;
    ASSERT_TRUE(equal(v1, expected));
}

TYPED_TEST(T512Test, CompoundAssignmentDiv) {
    typename TestFixture::T512
        v1{4.0f, 6.0f, 9.0f, 12.0f, 4.0f, 6.0f, 9.0f, 12.0f, 4.0f, 6.0f, 9.0f, 12.0f, 4.0f, 6.0f, 9.0f, 12.0f};
    typename TestFixture::T512 v2{1.0f, 2.0f, 3.0f, 3.0f, 1.0f, 2.0f, 3.0f, 3.0f, 1.0f, 2.0f, 3.0f, 3.0f, 1.0f, 2.0f, 3.0f, 3.0f};
    float expected[TestFixture::T512::size()] =
        {4.0f, 3.0f, 3.0f, 4.0f, 4.0f, 3.0f, 3.0f, 4.0f, 4.0f, 3.0f, 3.0f, 4.0f, 4.0f, 3.0f, 3.0f, 4.0f};
    v1 /= v2;

    float result[TestFixture::T512::size()];
    v1.unalignedStore(result);
    ASSERT_ELEMENTS_NEAR(result, expected, TestFixture::T512::size(), 0.0001f);
}

TYPED_TEST(T512Test, OperatorAdd) {
    typename TestFixture::T512
        v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512
        v2{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    typename TestFixture::T512
        expected{3.0f, 5.0f, 7.0f, 9.0f, 11.0f, 13.0f, 15.0f, 17.0f, 19.0f, 21.0f, 23.0f, 25.0f, 27.0f, 29.0f, 31.0f, 33.0f};
    auto v3 = v1 + v2;
    ASSERT_TRUE(equal(v3, expected));
}

TYPED_TEST(T512Test, OperatorSub) {
    typename TestFixture::T512
        v1{2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 17.0f};
    typename TestFixture::T512
        v2{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512
        expected{1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    auto v3 = v1 - v2;
    ASSERT_TRUE(equal(v3, expected));
}

TYPED_TEST(T512Test, OperatorMul) {
    typename TestFixture::T512
        v1{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    typename TestFixture::T512 v2{2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f};
    typename TestFixture::T512
        expected{2.0f, 4.0f, 6.0f, 8.0f, 10.0f, 12.0f, 14.0f, 16.0f, 18.0f, 20.0f, 22.0f, 24.0f, 26.0f, 28.0f, 30.0f, 32.0f};
    auto v3 = v1 * v2;
    ASSERT_TRUE(equal(v3, expected));
}

TYPED_TEST(T512Test, OperatorDiv) {
    typename TestFixture::T512
        v1{4.0f, 6.0f, 9.0f, 12.0f, 4.0f, 6.0f, 9.0f, 12.0f, 4.0f, 6.0f, 9.0f, 12.0f, 4.0f, 6.0f, 9.0f, 12.0f};
    typename TestFixture::T512 v2{1.0f, 2.0f, 3.0f, 3.0f, 1.0f, 2.0f, 3.0f, 3.0f, 1.0f, 2.0f, 3.0f, 3.0f, 1.0f, 2.0f, 3.0f, 3.0f};
    float expected[TestFixture::T512::size()] =
        {4.0f, 3.0f, 3.0f, 4.0f, 4.0f, 3.0f, 3.0f, 4.0f, 4.0f, 3.0f, 3.0f, 4.0f, 4.0f, 3.0f, 3.0f, 4.0f};
    auto v3 = v1 / v2;

    float result[TestFixture::T512::size()];
    v3.unalignedStore(result);
    ASSERT_ELEMENTS_NEAR(result, expected, TestFixture::T512::size(), 0.0001f);
}

// Free-function arms (abs, andnot, rsqrt, fma) live in trimd::avx512:: for the
// native arm and trimd::fallback:: for everything else. The top-level F512
// alias pulls one set in via TRiMD.h; here we exercise both flavors explicitly
// where they're reachable so each codegen path is covered.

TEST(T512Test, AbsFallbackScalar) {
    using F512 = trimd::fallback::T512<trimd::scalar::F256>;
    F512 v{-1.0f, 2.0f, -3.0f, 0.0f, -1.0f, 2.0f, -3.0f, 0.0f, -1.0f, 2.0f, -3.0f, 0.0f, -1.0f, 2.0f, -3.0f, 0.0f};
    v = trimd::fallback::abs(v);
    F512 e{1.0f, 2.0f, 3.0f, 0.0f, 1.0f, 2.0f, 3.0f, 0.0f, 1.0f, 2.0f, 3.0f, 0.0f, 1.0f, 2.0f, 3.0f, 0.0f};
    ASSERT_TRUE(equal(v, e));
}

TEST(T512Test, AndNotFallbackScalar) {
    using F512 = trimd::fallback::T512<trimd::scalar::F256>;
    F512 v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);
    F512 zeros{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    F512 same = v;
    ASSERT_TRUE(equal(trimd::fallback::andnot(allclear, v), same));
    ASSERT_TRUE(equal(trimd::fallback::andnot(allset, v), zeros));
}

TEST(T512Test, RsqrtFallbackScalar) {
    using F512 = trimd::fallback::T512<trimd::scalar::F256>;
    F512 v{1.0f, 2.0f, 3.0f, 9.0f, 9.0f, 3.0f, 2.0f, 1.0f, 1.0f, 2.0f, 3.0f, 9.0f, 9.0f, 3.0f, 2.0f, 1.0f};
    v = trimd::fallback::rsqrt(v);
    F512 e{1.0f,
           0.70710678f,
           0.57735026f,
           0.33333333f,
           0.33333333f,
           0.57735026f,
           0.70710678f,
           1.0f,
           1.0f,
           0.70710678f,
           0.57735026f,
           0.33333333f,
           0.33333333f,
           0.57735026f,
           0.70710678f,
           1.0f};
#ifdef TRIMD_ENABLE_FAST_INVERSE_SQRT
    static constexpr float threshold = 0.0004f;
#else
    static constexpr float threshold = 0.0002f;
#endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
    float a[F512::size()];
    float b[F512::size()];
    v.unalignedStore(a);
    e.unalignedStore(b);
    ASSERT_ELEMENTS_NEAR(a, b, F512::size(), threshold);
}

#ifdef TRIMD_ENABLE_AVX512
TEST(T512Test, AbsAVX512) {
    if (!trimd::getCPUFeatures().AVX512) {
        GTEST_SKIP() << "AVX-512 not supported on this CPU";
    }
    trimd::avx512::F512 v{-1.0f, 2.0f, -3.0f, 0.0f, -1.0f, 2.0f, -3.0f, 0.0f, -1.0f, 2.0f, -3.0f, 0.0f, -1.0f, 2.0f, -3.0f, 0.0f};
    v = trimd::avx512::abs(v);
    trimd::avx512::F512 e{1.0f, 2.0f, 3.0f, 0.0f, 1.0f, 2.0f, 3.0f, 0.0f, 1.0f, 2.0f, 3.0f, 0.0f, 1.0f, 2.0f, 3.0f, 0.0f};
    ASSERT_TRUE(equal(v, e));
}

TEST(T512Test, AndNotAVX512) {
    if (!trimd::getCPUFeatures().AVX512) {
        GTEST_SKIP() << "AVX-512 not supported on this CPU";
    }
    using F512 = trimd::avx512::F512;
    F512 v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    F512 allclear = frombits<F512>(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    F512 allset = frombits<F512>(0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu,
                                 0xFFFFFFFFu);
    F512 zeros{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    F512 same = v;
    ASSERT_TRUE(equal(trimd::avx512::andnot(allclear, v), same));
    ASSERT_TRUE(equal(trimd::avx512::andnot(allset, v), zeros));
}

TEST(T512Test, RsqrtAVX512) {
    if (!trimd::getCPUFeatures().AVX512) {
        GTEST_SKIP() << "AVX-512 not supported on this CPU";
    }
    trimd::avx512::F512 v{1.0f, 2.0f, 3.0f, 9.0f, 9.0f, 3.0f, 2.0f, 1.0f, 1.0f, 2.0f, 3.0f, 9.0f, 9.0f, 3.0f, 2.0f, 1.0f};
    v = trimd::avx512::rsqrt(v);
    trimd::avx512::F512 e{1.0f,
                          0.70710678f,
                          0.57735026f,
                          0.33333333f,
                          0.33333333f,
                          0.57735026f,
                          0.70710678f,
                          1.0f,
                          1.0f,
                          0.70710678f,
                          0.57735026f,
                          0.33333333f,
                          0.33333333f,
                          0.57735026f,
                          0.70710678f,
                          1.0f};
    // rsqrt14 gives ~14-bit relative precision; widen threshold accordingly.
    #ifdef TRIMD_ENABLE_FAST_INVERSE_SQRT
    static constexpr float threshold = 0.0004f;
    #else
    static constexpr float threshold = 0.0003f;
    #endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
    float a[trimd::avx512::F512::size()];
    float b[trimd::avx512::F512::size()];
    v.unalignedStore(a);
    e.unalignedStore(b);
    ASSERT_ELEMENTS_NEAR(a, b, trimd::avx512::F512::size(), threshold);
}

TEST(T512Test, FmaAVX512) {
    if (!trimd::getCPUFeatures().AVX512) {
        GTEST_SKIP() << "AVX-512 not supported on this CPU";
    }
    trimd::avx512::F512 a{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    trimd::avx512::F512 b{2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f};
    trimd::avx512::F512 c{1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    trimd::avx512::F512
        expected{3.0f, 5.0f, 7.0f, 9.0f, 11.0f, 13.0f, 15.0f, 17.0f, 19.0f, 21.0f, 23.0f, 25.0f, 27.0f, 29.0f, 31.0f, 33.0f};
    ASSERT_TRUE(equal(trimd::avx512::fma(a, b, c), expected));
}
#endif  // TRIMD_ENABLE_AVX512

// The TU's F512, D512 and I512 from two of its 256-bit halves, lo in the low elements and hi in the high ones: a
// composite's halves, or the AVX-512 vectors' two-halves constructors from the AVX halves.
TEST(T512Test, ConstructFromHalves) {
#ifdef TRIMD_ENABLE_AVX512
    if (!trimd::getCPUFeatures().AVX512) {
        GTEST_SKIP() << "AVX-512 not supported on this CPU";
    }
#endif  // TRIMD_ENABLE_AVX512
    const trimd::F512 v{trimd::F256{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f},
                        trimd::F256{9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f}};
    const trimd::D512 d{trimd::D256{1.0, 2.0, 3.0, 4.0}, trimd::D256{5.0, 6.0, 7.0, 8.0}};
    const trimd::I512 n{trimd::I256{1, 2, 3, 4, 5, 6, 7, 8}, trimd::I256{9, 10, 11, 12, 13, 14, 15, 16}};
    float out[16];
    double dOut[8];
    std::int32_t nOut[16];
    v.unalignedStore(out);
    d.unalignedStore(dOut);
    n.unalignedStore(nOut);
    for (int i = 0; i < 16; ++i) {
        ASSERT_EQ(out[i], static_cast<float>(i + 1));
        ASSERT_EQ(nOut[i], i + 1);
    }
    for (int i = 0; i < 8; ++i) {
        ASSERT_EQ(dOut[i], static_cast<double>(i + 1));
    }
}

#if (defined(TRIMD_ENABLE_F16C) && (defined(TRIMD_ENABLE_SSE) || defined(TRIMD_ENABLE_AVX) || defined(TRIMD_ENABLE_AVX512))) ||  \
    (defined(TRIMD_ENABLE_NEON_FP16) && defined(TRIMD_HAS_NEON_FP16_CONVERSION))

    #if defined(TRIMD_ENABLE_AVX512) && defined(TRIMD_ENABLE_AVX) && defined(TRIMD_ENABLE_SSE)
using T512HFTypes =
    ::testing::Types<trimd::fallback::T512<trimd::sse::F256>, trimd::fallback::T512<trimd::avx::F256>, trimd::avx512::F512>;

    #elif defined(TRIMD_ENABLE_AVX512) && defined(TRIMD_ENABLE_AVX)
using T512HFTypes = ::testing::Types<trimd::fallback::T512<trimd::avx::F256>, trimd::avx512::F512>;

    #elif defined(TRIMD_ENABLE_AVX512) && defined(TRIMD_ENABLE_SSE)
using T512HFTypes = ::testing::Types<trimd::fallback::T512<trimd::sse::F256>, trimd::avx512::F512>;

    #elif defined(TRIMD_ENABLE_AVX512)
using T512HFTypes = ::testing::Types<trimd::avx512::F512>;

    #elif defined(TRIMD_ENABLE_AVX) && defined(TRIMD_ENABLE_SSE)
using T512HFTypes = ::testing::Types<trimd::fallback::T512<trimd::sse::F256>, trimd::fallback::T512<trimd::avx::F256>>;

    #elif defined(TRIMD_ENABLE_AVX)
using T512HFTypes = ::testing::Types<trimd::fallback::T512<trimd::avx::F256>>;

    #elif defined(TRIMD_ENABLE_SSE)
using T512HFTypes = ::testing::Types<trimd::fallback::T512<trimd::sse::F256>>;

    #else
using T512HFTypes = ::testing::Types<trimd::fallback::T512<trimd::neon::F256>>;
    #endif  // TRIMD_ENABLE_AVX512 && TRIMD_ENABLE_AVX && TRIMD_ENABLE_SSE

template<typename T>
class T512HFTest : public ::testing::Test {
protected:
    using T512 = T;

    void SetUp() override {
        const trimd::CPUFeatures features = trimd::getCPUFeatures();
        if (!features.HF2F) {
            GTEST_SKIP() << "Half-float conversion not supported on this CPU";
        }
    #ifdef TRIMD_ENABLE_AVX512
        if (std::is_same<T512, trimd::avx512::F512>::value) {
            if (!features.AVX512) {
                GTEST_SKIP() << "AVX-512 not supported on this CPU";
            }
        }
    #endif  // TRIMD_ENABLE_AVX512
    }
};

TYPED_TEST_SUITE(T512HFTest, T512HFTypes, );

TYPED_TEST(T512HFTest, LoadAlignedHalfFloats) {
    using F512 = typename TestFixture::T512;
    alignas(F512::alignment()) const std::uint16_t halfFloats[] =
        {15360, 16384, 16896, 17408, 17664, 17920, 18176, 18432, 18560, 18688, 18816, 18944, 19072, 19200, 19328, 19456};
    F512 expected{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};

    auto v = F512::fromAlignedSource(halfFloats);
    ASSERT_TRUE(equal(v, expected));

    F512 v2;
    v2.alignedLoad(halfFloats);
    ASSERT_TRUE(equal(v2, expected));
}

TYPED_TEST(T512HFTest, LoadUnalignedHalfFloats) {
    using F512 = typename TestFixture::T512;
    const std::uint16_t halfFloats[] =
        {15360, 16384, 16896, 17408, 17664, 17920, 18176, 18432, 18560, 18688, 18816, 18944, 19072, 19200, 19328, 19456};
    F512 expected{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};

    auto v = F512::fromUnalignedSource(halfFloats);
    ASSERT_TRUE(equal(v, expected));

    F512 v2;
    v2.unalignedLoad(halfFloats);
    ASSERT_TRUE(equal(v2, expected));
}

TYPED_TEST(T512HFTest, StoreAlignedHalfFloats) {
    using F512 = typename TestFixture::T512;
    const std::uint16_t expected[] =
        {15360, 16384, 16896, 17408, 17664, 17920, 18176, 18432, 18560, 18688, 18816, 18944, 19072, 19200, 19328, 19456};

    alignas(F512::alignment()) std::uint16_t halfFloats[16ul] = {};
    const F512 v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    v.alignedStore(halfFloats);

    ASSERT_ELEMENTS_EQ(halfFloats, expected, 16ul);
}

TYPED_TEST(T512HFTest, StoreUnalignedHalfFloats) {
    using F512 = typename TestFixture::T512;
    const std::uint16_t expected[] =
        {15360, 16384, 16896, 17408, 17664, 17920, 18176, 18432, 18560, 18688, 18816, 18944, 19072, 19200, 19328, 19456};

    std::uint16_t halfFloats[16ul] = {};
    const F512 v{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f};
    v.unalignedStore(halfFloats);

    ASSERT_ELEMENTS_EQ(halfFloats, expected, 16ul);
}

// Every half-float bit pattern except NaNs (whose payload the conversion may quiet): half -> float matches the
// reference bit for bit, and float -> half of the reference value restores the pattern.
TYPED_TEST(T512HFTest, HalfFloatConversionsMatchReference) {
    using F512 = typename TestFixture::T512;
    constexpr std::size_t lanes = F512::size();
    std::uint16_t halves[lanes];
    float expected[lanes];
    float floats[lanes];
    std::uint16_t result[lanes];
    for (std::size_t base = 0ul; base < 0x10000ul; base += lanes) {
        for (std::size_t i = 0ul; i < lanes; ++i) {
            const auto bits = static_cast<std::uint16_t>(base + i);
            const bool isNaN = ((bits & 0x7C00u) == 0x7C00u) && ((bits & 0x03FFu) != 0u);
            halves[i] = isNaN ? std::uint16_t{} : bits;
            expected[i] = halfToFloat(halves[i]);
        }
        F512::fromUnalignedSource(halves).unalignedStore(floats);
        for (std::size_t i = 0ul; i < lanes; ++i) {
            ASSERT_EQ(trimd::bitcast<std::uint32_t>(floats[i]), trimd::bitcast<std::uint32_t>(expected[i]));
        }
        F512::fromUnalignedSource(expected).unalignedStore(result);
        ASSERT_ELEMENTS_EQ(result, halves, lanes);
    }
}

TYPED_TEST(T512HFTest, LoadSingleHalfFloatMatchesReference) {
    using F512 = typename TestFixture::T512;
    float floats[F512::size()];
    for (std::size_t pattern = 0ul; pattern < 0x10000ul; ++pattern) {
        const auto bits = static_cast<std::uint16_t>(pattern);
        if (((bits & 0x7C00u) == 0x7C00u) && ((bits & 0x03FFu) != 0u)) {
            continue;
        }
        const std::uint16_t halves[] = {0x3C00u, bits, 0x3C00u};
        F512::loadSingleValue(&halves[1]).unalignedStore(floats);
        ASSERT_EQ(trimd::bitcast<std::uint32_t>(floats[0]), trimd::bitcast<std::uint32_t>(halfToFloat(bits)));
        for (std::size_t i = 1ul; i < F512::size(); ++i) {
            ASSERT_EQ(trimd::bitcast<std::uint32_t>(floats[i]), 0u);
        }
    }
}
#endif  // (TRIMD_ENABLE_F16C && (TRIMD_ENABLE_SSE || TRIMD_ENABLE_AVX || TRIMD_ENABLE_AVX512)) ||
        // (TRIMD_ENABLE_NEON_FP16 && TRIMD_HAS_NEON_FP16_CONVERSION)

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP
