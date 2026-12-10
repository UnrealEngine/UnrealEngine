// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The backends compare to the bit, so the TU is one Precise region.
#include "trimdtests/FPRegions.h"

#include "trimd/FPModel.h"

TRIMD_PRECISE_FP_BEGIN

#include "trimdtests/Defs.h"

#include "trimd/TRiMD.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <vector>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

// The calls are unqualified, as a template written for scalars makes them: the vector overloads come by
// argument-dependent lookup beside the std ones.
using std::abs;
using std::acos;
using std::asin;
using std::atan2;
using std::copysign;
using std::cos;
using std::sin;
using std::sqrt;

using MathTypes = ::testing::Types<trimd::scalar::F32,
                                   trimd::scalar::F128,
                                   trimd::scalar::F256,
                                   trimd::fallback::T512<trimd::scalar::F256>
#ifdef TRIMD_ENABLE_SSE
                                   ,
                                   trimd::sse::TF128<trimd::FPModel::Precise, 1>,
                                   trimd::sse::F128,
                                   trimd::sse::F256,
                                   trimd::fallback::T512<trimd::sse::F256>
#endif  // TRIMD_ENABLE_SSE
#ifdef TRIMD_ENABLE_AVX
                                   ,
                                   trimd::avx::F256,
                                   trimd::fallback::T512<trimd::avx::F256>
#endif  // TRIMD_ENABLE_AVX
#ifdef TRIMD_ENABLE_AVX512
                                   ,
                                   trimd::avx512::F512
#endif  // TRIMD_ENABLE_AVX512
#ifdef TRIMD_ENABLE_NEON
                                   ,
                                   trimd::neon::TF128<trimd::FPModel::Precise, 1>,
                                   trimd::neon::F128,
                                   trimd::neon::F256,
                                   trimd::fallback::T512<trimd::neon::F256>
#endif  // TRIMD_ENABLE_NEON
                                   >;

// The namespace that declares a vector's overloads: its module's for its own vectors, `fallback` for the composites.
struct Scalar {};
struct SSE {};
struct AVX {};
struct AVX512 {};
struct NEON {};
struct Fallback {};

template<typename TVec>
struct TierOf;

template<typename T, trimd::FPModel Mode>
struct TierOf<trimd::scalar::T32<T, Mode>> {
    using type = Scalar;
};

template<typename T, trimd::FPModel Mode>
struct TierOf<trimd::scalar::T128<T, Mode>> {
    using type = Scalar;
};

template<typename T128>
struct TierOf<trimd::fallback::T256<T128>> {
    using type = Fallback;
};

template<typename T256>
struct TierOf<trimd::fallback::T512<T256>> {
    using type = Fallback;
};

#ifdef TRIMD_ENABLE_SSE
template<trimd::FPModel Mode, std::size_t Lanes>
struct TierOf<trimd::sse::TF128<Mode, Lanes>> {
    using type = SSE;
};
#endif  // TRIMD_ENABLE_SSE

#ifdef TRIMD_ENABLE_AVX
template<trimd::FPModel Mode>
struct TierOf<trimd::avx::TF256<Mode>> {
    using type = AVX;
};
#endif  // TRIMD_ENABLE_AVX

#ifdef TRIMD_ENABLE_AVX512
template<trimd::FPModel Mode>
struct TierOf<trimd::avx512::TF512<Mode>> {
    using type = AVX512;
};
#endif  // TRIMD_ENABLE_AVX512

#ifdef TRIMD_ENABLE_NEON
template<trimd::FPModel Mode, std::size_t Lanes>
struct TierOf<trimd::neon::TF128<Mode, Lanes>> {
    using type = NEON;
};
#endif  // TRIMD_ENABLE_NEON

template<typename TVec>
using Unary = TVec (*)(const TVec&);

template<typename TVec>
using Binary = TVec (*)(const TVec&, const TVec&);

template<typename TVec>
using Ternary = TVec (*)(const TVec&, const TVec&, const TVec&);

// Every hoisted name at the vector's signature, through `trimd::` and through the declaring namespace, is one function.
#define TRIMD_TEST_HOISTED(ns, TVec)                                                                                             \
    ASSERT_EQ(static_cast<Unary<TVec>>(&trimd::abs), static_cast<Unary<TVec>>(&trimd::ns::abs));                                 \
    ASSERT_EQ(static_cast<Unary<TVec>>(&trimd::acos), static_cast<Unary<TVec>>(&trimd::ns::acos));                               \
    ASSERT_EQ(static_cast<Binary<TVec>>(&trimd::andnot), static_cast<Binary<TVec>>(&trimd::ns::andnot));                         \
    ASSERT_EQ(static_cast<Unary<TVec>>(&trimd::asin), static_cast<Unary<TVec>>(&trimd::ns::asin));                               \
    ASSERT_EQ(static_cast<Binary<TVec>>(&trimd::atan2), static_cast<Binary<TVec>>(&trimd::ns::atan2));                           \
    ASSERT_EQ(static_cast<Binary<TVec>>(&trimd::copysign), static_cast<Binary<TVec>>(&trimd::ns::copysign));                     \
    ASSERT_EQ(static_cast<Unary<TVec>>(&trimd::cos), static_cast<Unary<TVec>>(&trimd::ns::cos));                                 \
    ASSERT_EQ(static_cast<Ternary<TVec>>(&trimd::fma), static_cast<Ternary<TVec>>(&trimd::ns::fma));                             \
    ASSERT_EQ(static_cast<Unary<TVec>>(&trimd::rsqrt), static_cast<Unary<TVec>>(&trimd::ns::rsqrt));                             \
    ASSERT_EQ(static_cast<Ternary<TVec>>(&trimd::select), static_cast<Ternary<TVec>>(&trimd::ns::select));                       \
    ASSERT_EQ(static_cast<Unary<TVec>>(&trimd::sin), static_cast<Unary<TVec>>(&trimd::ns::sin));                                 \
    ASSERT_EQ(static_cast<Unary<TVec>>(&trimd::sqrt), static_cast<Unary<TVec>>(&trimd::ns::sqrt))

template<typename TVec>
void hoistedNamesAreTheTiersOverloads(Scalar) {
    TRIMD_TEST_HOISTED(scalar, TVec);
}

template<typename TVec>
void hoistedNamesAreTheTiersOverloads(Fallback) {
    TRIMD_TEST_HOISTED(fallback, TVec);
}

#ifdef TRIMD_ENABLE_SSE
template<typename TVec>
void hoistedNamesAreTheTiersOverloads(SSE) {
    TRIMD_TEST_HOISTED(sse, TVec);
}
#endif  // TRIMD_ENABLE_SSE

#ifdef TRIMD_ENABLE_AVX
template<typename TVec>
void hoistedNamesAreTheTiersOverloads(AVX) {
    TRIMD_TEST_HOISTED(avx, TVec);
}
#endif  // TRIMD_ENABLE_AVX

#ifdef TRIMD_ENABLE_AVX512
template<typename TVec>
void hoistedNamesAreTheTiersOverloads(AVX512) {
    TRIMD_TEST_HOISTED(avx512, TVec);
}
#endif  // TRIMD_ENABLE_AVX512

#ifdef TRIMD_ENABLE_NEON
template<typename TVec>
void hoistedNamesAreTheTiersOverloads(NEON) {
    TRIMD_TEST_HOISTED(neon, TVec);
}
#endif  // TRIMD_ENABLE_NEON

struct SplitMix32 {
    std::uint32_t state;

    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16u)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13u)) * 0xC2B2AE35u;
        return z ^ (z >> 16u);
    }

    // Uniform in [-1, 1).
    float signedUnit() {
        return static_cast<float>(next() >> 8u) * (2.0f / 16777216.0f) - 1.0f;
    }
};

template<typename TVec>
TVec load(const std::vector<float>& values, std::size_t first) {
    alignas(TVec::alignment()) float elements[TVec::size()];
    for (std::size_t i = 0ul; i < TVec::size(); ++i) {
        elements[i] = values[(first + i) % values.size()];
    }
    return TVec::fromAlignedSource(elements);
}

template<typename TVec>
void store(const TVec& v, float* out) {
    alignas(TVec::alignment()) float elements[TVec::size()];
    v.alignedStore(elements);
    std::memcpy(out, elements, sizeof(elements));
}

bool sameBits(float a, float b) {
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

// The same value or its neighbour: a compiler may compute a run of libm calls through a vector library, a last bit
// away from the call it makes for one value. The two zeros are the same value; otherwise the signs must agree and
// the magnitudes differ by one.
bool adjacent(float a, float b) {
    if (sameBits(a, b)) {
        return true;
    }
    if (std::isnan(a) || std::isnan(b)) {
        return std::isnan(a) && std::isnan(b);
    }
    std::uint32_t ia;
    std::uint32_t ib;
    std::memcpy(&ia, &a, sizeof(ia));
    std::memcpy(&ib, &b, sizeof(ib));
    if ((ia >> 31u) != (ib >> 31u)) {
        return a == b;
    }
    const std::uint32_t ma = ia & 0x7FFFFFFFu;
    const std::uint32_t mb = ib & 0x7FFFFFFFu;
    return ((ma > mb) ? ma - mb : mb - ma) == 1u;
}

// |a - b| within `bound`; the same bits when the bound is zero. Two NaNs agree whatever their bits: no backend
// promises a NaN's sign or payload (the instruction that raises it chooses them); a NaN against a number never.
bool within(float a, float b, float bound) {
    if (std::isnan(a) || std::isnan(b)) {
        return std::isnan(a) && std::isnan(b);
    }
    if (bound == 0.0f) {
        return sameBits(a, b);
    }
    return std::fabs(a - b) <= bound;
}

std::vector<float> specialValues() {
    return {0.0f,
            -0.0f,
            1.0f,
            -1.0f,
            0.5f,
            -0.5f,
            2.0f,
            1e-30f,
            -1e-30f,
            1e30f,
            -1e30f,
            1.17549435e-38f,
            1.0e-40f,
            std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity(),
            std::numeric_limits<float>::quiet_NaN()};
}

std::vector<float> unitInterval() {
    std::vector<float> values;
    for (int i = -120000; i <= 120000; i += 7) {
        values.push_back(static_cast<float>(i) * 1e-5f);
    }
    for (const float v : {1.0f, -1.0f, 0.99999994f, -0.99999994f, 1.0000001f, -1.0000001f, 0.0f, -0.0f}) {
        values.push_back(v);
    }
    return values;
}

template<typename T>
class MathTest : public ::testing::Test {};

TYPED_TEST_SUITE(MathTest, MathTypes, );

TYPED_TEST(MathTest, SelectTakesAWhereTheMaskIsSetAndBElsewhere) {
    using TVec = TypeParam;
    constexpr std::size_t width = TVec::size();
    SplitMix32 rng{3u};
    for (int round = 0; round < 64; ++round) {
        float a[width];
        float b[width];
        float threshold[width];
        for (std::size_t i = 0ul; i < width; ++i) {
            a[i] = rng.signedUnit();
            b[i] = rng.signedUnit();
            threshold[i] = rng.signedUnit();
        }
        const TVec va = TVec::fromUnalignedSource(a);
        const TVec vb = TVec::fromUnalignedSource(b);
        const TVec mask = va < TVec::fromUnalignedSource(threshold);
        float result[width];
        store(select(mask, va, vb), result);
        for (std::size_t i = 0ul; i < width; ++i) {
            ASSERT_TRUE(sameBits(result[i], (a[i] < threshold[i]) ? a[i] : b[i])) << round << " element " << i;
        }
    }
}

TYPED_TEST(MathTest, CopysignIsTheMagnitudesBitsUnderTheSignsSignBit) {
    using TVec = TypeParam;
    std::vector<float> magnitudes;
    std::vector<float> signs;
    for (const float magnitude : specialValues()) {
        for (const float sign : specialValues()) {
            magnitudes.push_back(magnitude);
            signs.push_back(sign);
        }
    }
    for (std::size_t first = 0ul; first < magnitudes.size(); first += TVec::size()) {
        float result[TVec::size()];
        store(copysign(load<TVec>(magnitudes, first), load<TVec>(signs, first)), result);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float magnitude = magnitudes[(first + i) % magnitudes.size()];
            const float sign = signs[(first + i) % signs.size()];
            ASSERT_TRUE(sameBits(result[i], std::copysign(magnitude, sign))) << "copysign(" << magnitude << ", " << sign << ")";
        }
    }
}

TYPED_TEST(MathTest, NegationFlipsEverySignBitAndNothingElse) {
    using TVec = TypeParam;
    const std::vector<float> values = specialValues();
    for (std::size_t first = 0ul; first < values.size(); first += TVec::size()) {
        float result[TVec::size()];
        store(-load<TVec>(values, first), result);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float value = values[(first + i) % values.size()];
            std::uint32_t bits;
            std::memcpy(&bits, &value, sizeof(bits));
            bits ^= 0x80000000u;
            float negated;
            std::memcpy(&negated, &bits, sizeof(negated));
            ASSERT_TRUE(sameBits(result[i], negated)) << value;
        }
    }
}

TYPED_TEST(MathTest, SqrtIsTheIEEESquareRootPerElement) {
    using TVec = TypeParam;
    std::vector<float> values = specialValues();
    SplitMix32 rng{5u};
    for (int n = 0; n < 4096; ++n) {
        values.push_back(std::ldexp(rng.signedUnit() + 1.0f, (n % 60) - 30));
    }
    for (std::size_t first = 0ul; first < values.size(); first += TVec::size()) {
        float result[TVec::size()];
        store(sqrt(load<TVec>(values, first)), result);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float value = values[(first + i) % values.size()];
            ASSERT_TRUE(within(result[i], std::sqrt(value), 0.0f)) << value;
        }
    }
}

TYPED_TEST(MathTest, TheLibmFunctionsAreThePlatformsPerElementWithinAnUlpOfADirectCall) {
    using TVec = TypeParam;
    std::vector<float> values = unitInterval();
    for (int i = -400; i <= 400; ++i) {
        values.push_back(static_cast<float>(i) * 0.025f);
    }
    for (std::size_t first = 0ul; first < values.size(); first += TVec::size()) {
        const TVec v = load<TVec>(values, first);
        float sines[TVec::size()];
        float cosines[TVec::size()];
        float asines[TVec::size()];
        float acosines[TVec::size()];
        store(sin(v), sines);
        store(cos(v), cosines);
        store(asin(v), asines);
        store(acos(v), acosines);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float value = values[(first + i) % values.size()];
            ASSERT_TRUE(adjacent(sines[i], std::sin(value))) << value << " sin " << sines[i] << " vs " << std::sin(value);
            ASSERT_TRUE(adjacent(cosines[i], std::cos(value))) << value << " cos " << cosines[i] << " vs " << std::cos(value);
            ASSERT_TRUE(adjacent(asines[i], std::asin(value))) << value << " asin " << asines[i] << " vs " << std::asin(value);
            ASSERT_TRUE(adjacent(acosines[i], std::acos(value)))
                << value << " acos " << acosines[i] << " vs " << std::acos(value);
        }
    }
}

TYPED_TEST(MathTest, Atan2IsThePlatformsPerElementToTheBit) {
    using TVec = TypeParam;
    std::vector<float> ys;
    std::vector<float> xs;
    for (const double radius : {1e-3, 0.1, 1.0, 7.0, 1e3}) {
        for (int i = 0; i <= 6283; ++i) {
            const double angle = static_cast<double>(i) * 1e-3;
            ys.push_back(static_cast<float>(radius * std::sin(angle)));
            xs.push_back(static_cast<float>(radius * std::cos(angle)));
        }
    }
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const float y : {0.0f, -0.0f, 1.0f, -1.0f, 1e-30f, -1e-30f, 1e30f, -1e30f, infinity, -infinity, nan}) {
        for (const float x : {0.0f, -0.0f, 1.0f, -1.0f, 1e-30f, -1e-30f, 1e30f, -1e30f, infinity, -infinity, nan}) {
            ys.push_back(y);
            xs.push_back(x);
        }
    }
    for (std::size_t first = 0ul; first < ys.size(); first += TVec::size()) {
        float result[TVec::size()];
        store(atan2(load<TVec>(ys, first), load<TVec>(xs, first)), result);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float y = ys[(first + i) % ys.size()];
            const float x = xs[(first + i) % xs.size()];
            ASSERT_TRUE(within(result[i], std::atan2(y, x), 0.0f)) << "atan2(" << y << ", " << x << ")";
        }
    }
}

// The one-lane scalar::T32 is the oracle: every element of every backend is what the one-lane form computes for it.
TYPED_TEST(MathTest, EveryBackendIsTheScalarLanesResult) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "x87 float math does not give the scalar reference's bits";
    }
    using TVec = TypeParam;
    using Lane = trimd::scalar::F32;
    std::vector<float> values = unitInterval();
    SplitMix32 rng{9u};
    for (int n = 0; n < 2048; ++n) {
        values.push_back(rng.signedUnit() * 8.0f);
    }
    for (std::size_t first = 0ul; first < values.size(); first += TVec::size()) {
        const TVec v = load<TVec>(values, first);
        const TVec w = load<TVec>(values, first + 1ul);
        float roots[TVec::size()];
        float atan2s[TVec::size()];
        float selected[TVec::size()];
        float copysigns[TVec::size()];
        float sines[TVec::size()];
        float arcs[TVec::size()];
        store(sqrt(abs(v)), roots);
        store(atan2(v, w), atan2s);
        store(select(v < w, -v, w), selected);
        store(copysign(v, w), copysigns);
        store(sin(v) + cos(w), sines);
        store(asin(sin(v)) + acos(cos(w)), arcs);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const Lane lv = load<Lane>(values, first + i);
            const Lane lw = load<Lane>(values, first + i + 1ul);
            ASSERT_TRUE(within(roots[i], sqrt(abs(lv)).data, 0.0f)) << "sqrt element " << i;
            ASSERT_TRUE(within(selected[i], select(lv < lw, -lv, lw).data, 0.0f)) << "select element " << i;
            ASSERT_TRUE(within(copysigns[i], copysign(lv, lw).data, 0.0f)) << "copysign element " << i;
            ASSERT_TRUE(within(atan2s[i], atan2(lv, lw).data, 0.0f)) << "atan2 element " << i;
            ASSERT_TRUE(within(sines[i], (sin(lv) + cos(lw)).data, 0.0f)) << "sin, cos element " << i;
            ASSERT_TRUE(within(arcs[i], (asin(sin(lv)) + acos(cos(lw))).data, 0.0f)) << "asin, acos element " << i;
        }
    }
}

TYPED_TEST(MathTest, TheHoistedNamesAreTheTiersOverloads) {
    using TVec = TypeParam;
    hoistedNamesAreTheTiersOverloads<TVec>(typename TierOf<TVec>::type{});
}

}  // namespace

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP

TRIMD_PRECISE_FP_END
