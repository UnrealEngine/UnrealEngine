// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trimdtests/Defs.h"

#include "trimd/TRiMD.h"

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

bool x87FloatMath() {
#if defined(TRIMD_HAS_X87_FLOAT_MATH)
    return true;
#else
    return false;
#endif
}

TEST(CPUFeatureDetection, Platform) {
    trimd::CPUFeatures features = trimd::getCPUFeatures();
    if (features.NEON) {
        // If NEON is detected, none of the x86 CPU features should be available
        ASSERT_FALSE(features.SSE);
        ASSERT_FALSE(features.SSE2);
        ASSERT_FALSE(features.SSE3);
        ASSERT_FALSE(features.SSSE3);
        ASSERT_FALSE(features.SSE41);
        ASSERT_FALSE(features.SSE42);
        ASSERT_FALSE(features.AVX);
        ASSERT_FALSE(features.AVX2);
        ASSERT_FALSE(features.AVX512F);
        ASSERT_FALSE(features.AVX512);
        ASSERT_FALSE(features.F16C);
        ASSERT_FALSE(features.FMA3);
#if defined(TRIMD_PLATFORM_ARM64)
        ASSERT_TRUE(features.HF2F);
#elif defined(TRIMD_HAS_NEON_FP16_CONVERSION)
        ASSERT_EQ(features.HF2F, features.FMA);
#else
        ASSERT_FALSE(features.HF2F);
#endif
    } else {
        // If NEON is not detected, x86 features might be found (depending on hardware)
        // But FP16 should not be available without NEON
        ASSERT_FALSE(features.FP16);
        ASSERT_EQ(features.HF2F, features.F16C);
        // AVX-512 implies AVX2 implies AVX implies SSE (CPU feature hierarchy)
        if (features.AVX512) {
            ASSERT_TRUE(features.AVX2);
        }
        if (features.AVX2) {
            ASSERT_TRUE(features.AVX);
        }
        if (features.AVX) {
            ASSERT_TRUE(features.SSE);
        }
    }
    if (features.FP16) {
        ASSERT_TRUE(features.HF2F);
    }
}

#if defined(__APPLE__) && defined(TRIMD_PLATFORM_ARM64) && defined(TRIMD_ENABLE_RUNTIME_FEATURE_DETECTION)
// Every Apple AArch64 core has AdvSIMD, its FMA and the half conversions; the sysctl probe must report them under the
// hw.optional.arm.* names of current macOS as well as under the older hw.optional.neon* ones.
TEST(CPUFeatureDetection, AppleAArch64ReportsNEON) {
    const trimd::CPUFeatures features = trimd::getCPUFeatures();
    ASSERT_TRUE(features.NEON);
    ASSERT_TRUE(features.FMA);
    ASSERT_TRUE(features.HF2F);
}
#endif  // __APPLE__ && TRIMD_PLATFORM_ARM64 && TRIMD_ENABLE_RUNTIME_FEATURE_DETECTION

#if defined(TRIMD_PLATFORM_X86) && defined(TRIMD_ENABLE_RUNTIME_FEATURE_DETECTION)
// Pins the implication only: a reported AVX-family feature must be backed by OSXSAVE and the matching XCR0
// state bits. The negative path (OS with XSAVE disabled) cannot be forced on CI hardware, so the #UD this
// defends against is not reproduced here.
TEST(CPUFeatureDetection, AVXFamilyRequiresOSXSAVE) {
    const trimd::CPUFeatures features = trimd::getCPUFeatures();
    int info[4] = {};
    trimd::cpuidex(info, 1, 0);
    const bool osxsave = (info[2] & (1 << 27)) != 0;
    const unsigned long long xcr0 = osxsave ? trimd::xgetbv(0) : 0ull;
    const bool ymmEnabled = (xcr0 & 0x6ull) == 0x6ull;
    if (features.AVX || features.F16C || features.FMA3 || features.AVX2) {
        ASSERT_TRUE(osxsave);
        ASSERT_TRUE(ymmEnabled);
    }
    if (features.AVX512F) {
    #if defined(__APPLE__)
        // ZMM state is enabled lazily by XNU, so only the eager YMM bits are checked there.
        ASSERT_TRUE(ymmEnabled);
    #else
        ASSERT_EQ(xcr0 & 0xE6ull, 0xE6ull);
    #endif
    }
}

// The tier is CPUID leaf 7 EBX's F, DQ, CD, BW and VL bits together under enabled ZMM state (a reported F is that
// state enabled): F alone, a Xeon Phi, reports no tier.
TEST(CPUFeatureDetection, AVX512TierIsFAndCDAndBWAndDQAndVL) {
    const trimd::CPUFeatures features = trimd::getCPUFeatures();
    int info[4] = {};
    trimd::cpuidex(info, 7, 0);
    const unsigned int ebx = static_cast<unsigned int>(info[1]);
    const unsigned int tier = (1u << 16) | (1u << 17) | (1u << 28) | (1u << 30) | (1u << 31);
    ASSERT_EQ(features.AVX512, features.AVX512F && (ebx & tier) == tier);
}
#endif  // TRIMD_PLATFORM_X86 && TRIMD_ENABLE_RUNTIME_FEATURE_DETECTION

#if defined(TRIMD_ENABLE_SSE)
TEST(VectorStorage, AnX86VectorIsAlignedAsItsRegisterExceptWhereRegistersAreUnaligned) {
    ASSERT_EQ(sizeof(trimd::sse::F128), sizeof(__m128));
    ASSERT_EQ(sizeof(trimd::sse::D128), sizeof(__m128d));
    ASSERT_EQ(sizeof(trimd::sse::I128), sizeof(__m128i));
    ASSERT_EQ(trimd::sse::F128::alignment(), alignof(__m128));
    ASSERT_EQ(trimd::sse::D128::alignment(), alignof(__m128d));
    ASSERT_EQ(trimd::sse::I128::alignment(), alignof(__m128i));
    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    ASSERT_EQ(alignof(trimd::sse::F128), alignof(std::uint32_t));
    ASSERT_EQ(alignof(trimd::sse::D128), alignof(std::uint32_t));
    ASSERT_EQ(alignof(trimd::sse::I128), alignof(std::uint32_t));
    #else
    ASSERT_EQ(alignof(trimd::sse::F128), alignof(__m128));
    ASSERT_EQ(alignof(trimd::sse::D128), alignof(__m128d));
    ASSERT_EQ(alignof(trimd::sse::I128), alignof(__m128i));
    #endif
    #if defined(TRIMD_ENABLE_AVX)
    ASSERT_EQ(sizeof(trimd::avx::F256), sizeof(__m256));
    ASSERT_EQ(sizeof(trimd::avx::D256), sizeof(__m256d));
    ASSERT_EQ(trimd::avx::F256::alignment(), alignof(__m256));
    ASSERT_EQ(trimd::avx::D256::alignment(), alignof(__m256d));
        #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    ASSERT_EQ(alignof(trimd::avx::F256), alignof(std::uint32_t));
    ASSERT_EQ(alignof(trimd::avx::D256), alignof(std::uint32_t));
        #else
    ASSERT_EQ(alignof(trimd::avx::F256), alignof(__m256));
    ASSERT_EQ(alignof(trimd::avx::D256), alignof(__m256d));
        #endif
        #if defined(TRIMD_HAS_AVX2)
    ASSERT_EQ(sizeof(trimd::avx::I256), sizeof(__m256i));
    ASSERT_EQ(trimd::avx::I256::alignment(), alignof(__m256i));
            #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    ASSERT_EQ(alignof(trimd::avx::I256), alignof(std::uint32_t));
            #else
    ASSERT_EQ(alignof(trimd::avx::I256), alignof(__m256i));
            #endif
        #endif  // TRIMD_HAS_AVX2
        #if defined(TRIMD_ENABLE_AVX512)
    ASSERT_EQ(sizeof(trimd::avx512::F512), sizeof(__m512));
    ASSERT_EQ(sizeof(trimd::avx512::D512), sizeof(__m512d));
    ASSERT_EQ(sizeof(trimd::avx512::I512), sizeof(__m512i));
    ASSERT_EQ(trimd::avx512::F512::alignment(), alignof(__m512));
    ASSERT_EQ(trimd::avx512::D512::alignment(), alignof(__m512d));
    ASSERT_EQ(trimd::avx512::I512::alignment(), alignof(__m512i));
            #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    ASSERT_EQ(alignof(trimd::avx512::F512), alignof(std::uint32_t));
    ASSERT_EQ(alignof(trimd::avx512::D512), alignof(std::uint32_t));
    ASSERT_EQ(alignof(trimd::avx512::I512), alignof(std::uint32_t));
            #else
    ASSERT_EQ(alignof(trimd::avx512::F512), alignof(__m512));
    ASSERT_EQ(alignof(trimd::avx512::D512), alignof(__m512d));
    ASSERT_EQ(alignof(trimd::avx512::I512), alignof(__m512i));
            #endif
        #endif  // TRIMD_ENABLE_AVX512
    #endif      // TRIMD_ENABLE_AVX
}

namespace {

// The copy constructor is user-provided so that the class is not trivially copyable.
template<typename TVec>
struct ByValueHolder {
    TVec vector;

    explicit ByValueHolder(const TVec& vector_) :
        vector{vector_} {
    }

    ByValueHolder(const ByValueHolder& rhs) :
        vector{rhs.vector} {
    }

    ByValueHolder& operator=(const ByValueHolder&) = delete;
};

// Where the holder is built in argument memory the argument ahead of it moves it 4 bytes, so whatever the stack pointer
// one of the two places is off the register's alignment.
template<typename TVec>
void storeHeldFirst(ByValueHolder<TVec> holder, std::uint32_t /*unused*/, float* lanes) {
    holder.vector.unalignedStore(lanes);
}

template<typename TVec>
void storeHeldSecond(std::uint32_t /*unused*/, ByValueHolder<TVec> holder, float* lanes) {
    holder.vector.unalignedStore(lanes);
}

template<typename TVec>
void expectHolderPassedByValue() {
    float expected[TVec::size()];
    for (std::size_t i = 0ul; i < TVec::size(); ++i) {
        expected[i] = static_cast<float>(i + 1ul);
    }
    const ByValueHolder<TVec> holder{TVec::fromUnalignedSource(expected)};
    float first[TVec::size()] = {};
    float second[TVec::size()] = {};
    const auto storeFirst = opaque(&storeHeldFirst<TVec>);
    const auto storeSecond = opaque(&storeHeldSecond<TVec>);
    storeFirst(holder, 0u, first);
    storeSecond(0u, holder, second);
    EXPECT_ELEMENTS_EQ(first, expected, TVec::size());
    EXPECT_ELEMENTS_EQ(second, expected, TVec::size());
}

}  // namespace

TEST(VectorStorage, AClassThatIsNotTriviallyCopyablePassesItsVectorByValue) {
    expectHolderPassedByValue<trimd::sse::F128>();
    #if defined(TRIMD_ENABLE_AVX)
    expectHolderPassedByValue<trimd::avx::F256>();
    #endif
    #if defined(TRIMD_ENABLE_AVX512)
    expectHolderPassedByValue<trimd::avx512::F512>();
    #endif
}
#endif  // TRIMD_ENABLE_SSE

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP
