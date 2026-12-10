// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trimdtests/LaneValues.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(__has_feature)
    #if __has_feature(address_sanitizer)
        #define TRIMD_TEST_ADDRESS_SANITIZER
    #endif
#elif defined(__SANITIZE_ADDRESS__)
    #define TRIMD_TEST_ADDRESS_SANITIZER
#endif
#if defined(TRIMD_TEST_ADDRESS_SANITIZER)
    #include <sanitizer/asan_interface.h>
#endif

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

// Every mask of a lane count: none, all, each single lane, the two alternations and eight of random bits.
template<std::size_t N>
std::vector<trimd::Mask<N>> patterns() {
    std::vector<trimd::Mask<N>> result;
    result.push_back(trimd::Mask<N>{0u});
    result.push_back(trimd::Mask<N>{0xFFFFFFFFu});
    for (std::size_t lane = 0ul; lane < N; ++lane) {
        result.push_back(trimd::Mask<N>{1u << lane});
    }
    result.push_back(trimd::Mask<N>{0x5555u});
    result.push_back(trimd::Mask<N>{0xAAAAu});
    lanes::SplitMix32 random{0x4D534Bu};
    for (std::size_t i = 0ul; i < 8ul; ++i) {
        result.push_back(trimd::Mask<N>{random.next()});
    }
    return result;
}

template<typename T>
T sentinel() {
    T value;
    std::memset(&value, 0xA5, sizeof(value));
    return value;
}

// A destination of the sentinel's bytes, eight elements beyond the vector's lanes, the store landing at the aligned
// base or one element past it.
template<typename TVec, typename T>
struct Destination {
    alignas(TVec::alignment()) T buffer[TVec::size() + 8];

    explicit Destination(bool aligned) :
        buffer{},
        dest{aligned ? buffer : buffer + 1} {
        std::memset(buffer, 0xA5, sizeof(buffer));
    }

    T* dest;
};

// The contract: the set lanes hold the vector's bits, every other byte of the destination the sentinel's.
template<typename TVec, typename T>
void storesTheSetLanesAlone(const TVec& v, const trimd::Mask<TVec::size()>& mask, bool aligned) {
    constexpr std::size_t n = TVec::size();
    Destination<TVec, T> destination{aligned};
    if (aligned) {
        v.alignedStore(destination.dest, mask);
    } else {
        v.unalignedStore(destination.dest, mask);
    }
    T expected[n];
    lanes::store(v, expected);
    for (std::size_t lane = 0ul; lane < n; ++lane) {
        if (mask.test(lane)) {
            ASSERT_TRUE(lanes::sameBits(destination.dest[lane], expected[lane])) << "lane " << lane;
        } else {
            ASSERT_TRUE(lanes::sameBits(destination.dest[lane], sentinel<T>())) << "lane " << lane;
        }
    }
    if (!aligned) {
        ASSERT_TRUE(lanes::sameBits(destination.buffer[0], sentinel<T>()));
    }
    ASSERT_TRUE(lanes::sameBits(destination.dest[n], sentinel<T>()));
}

// The scalar tier's vector of the same element and lane count.
template<typename T, std::size_t N>
struct ScalarTwin;

template<typename T>
struct ScalarTwin<T, 1ul> {
    using type = trimd::scalar::T32<T>;
};

template<typename T>
struct ScalarTwin<T, 4ul> {
    using type = trimd::scalar::T128<T>;
};

template<typename T>
struct ScalarTwin<T, 8ul> {
    using type = trimd::fallback::T256<trimd::scalar::T128<T>>;
};

template<typename T>
struct ScalarTwin<T, 16ul> {
    using type = trimd::fallback::T512<trimd::fallback::T256<trimd::scalar::T128<T>>>;
};

template<>
struct ScalarTwin<double, 2ul> {
    using type = trimd::scalar::TD128<>;
};

template<>
struct ScalarTwin<double, 4ul> {
    using type = trimd::fallback::T256<trimd::scalar::TD128<>>;
};

template<>
struct ScalarTwin<double, 8ul> {
    using type = trimd::fallback::T512<trimd::fallback::T256<trimd::scalar::TD128<>>>;
};

// The destination's bytes after the store are the scalar tier's, store for store.
template<typename TVec, typename T>
void storesTheScalarTiersBytes(const TVec& v, const trimd::Mask<TVec::size()>& mask, bool aligned) {
    constexpr std::size_t n = TVec::size();
    using Twin = typename ScalarTwin<T, n>::type;
    T elements[n];
    lanes::store(v, elements);
    const Twin twin = Twin::fromUnalignedSource(elements);
    Destination<TVec, T> destination{aligned};
    Destination<Twin, T> scalar{aligned};
    if (aligned) {
        v.alignedStore(destination.dest, mask);
        twin.alignedStore(scalar.dest, mask);
    } else {
        v.unalignedStore(destination.dest, mask);
        twin.unalignedStore(scalar.dest, mask);
    }
    ASSERT_EQ(std::memcmp(destination.buffer, scalar.buffer, sizeof(destination.buffer)), 0);
}

// A full store of `w`, then the masked store of `v` over it: the clear lanes keep w's values (the shape whose earlier
// store an optimizer modelling the masked store as a whole definition would drop).
template<typename TVec, typename T>
void storesOverAFullStore(const TVec& v, const TVec& w, const trimd::Mask<TVec::size()>& mask) {
    constexpr std::size_t n = TVec::size();
    alignas(TVec::alignment()) T dest[n];
    w.alignedStore(dest);
    v.alignedStore(dest, mask);
    T expected[n];
    T kept[n];
    lanes::store(v, expected);
    lanes::store(w, kept);
    for (std::size_t lane = 0ul; lane < n; ++lane) {
        ASSERT_TRUE(lanes::sameBits(dest[lane], mask.test(lane) ? expected[lane] : kept[lane])) << "lane " << lane;
    }
}

#if defined(TRIMD_TEST_ADDRESS_SANITIZER)
// The clear lanes poisoned where the shadow can mark them (a lane from its first byte to the end of its 8-byte granule,
// where no set lane follows it in the granule): a store that reads or writes a clear lane reports.
template<typename T, std::size_t N>
void poisonTheClearLanes(T* dest, const trimd::Mask<N>& mask) {
    constexpr std::uintptr_t granule = 8u;
    for (std::size_t lane = 0ul; lane < N; ++lane) {
        if (mask.test(lane)) {
            continue;
        }
        const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(dest + lane);
        const std::uintptr_t end = (begin / granule + 1u) * granule;
        bool poisonable = true;
        for (std::size_t later = lane + 1ul; later < N; ++later) {
            if (reinterpret_cast<std::uintptr_t>(dest + later) < end && mask.test(later)) {
                poisonable = false;
            }
        }
        if (poisonable) {
            __asan_poison_memory_region(dest + lane, end - begin);
        }
    }
}

template<typename TVec, typename T>
void storesWithTheClearLanesPoisoned(const TVec& v, const trimd::Mask<TVec::size()>& mask, bool aligned) {
    constexpr std::size_t n = TVec::size();
    Destination<TVec, T> destination{aligned};
    T* dest = destination.dest;
    poisonTheClearLanes(dest, mask);
    if (aligned) {
        v.alignedStore(dest, mask);
    } else {
        v.unalignedStore(dest, mask);
    }
    __asan_unpoison_memory_region(destination.buffer, sizeof(destination.buffer));
    T expected[n];
    lanes::store(v, expected);
    for (std::size_t lane = 0ul; lane < n; ++lane) {
        if (mask.test(lane)) {
            ASSERT_TRUE(lanes::sameBits(dest[lane], expected[lane])) << "lane " << lane;
        }
    }
}
#endif  // TRIMD_TEST_ADDRESS_SANITIZER

// Whether a vector type stores half-floats (the F16C / NEON FP16 overloads); a composite's stores forward to its
// halves' element by element, so the composite is read at its leaf.
template<typename TVec>
struct HasHalfStore {
    template<typename T>
    static std::true_type test(decltype(std::declval<const T&>().alignedStore(std::declval<std::uint16_t*>()))*);
    template<typename>
    static std::false_type test(...);
    static constexpr bool value = decltype(test<TVec>(nullptr))::value;
};

template<typename T128>
struct HasHalfStore<trimd::fallback::T256<T128>> : HasHalfStore<T128> {};

template<typename T256>
struct HasHalfStore<trimd::fallback::T512<T256>> : HasHalfStore<T256> {};

// The half-float destination: the set lanes hold the whole store's halves, the clear ones the sentinel.
template<typename TVec>
void storesTheSetHalvesAlone(const TVec& v, const trimd::Mask<TVec::size()>& mask, bool aligned, std::true_type) {
    constexpr std::size_t n = TVec::size();
    alignas(TVec::alignment()) std::uint16_t whole[n];
    v.alignedStore(whole);
    Destination<TVec, std::uint16_t> destination{aligned};
    if (aligned) {
        v.alignedStore(destination.dest, mask);
    } else {
        v.unalignedStore(destination.dest, mask);
    }
    for (std::size_t lane = 0ul; lane < n; ++lane) {
        ASSERT_EQ(destination.dest[lane], mask.test(lane) ? whole[lane] : sentinel<std::uint16_t>()) << "lane " << lane;
    }
    if (!aligned) {
        ASSERT_EQ(destination.buffer[0], sentinel<std::uint16_t>());
    }
    ASSERT_EQ(destination.dest[n], sentinel<std::uint16_t>());
}

template<typename TVec>
void storesTheSetHalvesAlone(const TVec&, const trimd::Mask<TVec::size()>&, bool, std::false_type) {
}

// The double vectors' float destination: the set lanes hold the whole store's narrowed floats, the clear ones the
// sentinel.
template<typename TVec>
void storesTheSetFloatsAlone(const TVec& v, const trimd::Mask<TVec::size()>& mask) {
    constexpr std::size_t n = TVec::size();
    float whole[n];
    v.unalignedStore(whole);
    Destination<TVec, float> destination{false};
    v.unalignedStore(destination.dest, mask);
    for (std::size_t lane = 0ul; lane < n; ++lane) {
        const float expected = mask.test(lane) ? whole[lane] : sentinel<float>();
        ASSERT_TRUE(lanes::sameBits(destination.dest[lane], expected)) << "lane " << lane;
    }
    ASSERT_TRUE(lanes::sameBits(destination.buffer[0], sentinel<float>()));
    ASSERT_TRUE(lanes::sameBits(destination.dest[n], sentinel<float>()));
}

#if defined(TRIMD_TEST_ADDRESS_SANITIZER)
// The converting stores build the whole converted register first: their clear lanes poisoned as the element stores'.
template<typename TVec>
void storesTheSetHalvesPoisoned(const TVec& v, const trimd::Mask<TVec::size()>& mask, bool aligned, std::true_type) {
    constexpr std::size_t n = TVec::size();
    alignas(TVec::alignment()) std::uint16_t whole[n];
    v.alignedStore(whole);
    Destination<TVec, std::uint16_t> destination{aligned};
    poisonTheClearLanes(destination.dest, mask);
    if (aligned) {
        v.alignedStore(destination.dest, mask);
    } else {
        v.unalignedStore(destination.dest, mask);
    }
    __asan_unpoison_memory_region(destination.buffer, sizeof(destination.buffer));
    for (std::size_t lane = 0ul; lane < n; ++lane) {
        if (mask.test(lane)) {
            ASSERT_EQ(destination.dest[lane], whole[lane]) << "lane " << lane;
        }
    }
}

template<typename TVec>
void storesTheSetHalvesPoisoned(const TVec&, const trimd::Mask<TVec::size()>&, bool, std::false_type) {
}

template<typename TVec>
void storesTheSetFloatsPoisoned(const TVec& v, const trimd::Mask<TVec::size()>& mask) {
    constexpr std::size_t n = TVec::size();
    float whole[n];
    v.unalignedStore(whole);
    Destination<TVec, float> destination{false};
    poisonTheClearLanes(destination.dest, mask);
    v.unalignedStore(destination.dest, mask);
    __asan_unpoison_memory_region(destination.buffer, sizeof(destination.buffer));
    for (std::size_t lane = 0ul; lane < n; ++lane) {
        if (mask.test(lane)) {
            ASSERT_TRUE(lanes::sameBits(destination.dest[lane], whole[lane])) << "lane " << lane;
        }
    }
}
#endif  // TRIMD_TEST_ADDRESS_SANITIZER

template<typename TVec, typename T>
void everyPattern(const std::vector<T>& values) {
    constexpr std::size_t n = TVec::size();
    const std::vector<trimd::Mask<n>> masks = patterns<n>();
    for (std::size_t first = 0ul; first < values.size(); first += 7ul) {
        const TVec v = lanes::load<TVec>(values, first);
        const TVec w = lanes::load<TVec>(values, first * 3ul + 1ul);
        for (std::size_t m = 0ul; m < masks.size(); ++m) {
            opaque(storesTheSetLanesAlone<TVec, T>)(v, masks[m], true);
            opaque(storesTheSetLanesAlone<TVec, T>)(v, masks[m], false);
            opaque(storesTheScalarTiersBytes<TVec, T>)(v, masks[m], true);
            opaque(storesTheScalarTiersBytes<TVec, T>)(v, masks[m], false);
            opaque(storesOverAFullStore<TVec, T>)(v, w, masks[m]);
        }
    }
}

// The clear lanes stay unread under the address sanitizer, which sees the scalar and the lane-by-lane stores and the
// AVX-512 k-masked ones (llvm.masked.store); vmaskmovps is a target intrinsic the instrumentation passes through.
template<typename TVec, typename T>
void everyPatternPoisoned(const std::vector<T>& values) {
#if !defined(TRIMD_TEST_ADDRESS_SANITIZER)
    static_cast<void>(values);
    GTEST_SKIP() << "a clear lane read for nothing is observable under the address sanitizer alone";
#else
    constexpr std::size_t n = TVec::size();
    const std::vector<trimd::Mask<n>> masks = patterns<n>();
    for (std::size_t first = 0ul; first < values.size(); first += 7ul) {
        const TVec v = lanes::load<TVec>(values, first);
        for (std::size_t m = 0ul; m < masks.size(); ++m) {
            opaque(storesWithTheClearLanesPoisoned<TVec, T>)(v, masks[m], true);
            opaque(storesWithTheClearLanesPoisoned<TVec, T>)(v, masks[m], false);
        }
    }
#endif  // TRIMD_TEST_ADDRESS_SANITIZER
}

template<typename TVec>
class MaskedStoreFloatTest : public ::testing::Test {};

template<typename TVec>
class MaskedStoreDoubleTest : public ::testing::Test {};

template<typename TVec>
class MaskedStoreIntegerTest : public ::testing::Test {};

TYPED_TEST_SUITE(MaskedStoreFloatTest, lanes::FloatTypes, );
TYPED_TEST_SUITE(MaskedStoreDoubleTest, lanes::DoubleTypes, );
TYPED_TEST_SUITE(MaskedStoreIntegerTest, lanes::IntegerTypes, );

TYPED_TEST(MaskedStoreFloatTest, StoresTheSetLanesAloneAtBothAlignments) {
    everyPattern<TypeParam>(lanes::values<float>(61ul, 0x4D53u));
}

TYPED_TEST(MaskedStoreDoubleTest, StoresTheSetLanesAloneAtBothAlignments) {
    everyPattern<TypeParam>(lanes::values<double>(61ul, 0x4D44u));
}

TYPED_TEST(MaskedStoreIntegerTest, StoresTheSetLanesAloneAtBothAlignments) {
    everyPattern<TypeParam>(lanes::integers(61ul, 0x4D49u));
}

TYPED_TEST(MaskedStoreFloatTest, TheClearLanesAreNotEvenRead) {
    everyPatternPoisoned<TypeParam>(lanes::values<float>(31ul, 0x4D50u));
}

TYPED_TEST(MaskedStoreDoubleTest, TheClearLanesAreNotEvenRead) {
    everyPatternPoisoned<TypeParam>(lanes::values<double>(31ul, 0x4D51u));
}

TYPED_TEST(MaskedStoreIntegerTest, TheClearLanesAreNotEvenRead) {
    everyPatternPoisoned<TypeParam>(lanes::integers(31ul, 0x4D52u));
}

TYPED_TEST(MaskedStoreFloatTest, StoresTheSetHalvesAlone) {
    using TVec = TypeParam;
    using Half = std::integral_constant<bool, HasHalfStore<TVec>::value>;
    if (!Half::value) {
        GTEST_SKIP() << "no half-float store on this vector type";
    }
    constexpr std::size_t n = TVec::size();
    const std::vector<float> values = lanes::values<float>(31ul, 0x4D48u);
    const std::vector<trimd::Mask<n>> masks = patterns<n>();
    for (std::size_t first = 0ul; first < values.size(); first += 5ul) {
        const TVec v = lanes::load<TVec>(values, first);
        for (std::size_t m = 0ul; m < masks.size(); ++m) {
            storesTheSetHalvesAlone<TVec>(v, masks[m], true, Half{});
            storesTheSetHalvesAlone<TVec>(v, masks[m], false, Half{});
        }
    }
}

TYPED_TEST(MaskedStoreFloatTest, TheClearHalvesAreNotEvenRead) {
#if !defined(TRIMD_TEST_ADDRESS_SANITIZER)
    GTEST_SKIP() << "a clear lane read for nothing is observable under the address sanitizer alone";
#else
    using TVec = TypeParam;
    using Half = std::integral_constant<bool, HasHalfStore<TVec>::value>;
    if (!Half::value) {
        GTEST_SKIP() << "no half-float store on this vector type";
    }
    constexpr std::size_t n = TVec::size();
    const std::vector<float> values = lanes::values<float>(31ul, 0x4D54u);
    const std::vector<trimd::Mask<n>> masks = patterns<n>();
    for (std::size_t first = 0ul; first < values.size(); first += 5ul) {
        const TVec v = lanes::load<TVec>(values, first);
        for (std::size_t m = 0ul; m < masks.size(); ++m) {
            storesTheSetHalvesPoisoned<TVec>(v, masks[m], true, Half{});
            storesTheSetHalvesPoisoned<TVec>(v, masks[m], false, Half{});
        }
    }
#endif  // TRIMD_TEST_ADDRESS_SANITIZER
}

TYPED_TEST(MaskedStoreDoubleTest, StoresTheSetNarrowedFloatsAlone) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<double> values = lanes::values<double>(31ul, 0x4D46u);
    const std::vector<trimd::Mask<n>> masks = patterns<n>();
    for (std::size_t first = 0ul; first < values.size(); first += 5ul) {
        const TVec v = lanes::load<TVec>(values, first);
        for (std::size_t m = 0ul; m < masks.size(); ++m) {
            opaque(storesTheSetFloatsAlone<TVec>)(v, masks[m]);
        }
    }
    // Beyond the float range a set lane holds the infinity of its sign, and below the halfway point past FLT_MAX
    // FLT_MAX itself, as the unmasked store narrows (TestDoubleLanes); four passes rotate the four values.
    const double most = static_cast<double>(std::numeric_limits<float>::max());
    const double wide[4] = {1e100, -std::numeric_limits<double>::max(), most + std::ldexp(1.0, 102), std::ldexp(-1.0, 128)};
    const float inf = std::numeric_limits<float>::infinity();
    const float expected[4] = {inf, -inf, std::numeric_limits<float>::max(), -inf};
    for (std::size_t shift = 0ul; shift < 4ul; ++shift) {
        alignas(TVec::alignment()) double beyond[n];
        for (std::size_t i = 0ul; i < n; ++i) {
            beyond[i] = wide[(i + shift) % 4u];
        }
        const TVec v = TVec::fromAlignedSource(beyond);
        Destination<TVec, float> destination{false};
        v.unalignedStore(destination.dest, trimd::Mask<n>{0xFFFFFFFFu});
        for (std::size_t i = 0ul; i < n; ++i) {
            ASSERT_TRUE(lanes::sameBits(destination.dest[i], expected[(i + shift) % 4u])) << "lane " << i << ", shift " << shift;
        }
        for (std::size_t m = 0ul; m < masks.size(); ++m) {
            opaque(storesTheSetFloatsAlone<TVec>)(v, masks[m]);
        }
    }
}

TYPED_TEST(MaskedStoreDoubleTest, TheClearNarrowedFloatsAreNotEvenRead) {
#if !defined(TRIMD_TEST_ADDRESS_SANITIZER)
    GTEST_SKIP() << "a clear lane read for nothing is observable under the address sanitizer alone";
#else
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<double> values = lanes::values<double>(31ul, 0x4D55u);
    const std::vector<trimd::Mask<n>> masks = patterns<n>();
    for (std::size_t first = 0ul; first < values.size(); first += 5ul) {
        const TVec v = lanes::load<TVec>(values, first);
        for (std::size_t m = 0ul; m < masks.size(); ++m) {
            opaque(storesTheSetFloatsPoisoned<TVec>)(v, masks[m]);
        }
    }
#endif  // TRIMD_TEST_ADDRESS_SANITIZER
}

}  // namespace

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP
