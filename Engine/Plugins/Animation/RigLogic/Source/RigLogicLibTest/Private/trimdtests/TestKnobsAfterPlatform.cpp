// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// trimd/Macros.h (through Defs.h) and trimd/Platform.h precede every knob here, the order a consumer's feature-detection
// header produces; trimd/TRiMD.h then reads the knobs, so each must take effect. Command-line knobs would precede the
// first include and void the pin, so the TU drops them and defines them itself.
#undef TRIMD_ENABLE_FP_REGIONS
#undef TRIMD_ENABLE_RUNTIME_FEATURE_DETECTION

#include "trimdtests/Defs.h"

#include "trimd/Platform.h"

#define TRIMD_ENABLE_FP_REGIONS
#define TRIMD_ENABLE_RUNTIME_FEATURE_DETECTION
// The platform's baseline tier, which the TU emits without ISA flags; the higher tiers need them.
#if defined(TRIMD_HAS_SSE2) && !defined(TRIMD_ENABLE_SSE)
    #define TRIMD_ENABLE_SSE
#elif defined(TRIMD_PLATFORM_ARM64) && !defined(TRIMD_ENABLE_NEON)
    #define TRIMD_ENABLE_NEON
#endif
#include "trimd/TRiMD.h"

#include <cfloat>
#include <type_traits>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

// The operands of TestFPModel.cpp: the product rounds to exactly 1.0f, so adding -1.0f gives 0.0f when rounded
// separately and -2^-46 when fused; volatile keeps the expression out of compile-time folding.
struct MultiplyAddOperands {
    volatile float a;
    volatile float b;
    volatile float c;
};

MultiplyAddOperands splittingOperands() {
    return {trimd::bitcast<float>(0x3F800001u), trimd::bitcast<float>(0x3F7FFFFEu), -1.0f};
}

const float unfused = 0.0f;
const float fused = std::ldexp(-1.0f, -46);

TRIMD_PRECISE_FP_BEGIN

void preciseMultiplyAdd(const MultiplyAddOperands& operands, float* result) {
    const float a = operands.a;
    const float b = operands.b;
    const float c = operands.c;
    *result = a * b + c;
}

TRIMD_PRECISE_FP_END

TRIMD_FAST_FP_BEGIN

void fastMultiplyAdd(const MultiplyAddOperands& operands, float* result) {
    const float a = operands.a;
    const float b = operands.b;
    const float c = operands.c;
    *result = a * b + c;
}

TRIMD_FAST_FP_END

}  // namespace

TEST(KnobsAfterPlatform, FPRegionsAvailable) {
#if defined(TRIMD_FP_REGIONS_AVAILABLE)
    SUCCEED();
#elif !defined(TRIMD_HAS_FP_REGIONS)
    GTEST_SKIP() << "No floating-point model regions on this compiler";
#else
    FAIL() << "TRIMD_FP_REGIONS_AVAILABLE is missing in a TU that opts in after trimd/Platform.h";
#endif
}

// One of the two roundings under an x87 evaluation.
TEST(KnobsAfterPlatform, PreciseNeverContracts) {
    float result = {};
    preciseMultiplyAdd(splittingOperands(), &result);
#if FLT_EVAL_METHOD == 0
    EXPECT_EQ(result, unfused);
#else
    EXPECT_TRUE(result == fused || result == unfused);
#endif
}

// Contraction needs the regions on, a fused multiply-add in the ISA, an optimizing build and no x87 evaluation.
TEST(KnobsAfterPlatform, FastContractsWhereTheISAFuses) {
    float result = {};
    fastMultiplyAdd(splittingOperands(), &result);
#if defined(TRIMD_FP_REGIONS_AVAILABLE) && !defined(TRIMD_HAS_X87_FLOAT_MATH) &&                                                 \
    (defined(__FMA__) || defined(__ARM_FEATURE_FMA) ||                                                                           \
     (defined(_MSC_VER) && defined(__AVX2__) && !defined(TRIMD_TEST_FAST_SCALAR_UNFUSED))) &&                                    \
    (defined(__OPTIMIZE__) || (defined(_MSC_VER) && defined(NDEBUG)))
    EXPECT_EQ(result, fused);
#else
    EXPECT_TRUE(result == fused || result == unfused);
#endif
}

// The stub a TU without the knob gets reports every feature false; the probe reports the platform's baseline.
TEST(KnobsAfterPlatform, RuntimeDetectionProbes) {
    const trimd::CPUFeatures features = trimd::getCPUFeatures();
#if defined(TRIMD_PLATFORM_X86)
    EXPECT_TRUE(features.SSE2);
#elif defined(TRIMD_PLATFORM_ARM64)
    EXPECT_TRUE(features.NEON);
#else
    GTEST_SKIP() << "No baseline SIMD feature on this platform";
#endif
}

TEST(KnobsAfterPlatform, BaselineTierSelected) {
#if defined(TRIMD_HAS_SSE2)
    EXPECT_TRUE((std::is_same<trimd::F128, trimd::sse::F128>::value));
#elif defined(TRIMD_PLATFORM_ARM64)
    EXPECT_TRUE((std::is_same<trimd::F128, trimd::neon::F128>::value));
#else
    GTEST_SKIP() << "No baseline SIMD tier on this platform";
#endif
}

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP
