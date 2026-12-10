// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The twins compare to the bit, so the TU is one Precise region.
#include "trimdtests/FPRegions.h"

#include "trimd/FPModel.h"

TRIMD_PRECISE_FP_BEGIN

#include "trimdtests/LaneValues.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>
#include <vector>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

// A user's Meta carries members of its own; a second one is a second type.
struct Stamped {
    static constexpr int value = 7;
};

struct Other {};

// A vector type with its Meta replaced, module by module: the rebinding a consumer writes once.
template<typename TVec, typename Meta>
struct WithMeta;

template<typename T, trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::scalar::T32<T, Mode, From>, Meta> {
    using type = trimd::scalar::T32<T, Mode, Meta>;
};

template<typename T, trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::scalar::T128<T, Mode, From>, Meta> {
    using type = trimd::scalar::T128<T, Mode, Meta>;
};

template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::scalar::TD128<Mode, From>, Meta> {
    using type = trimd::scalar::TD128<Mode, Meta>;
};

template<typename T128, typename Meta>
struct WithMeta<trimd::fallback::T256<T128>, Meta> {
    using type = trimd::fallback::T256<typename WithMeta<T128, Meta>::type>;
};

template<typename T256, typename Meta>
struct WithMeta<trimd::fallback::T512<T256>, Meta> {
    using type = trimd::fallback::T512<typename WithMeta<T256, Meta>::type>;
};

#if defined(TRIMD_ENABLE_SSE)
template<trimd::FPModel Mode, std::size_t Lanes, typename From, typename Meta>
struct WithMeta<trimd::sse::TF128<Mode, Lanes, From>, Meta> {
    using type = trimd::sse::TF128<Mode, Lanes, Meta>;
};

template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::sse::TI128<Mode, From>, Meta> {
    using type = trimd::sse::TI128<Mode, Meta>;
};

template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::sse::TD128<Mode, From>, Meta> {
    using type = trimd::sse::TD128<Mode, Meta>;
};
#endif  // TRIMD_ENABLE_SSE

#if defined(TRIMD_ENABLE_AVX)
template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::avx::TF256<Mode, From>, Meta> {
    using type = trimd::avx::TF256<Mode, Meta>;
};

template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::avx::TD256<Mode, From>, Meta> {
    using type = trimd::avx::TD256<Mode, Meta>;
};

    #if defined(TRIMD_HAS_AVX2)
template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::avx::TI256<Mode, From>, Meta> {
    using type = trimd::avx::TI256<Mode, Meta>;
};
    #endif  // TRIMD_HAS_AVX2
#endif      // TRIMD_ENABLE_AVX

#if defined(TRIMD_ENABLE_AVX512)
template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::avx512::TF512<Mode, From>, Meta> {
    using type = trimd::avx512::TF512<Mode, Meta>;
};

template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::avx512::TD512<Mode, From>, Meta> {
    using type = trimd::avx512::TD512<Mode, Meta>;
};

template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::avx512::TI512<Mode, From>, Meta> {
    using type = trimd::avx512::TI512<Mode, Meta>;
};
#endif  // TRIMD_ENABLE_AVX512

#if defined(TRIMD_ENABLE_NEON)
template<trimd::FPModel Mode, std::size_t Lanes, typename From, typename Meta>
struct WithMeta<trimd::neon::TF128<Mode, Lanes, From>, Meta> {
    using type = trimd::neon::TF128<Mode, Lanes, Meta>;
};

template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::neon::TI128<Mode, From>, Meta> {
    using type = trimd::neon::TI128<Mode, Meta>;
};

    #if defined(TRIMD_PLATFORM_ARM64)
template<trimd::FPModel Mode, typename From, typename Meta>
struct WithMeta<trimd::neon::TD128<Mode, From>, Meta> {
    using type = trimd::neon::TD128<Mode, Meta>;
};
    #endif  // TRIMD_PLATFORM_ARM64
#endif      // TRIMD_ENABLE_NEON

// Whether two vectors add (the overload-based detection TestLaneOf uses for value()).
template<typename A, typename B>
struct Mixes {
    template<typename X, typename Y>
    static std::true_type test(decltype(std::declval<const X&>() + std::declval<const Y&>())*);
    template<typename, typename>
    static std::false_type test(...);
    static constexpr bool value = decltype(test<A, B>(nullptr))::value;
};

// Two Metas are two types of one shape: the same size, alignment, lane count and model, the Meta read back through
// `meta`, the composites of the same Meta, and no operation between the two.
template<typename TVec>
void carriesMeta() {
    using S = typename WithMeta<TVec, Stamped>::type;
    using O = typename WithMeta<TVec, Other>::type;
    static_assert(std::is_same<typename TVec::meta, void>::value, "");
    static_assert(std::is_same<typename S::meta, Stamped>::value, "");
    static_assert(std::is_same<typename O::meta, Other>::value, "");
    static_assert(S::meta::value == 7, "");
    static_assert(!std::is_same<S, TVec>::value, "");
    static_assert(!std::is_same<S, O>::value, "");
    static_assert(sizeof(S) == sizeof(TVec), "");
    static_assert(alignof(S) == alignof(TVec), "");
    static_assert(S::size() == TVec::size(), "");
    static_assert(S::alignment() == TVec::alignment(), "");
    static_assert(S::model() == TVec::model(), "");
    static_assert(std::is_same<typename S::value_type, typename TVec::value_type>::value, "");
    static_assert(std::is_same<typename trimd::fallback::T256<S>::meta, Stamped>::value, "");
    static_assert(std::is_same<typename trimd::fallback::T512<trimd::fallback::T256<S>>::meta, Stamped>::value, "");
    static_assert(Mixes<TVec, TVec>::value, "");
    static_assert(Mixes<S, S>::value, "");
    static_assert(!Mixes<TVec, S>::value, "");
    static_assert(!Mixes<S, TVec>::value, "");
    static_assert(!Mixes<S, O>::value, "");
}

// The one-lane form of the Stamped twin is the Stamped twin of the one-lane form, through the composites too (the
// double vectors have no one-lane form).
template<typename TVec>
void carriesMetaThroughLaneOf() {
    using S = typename WithMeta<TVec, Stamped>::type;
    using O = typename WithMeta<TVec, Other>::type;
    static_assert(std::is_same<typename trimd::LaneOf<S>::meta, Stamped>::value, "");
    static_assert(!std::is_same<trimd::LaneOf<S>, trimd::LaneOf<TVec>>::value, "");
    static_assert(!std::is_same<trimd::LaneOf<S>, trimd::LaneOf<O>>::value, "");
    static_assert(std::is_same<trimd::LaneOf<S>, typename WithMeta<trimd::LaneOf<TVec>, Stamped>::type>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::LaneOf<S>>, trimd::LaneOf<S>>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::fallback::T512<trimd::fallback::T256<S>>>, trimd::LaneOf<S>>::value, "");
}

// One element of the void form's result beside its Stamped twin's: the same bits, except that two NaNs agree whatever
// their payload (which NaN the sum of two carries follows an operand order the compiler is free to swap).
template<typename T>
bool sameElement(T a, T b, std::true_type) {
    return lanes::sameValue(a, b);
}

template<typename T>
bool sameElement(T a, T b, std::false_type) {
    return lanes::sameBits(a, b);
}

// The void form's result beside its Stamped twin's, element for element; the twin's result carries the Stamped Meta.
// `same` compares as the element kind does, `sameBits` to the bit: bitcast, the constructors, loads and stores and the
// Mask widening copy bits, a NaN's payload included.
template<typename A, typename B, typename ValueWise>
bool sameElements(const A& a, const B& b, ValueWise) {
    static_assert(std::is_same<typename A::meta, void>::value, "");
    static_assert(std::is_same<typename B::meta, Stamped>::value, "");
    static_assert(A::size() == B::size(), "");
    using T = typename A::value_type;
    static_assert(std::is_same<T, typename B::value_type>::value, "");
    T as[A::size()];
    T bs[B::size()];
    a.unalignedStore(as);
    b.unalignedStore(bs);
    for (std::size_t i = 0ul; i < A::size(); ++i) {
        if (!sameElement(as[i], bs[i], ValueWise{})) {
            return false;
        }
    }
    return true;
}

template<typename A, typename B>
bool same(const A& a, const B& b) {
    return sameElements(a, b, std::is_floating_point<typename A::value_type>{});
}

template<typename A, typename B>
bool sameBits(const A& a, const B& b) {
    return sameElements(a, b, std::false_type{});
}

// The transpose over the widths that have one: four rows of four lanes, eight of eight; the other widths have none.
template<typename TVec, typename S, typename T>
bool sameTransposed(const std::vector<T>& values, std::size_t first, std::integral_constant<std::size_t, 4ul>) {
    TVec rows[4];
    S stamped[4];
    for (std::size_t i = 0ul; i < 4ul; ++i) {
        rows[i] = lanes::load<TVec>(values, first + i * 5ul);
        stamped[i] = lanes::load<S>(values, first + i * 5ul);
    }
    transpose(rows[0], rows[1], rows[2], rows[3]);
    transpose(stamped[0], stamped[1], stamped[2], stamped[3]);
    return same(rows[0], stamped[0]) && same(rows[1], stamped[1]) && same(rows[2], stamped[2]) && same(rows[3], stamped[3]);
}

template<typename TVec, typename S, typename T>
bool sameTransposed(const std::vector<T>& values, std::size_t first, std::integral_constant<std::size_t, 8ul>) {
    TVec rows[8];
    S stamped[8];
    for (std::size_t i = 0ul; i < 8ul; ++i) {
        rows[i] = lanes::load<TVec>(values, first + i * 5ul);
        stamped[i] = lanes::load<S>(values, first + i * 5ul);
    }
    transpose(rows[0], rows[1], rows[2], rows[3], rows[4], rows[5], rows[6], rows[7]);
    transpose(stamped[0], stamped[1], stamped[2], stamped[3], stamped[4], stamped[5], stamped[6], stamped[7]);
    for (std::size_t i = 0ul; i < 8ul; ++i) {
        if (!same(rows[i], stamped[i])) {
            return false;
        }
    }
    return true;
}

template<typename TVec, typename S, typename T, std::size_t N>
bool sameTransposed(const std::vector<T>&, std::size_t, std::integral_constant<std::size_t, N>) {
    return true;
}

// The masked stores take the Mask of their own Meta: over a destination holding the complement of the vector's source
// elements, at the aligned base or one element past it, each lane of both forms' destinations is the source's where the
// bit is set and the complement's where it is clear.
// A destination holds 2 * n elements, a whole number of its alignment's blocks: gcc-6's ASan leaves the redzone after
// a 64-byte-aligned array of n + 1 poisoned when the function returns (measured from 68 to 88 bytes, never after a whole
// number of blocks), and a later frame's read of that stack reports it.
template<typename TVec, typename S, typename T>
void sameMaskedStores(const TVec& v, const S& s, const T* source, std::uint32_t bits, bool aligned) {
    using Bits = typename std::conditional<sizeof(T) == sizeof(std::uint64_t), std::uint64_t, std::uint32_t>::type;
    constexpr std::size_t n = TVec::size();
    T clear[n];
    for (std::size_t i = 0ul; i < n; ++i) {
        clear[i] = trimd::bitcast<T>(static_cast<Bits>(~trimd::bitcast<Bits>(source[i])));
    }
    alignas(TVec::alignment()) T stored[2 * n];
    alignas(TVec::alignment()) T storedStamped[2 * n];
    T* dest = aligned ? stored : stored + 1;
    T* destStamped = aligned ? storedStamped : storedStamped + 1;
    std::memcpy(dest, clear, sizeof(clear));
    std::memcpy(destStamped, clear, sizeof(clear));
    const trimd::Mask<n> mask{bits};
    const trimd::Mask<n, Stamped> maskStamped{bits};
    static_assert(std::is_same<decltype(s.alignedStore(destStamped, maskStamped)), void>::value, "");
    if (aligned) {
        v.alignedStore(dest, mask);
        s.alignedStore(destStamped, maskStamped);
    } else {
        v.unalignedStore(dest, mask);
        s.unalignedStore(destStamped, maskStamped);
    }
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_TRUE(lanes::sameBits(dest[i], mask.test(i) ? source[i] : clear[i])) << "lane " << i;
        ASSERT_TRUE(lanes::sameBits(destStamped[i], dest[i])) << "lane " << i;
    }
}

// The constructors, loads and stores every element kind has, the void form against its Stamped twin.
template<typename TVec, typename T>
void sameLoadsAndStores(const std::vector<T>& values, std::size_t first) {
    using S = typename WithMeta<TVec, Stamped>::type;
    constexpr std::size_t n = TVec::size();
    alignas(TVec::alignment()) T source[n];
    for (std::size_t i = 0ul; i < n; ++i) {
        source[i] = values[(first + i) % values.size()];
    }
    ASSERT_TRUE(sameBits(TVec{}, S{}));
    ASSERT_TRUE(sameBits(TVec{source[0]}, S{source[0]}));
    ASSERT_TRUE(sameBits(TVec::fromAlignedSource(source), S::fromAlignedSource(source)));
    ASSERT_TRUE(sameBits(TVec::fromUnalignedSource(source), S::fromUnalignedSource(source)));
    ASSERT_TRUE(sameBits(TVec::loadSingleValue(source), S::loadSingleValue(source)));
    TVec v;
    S s;
    v.alignedLoad(source);
    s.alignedLoad(source);
    ASSERT_TRUE(sameBits(v, s));
    v.unalignedLoad(source);
    s.unalignedLoad(source);
    ASSERT_TRUE(sameBits(v, s));
    alignas(TVec::alignment()) T stored[n];
    alignas(TVec::alignment()) T storedStamped[n];
    v.alignedStore(stored);
    s.alignedStore(storedStamped);
    ASSERT_EQ(std::memcmp(stored, storedStamped, sizeof(stored)), 0);
    sameMaskedStores<TVec, S, T>(v, s, source, 0xAAAAu, true);
    sameMaskedStores<TVec, S, T>(v, s, source, 0x5555u, true);
    sameMaskedStores<TVec, S, T>(v, s, source, 0xAAAAu, false);
    sameMaskedStores<TVec, S, T>(v, s, source, 0x5555u, false);
}

// One operation of the void form beside the Stamped twin's, each instantiation a function of its own through `opaque`:
// a 16-lane scalar composite inlines a bitcast chain per lane per operation, and one body holding every operation
// over it is more than VS2015's code generator takes (C1001 in p2, optimized or not).
struct Plus {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x + y;
    }
};

struct Minus {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x - y;
    }
};

struct Times {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x * y;
    }
};

struct Over {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x / y;
    }
};

struct BitAnd {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x & y;
    }
};

struct BitOr {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x | y;
    }
};

struct BitXor {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x ^ y;
    }
};

struct Equal {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x == y;
    }
};

struct NotEqual {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x != y;
    }
};

struct Less {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x < y;
    }
};

struct LessEqual {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x <= y;
    }
};

struct Greater {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x > y;
    }
};

struct GreaterEqual {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return x >= y;
    }
};

struct AndNot {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return andnot(x, y);
    }
};

struct Min {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return min(x, y);
    }
};

struct Max {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return max(x, y);
    }
};

struct CopySign {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return copysign(x, y);
    }
};

struct Atan2 {
    template<typename V>
    V operator()(const V& x, const V& y) const {
        return atan2(x, y);
    }
};

struct Negate {
    template<typename V>
    V operator()(const V& x) const {
        return -x;
    }
};

struct Complement {
    template<typename V>
    V operator()(const V& x) const {
        return ~x;
    }
};

struct Abs {
    template<typename V>
    V operator()(const V& x) const {
        return abs(x);
    }
};

struct Sqrt {
    template<typename V>
    V operator()(const V& x) const {
        return sqrt(x);
    }
};

struct Rsqrt {
    template<typename V>
    V operator()(const V& x) const {
        return rsqrt(x);
    }
};

struct Rcp {
    template<typename V>
    V operator()(const V& x) const {
        return rcp(x);
    }
};

struct Sin {
    template<typename V>
    V operator()(const V& x) const {
        return sin(x);
    }
};

struct Cos {
    template<typename V>
    V operator()(const V& x) const {
        return cos(x);
    }
};

struct Asin {
    template<typename V>
    V operator()(const V& x) const {
        return asin(x);
    }
};

struct Acos {
    template<typename V>
    V operator()(const V& x) const {
        return acos(x);
    }
};

struct SelectBelow {
    template<typename V>
    V operator()(const V& x, const V& y, const V& z) const {
        return select(x < y, x, z);
    }
};

struct Fma {
    template<typename V>
    V operator()(const V& x, const V& y, const V& z) const {
        return fma(x, y, z);
    }
};

// The compound assignments every element kind has, and the two the floating elements add.
struct Compound {
    template<typename V>
    V operator()(const V& x, const V& y, const V& z) const {
        V r = x;
        r += y;
        r -= z;
        r &= y;
        r |= z;
        r ^= x;
        return r;
    }
};

struct CompoundFloating {
    template<typename V>
    V operator()(const V& x, const V& y, const V& z) const {
        V r = x;
        r *= y;
        r /= z;
        return r;
    }
};

template<typename TVec, typename S, typename Op>
void sameUnary(const TVec& a, const S& sa) {
    ASSERT_TRUE(same(Op{}(a), Op{}(sa)));
}

template<typename TVec, typename S, typename Op>
void sameBinary(const TVec& a, const TVec& b, const S& sa, const S& sb) {
    ASSERT_TRUE(same(Op{}(a, b), Op{}(sa, sb)));
}

template<typename TVec, typename S, typename Op>
void sameTernary(const TVec& a, const TVec& b, const TVec& c, const S& sa, const S& sb, const S& sc) {
    ASSERT_TRUE(same(Op{}(a, b, c), Op{}(sa, sb, sc)));
}

template<typename TVec, typename S>
void sameSumOf(const TVec& a, const S& sa) {
    ASSERT_TRUE(sameElement(a.sum(), sa.sum(), std::is_floating_point<typename TVec::value_type>{}));
}

// The operations every element kind has.
template<typename TVec, typename S>
void sameCommonOperations(const TVec& a, const TVec& b, const TVec& c, const S& sa, const S& sb, const S& sc) {
    opaque(sameBinary<TVec, S, Plus>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, Minus>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, BitAnd>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, BitOr>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, BitXor>)(a, b, sa, sb);
    opaque(sameUnary<TVec, S, Complement>)(a, sa);
    opaque(sameUnary<TVec, S, Negate>)(a, sa);
    opaque(sameBinary<TVec, S, Equal>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, NotEqual>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, Less>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, LessEqual>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, Greater>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, GreaterEqual>)(a, b, sa, sb);
    opaque(sameTernary<TVec, S, SelectBelow>)(a, b, c, sa, sb, sc);
    opaque(sameBinary<TVec, S, AndNot>)(a, b, sa, sb);
    opaque(sameUnary<TVec, S, Abs>)(a, sa);
    opaque(sameBinary<TVec, S, Min>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, Max>)(a, b, sa, sb);
    opaque(sameSumOf<TVec, S>)(a, sa);
    opaque(sameTernary<TVec, S, Compound>)(a, b, c, sa, sb, sc);
}

// The operations the float and double elements have beyond the common ones.
template<typename TVec, typename S>
void sameFloatingOperations(const TVec& a, const TVec& b, const TVec& c, const S& sa, const S& sb, const S& sc) {
    opaque(sameBinary<TVec, S, Times>)(a, b, sa, sb);
    opaque(sameBinary<TVec, S, Over>)(a, b, sa, sb);
#ifdef TRIMD_ENABLE_FMA
    opaque(sameTernary<TVec, S, Fma>)(a, b, c, sa, sb, sc);
#else
    // Without the feature fma is a separate multiply and add, which a target whose baseline has FMA may contract in
    // one instantiation and not the other.
    static_assert(std::is_same<decltype(Fma{}(sa, sb, sc)), S>::value, "");
#endif  // TRIMD_ENABLE_FMA
    opaque(sameUnary<TVec, S, Sqrt>)(a, sa);
    opaque(sameUnary<TVec, S, Rsqrt>)(a, sa);
    opaque(sameUnary<TVec, S, Rcp>)(a, sa);
    opaque(sameBinary<TVec, S, CopySign>)(a, b, sa, sb);
    opaque(sameUnary<TVec, S, Sin>)(a, sa);
    opaque(sameUnary<TVec, S, Cos>)(a, sa);
    opaque(sameUnary<TVec, S, Asin>)(a, sa);
    opaque(sameUnary<TVec, S, Acos>)(a, sa);
    opaque(sameBinary<TVec, S, Atan2>)(a, b, sa, sb);
    opaque(sameTernary<TVec, S, CompoundFloating>)(a, b, c, sa, sb, sc);
}

// A comparison in a function of its own: the double vectors' comparison inlined into the Mask conversion that reads
// it is more than VS2015's code generator takes (C1001 in p2) in this TU's shape.
template<typename V>
V lessThan(const V& x, const V& y) {
    return x < y;
}

// The Mask conversions of every element kind.
template<typename TVec, typename S>
void sameMasks(const TVec& a, const TVec& b, const S& sa, const S& sb) {
    using TMask = trimd::Mask<TVec::size()>;
    using SMask = trimd::Mask<S::size(), Stamped>;
    static_assert(std::is_same<typename SMask::meta, Stamped>::value, "");
    static_assert(!std::is_same<TMask, SMask>::value, "");
    static_assert(std::is_same<decltype(trimd::convert<SMask>(sa)), SMask>::value, "");
    static_assert(std::is_same<decltype(trimd::convert<S>(std::declval<SMask>())), S>::value, "");
    ASSERT_EQ(trimd::convert<TMask>(a).data, trimd::convert<SMask>(sa).data);
    const TVec below = opaque(lessThan<TVec>)(a, b);
    const S belowStamped = opaque(lessThan<S>)(sa, sb);
    const TMask less = trimd::convert<TMask>(below);
    const SMask lessStamped = trimd::convert<SMask>(belowStamped);
    ASSERT_EQ(less.data, lessStamped.data);
    ASSERT_EQ(less.any(), lessStamped.any());
    ASSERT_EQ(less.all(), lessStamped.all());
    ASSERT_EQ(less.test(0ul), lessStamped.test(0ul));
    ASSERT_TRUE(sameBits(trimd::convert<TVec>(less), trimd::convert<S>(SMask{less.data})));
}

template<typename TVec>
class MetaFloatTest : public ::testing::Test {};

template<typename TVec>
class MetaDoubleTest : public ::testing::Test {};

template<typename TVec>
class MetaIntegerTest : public ::testing::Test {};

template<typename TPair>
class MetaConvertTest : public ::testing::Test {};

TYPED_TEST_SUITE(MetaFloatTest, lanes::FloatTypes, );
TYPED_TEST_SUITE(MetaDoubleTest, lanes::DoubleTypes, );
TYPED_TEST_SUITE(MetaIntegerTest, lanes::IntegerTypes, );
TYPED_TEST_SUITE(MetaConvertTest, lanes::ConvertibleTypes, );

TYPED_TEST(MetaFloatTest, TwoMetasAreTwoTypesOfOneShape) {
    carriesMeta<TypeParam>();
    carriesMetaThroughLaneOf<TypeParam>();
    SUCCEED();
}

TYPED_TEST(MetaDoubleTest, TwoMetasAreTwoTypesOfOneShape) {
    carriesMeta<TypeParam>();
    SUCCEED();
}

TYPED_TEST(MetaIntegerTest, TwoMetasAreTwoTypesOfOneShape) {
    carriesMeta<TypeParam>();
    carriesMetaThroughLaneOf<TypeParam>();
    SUCCEED();
}

// Every operation over the Stamped twin gives the void form's bits, operand for operand, on every backend and width
// (NaN payloads included: the same instruction or libm call runs on both).
TYPED_TEST(MetaFloatTest, EveryOperationIsTheVoidTwinsBits) {
    using TVec = TypeParam;
    using S = typename WithMeta<TVec, Stamped>::type;
    const std::vector<float> values = lanes::values<float>(61ul, 0x4D45u);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 7ul + 3ul);
        const TVec c = lanes::load<TVec>(values, first * 11ul + 5ul);
        const S sa = lanes::load<S>(values, first);
        const S sb = lanes::load<S>(values, first * 7ul + 3ul);
        const S sc = lanes::load<S>(values, first * 11ul + 5ul);
        sameCommonOperations(a, b, c, sa, sb, sc);
        sameFloatingOperations(a, b, c, sa, sb, sc);
        opaque(sameMasks<TVec, S>)(a, b, sa, sb);
        opaque(sameLoadsAndStores<TVec, float>)(values, first);
        ASSERT_TRUE((sameTransposed<TVec, S>(values, first, std::integral_constant<std::size_t, TVec::size()>{})));
    }
}

TYPED_TEST(MetaDoubleTest, EveryOperationIsTheVoidTwinsBits) {
    using TVec = TypeParam;
    using S = typename WithMeta<TVec, Stamped>::type;
    const std::vector<double> values = lanes::values<double>(61ul, 0x4D44u);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 7ul + 3ul);
        const TVec c = lanes::load<TVec>(values, first * 11ul + 5ul);
        const S sa = lanes::load<S>(values, first);
        const S sb = lanes::load<S>(values, first * 7ul + 3ul);
        const S sc = lanes::load<S>(values, first * 11ul + 5ul);
        sameCommonOperations(a, b, c, sa, sb, sc);
        sameFloatingOperations(a, b, c, sa, sb, sc);
        opaque(sameMasks<TVec, S>)(a, b, sa, sb);
        opaque(sameLoadsAndStores<TVec, double>)(values, first);
        float narrowed[TVec::size()];
        float narrowedStamped[S::size()];
        a.unalignedStore(narrowed);
        sa.unalignedStore(narrowedStamped);
        ASSERT_EQ(std::memcmp(narrowed, narrowedStamped, sizeof(narrowed)), 0);
        ASSERT_TRUE(same(TVec::fromUnalignedSource(narrowed), S::fromUnalignedSource(narrowed)));
    }
}

TYPED_TEST(MetaIntegerTest, EveryOperationIsTheVoidTwinsBits) {
    using TVec = TypeParam;
    using S = typename WithMeta<TVec, Stamped>::type;
    const std::vector<std::int32_t> values = lanes::integers(61ul, 0x4D49u);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 7ul + 3ul);
        const TVec c = lanes::load<TVec>(values, first * 11ul + 5ul);
        const S sa = lanes::load<S>(values, first);
        const S sb = lanes::load<S>(values, first * 7ul + 3ul);
        const S sc = lanes::load<S>(values, first * 11ul + 5ul);
        sameCommonOperations(a, b, c, sa, sb, sc);
        opaque(sameMasks<TVec, S>)(a, b, sa, sb);
        opaque(sameLoadsAndStores<TVec, std::int32_t>)(values, first);
        ASSERT_TRUE((sameTransposed<TVec, S>(values, first, std::integral_constant<std::size_t, TVec::size()>{})));
    }
}

// convert takes the target of the source's Meta and gives the void pair's value; bitcast gives the bits, into the
// Stamped twin as well.
TYPED_TEST(MetaConvertTest, ConvertKeepsTheMetaAndBitcastRestamps) {
    using F = typename TypeParam::Float;
    using I = typename TypeParam::Int;
    using FS = typename WithMeta<F, Stamped>::type;
    using IS = typename WithMeta<I, Stamped>::type;
    static_assert(std::is_same<decltype(trimd::convert<IS>(std::declval<FS>())), IS>::value, "");
    static_assert(std::is_same<decltype(trimd::convert<FS>(std::declval<IS>())), FS>::value, "");
    static_assert(std::is_same<decltype(trimd::bitcast<IS>(std::declval<FS>())), IS>::value, "");
    static_assert(std::is_same<decltype(trimd::bitcast<FS>(std::declval<IS>())), FS>::value, "");
    const std::vector<float> floats = lanes::values<float>(61ul, 0x4D43u);
    const std::vector<std::int32_t> ints = lanes::integers(61ul, 0x4D42u);
    for (std::size_t first = 0ul; first < floats.size(); ++first) {
        const F f = lanes::load<F>(floats, first);
        const FS fs = lanes::load<FS>(floats, first);
        const I i = lanes::load<I>(ints, first);
        const IS is = lanes::load<IS>(ints, first);
        ASSERT_TRUE(same(trimd::convert<I>(f), trimd::convert<IS>(fs)));
        ASSERT_TRUE(same(trimd::convert<F>(i), trimd::convert<FS>(is)));
        ASSERT_TRUE(sameBits(trimd::bitcast<I>(f), trimd::bitcast<IS>(fs)));
        ASSERT_TRUE(sameBits(trimd::bitcast<F>(i), trimd::bitcast<FS>(is)));
        ASSERT_TRUE(sameBits(f, trimd::bitcast<FS>(f)));
    }
}

// A spelling without Meta names the void form: the defaults, the aliases and the `F256{lo, hi}` halves.
TEST(Meta, EverySpellingWithoutItNamesTheVoidForm) {
    static_assert(std::is_same<trimd::scalar::T32<float>, trimd::scalar::T32<float, trimd::FPModel::Precise, void>>::value, "");
    static_assert(std::is_same<trimd::scalar::T128<float, trimd::FPModel::Fast>,
                               trimd::scalar::T128<float, trimd::FPModel::Fast, void>>::value,
                  "");
    static_assert(std::is_same<trimd::scalar::TD128<>, trimd::scalar::TD128<trimd::FPModel::Precise, void>>::value, "");
    static_assert(std::is_same<trimd::Mask<4>, trimd::Mask<4, void>>::value, "");
    static_assert(std::is_same<trimd::F128::meta, void>::value, "");
    static_assert(std::is_same<trimd::F256Fast::meta, void>::value, "");
    static_assert(std::is_same<trimd::F512::meta, void>::value, "");
    static_assert(std::is_same<trimd::I128::meta, void>::value, "");
    static_assert(std::is_same<trimd::D512::meta, void>::value, "");
    static_assert(std::is_same<trimd::F32::meta, void>::value, "");
#if defined(TRIMD_ENABLE_SSE)
    static_assert(
        std::is_same<trimd::sse::TF128<trimd::FPModel::Precise>, trimd::sse::TF128<trimd::FPModel::Precise, 4, void>>::value,
        "");
    static_assert(
        std::is_same<trimd::sse::TF128<trimd::FPModel::Fast, 1>, trimd::sse::TF128<trimd::FPModel::Fast, 1, void>>::value,
        "");
    static_assert(std::is_same<trimd::sse::TI128<>, trimd::sse::TI128<trimd::FPModel::Precise, void>>::value, "");
    static_assert(std::is_same<trimd::sse::TD128<>, trimd::sse::TD128<trimd::FPModel::Precise, void>>::value, "");
#endif  // TRIMD_ENABLE_SSE
#if defined(TRIMD_ENABLE_AVX)
    static_assert(std::is_same<trimd::avx::TF256<trimd::FPModel::Fast>, trimd::avx::TF256<trimd::FPModel::Fast, void>>::value,
                  "");
    static_assert(std::is_same<trimd::avx::TD256<>, trimd::avx::TD256<trimd::FPModel::Precise, void>>::value, "");
#endif  // TRIMD_ENABLE_AVX
#if defined(TRIMD_ENABLE_AVX512)
    static_assert(std::is_same<trimd::avx512::TF512<>, trimd::avx512::TF512<trimd::FPModel::Precise, void>>::value, "");
    static_assert(std::is_same<trimd::avx512::TI512<>, trimd::avx512::TI512<trimd::FPModel::Precise, void>>::value, "");
#endif  // TRIMD_ENABLE_AVX512
#if defined(TRIMD_ENABLE_NEON)
    static_assert(
        std::is_same<trimd::neon::TF128<trimd::FPModel::Precise>, trimd::neon::TF128<trimd::FPModel::Precise, 4, void>>::value,
        "");
    static_assert(std::is_same<trimd::neon::TI128<>, trimd::neon::TI128<trimd::FPModel::Precise, void>>::value, "");
#endif  // TRIMD_ENABLE_NEON
    SUCCEED();
}

// The two-halves constructor of every 256-bit and 512-bit form takes halves of its own Meta and gives the void form's
// bits.
TEST(Meta, TheHalvesConstructorsCarryTheMeta) {
    using F128S = typename WithMeta<trimd::F128, Stamped>::type;
    using F256S = typename WithMeta<trimd::F256, Stamped>::type;
    using F512S = typename WithMeta<trimd::F512, Stamped>::type;
    static_assert(std::is_constructible<F256S, const F128S&, const F128S&>::value, "");
    static_assert(!std::is_constructible<F256S, const trimd::F128&, const trimd::F128&>::value, "");
    static_assert(std::is_constructible<F512S, const F256S&, const F256S&>::value, "");
    static_assert(!std::is_constructible<F512S, const trimd::F256&, const trimd::F256&>::value, "");
    const std::vector<float> values = lanes::values<float>(31ul, 0x4D48u);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const trimd::F128 lo = lanes::load<trimd::F128>(values, first);
        const trimd::F128 hi = lanes::load<trimd::F128>(values, first * 3ul + 1ul);
        const F128S los = lanes::load<F128S>(values, first);
        const F128S his = lanes::load<F128S>(values, first * 3ul + 1ul);
        const trimd::F256 wide{lo, hi};
        const F256S wideStamped{los, his};
        ASSERT_TRUE(sameBits(wide, wideStamped));
        ASSERT_TRUE(sameBits(trimd::F512{wide, wide}, F512S{wideStamped, wideStamped}));
    }
}

}  // namespace

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP

TRIMD_PRECISE_FP_END
