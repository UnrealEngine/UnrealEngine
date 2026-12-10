// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trimdtests/FPRegions.h"

#include "trimdtests/Defs.h"

#include "trimd/TRiMD.h"

#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <cstring>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

// (1 + 2^-23) * (1 - 2^-23) = 1 - 2^-46 rounds to exactly 1.0f, so adding -1.0f gives 0.0f when the product
// is rounded before the addition and -2^-46 when both operations are fused into one rounding. The operands
// are volatile so no compiler folds the expression at compile time, where contraction never happens.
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

// The regions are sequential first, because on a Clang without the float_control stack END restores nothing and
// regions do not nest; the nested variants follow for the compilers whose END pops.
// Each kernel stores its result: 32-bit x86 MSVC evaluates a returned float expression on x87, which gives the fused sum.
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

bool fastIsNaN(const volatile float& value) {
    const float x = value;
    return x != x;
}

TRIMD_FAST_FP_END

#if !defined(__clang__) || TRIMD_CLANG_FLOAT_CONTROL
    #define TRIMD_TEST_NESTED_REGIONS 1
#else
    #define TRIMD_TEST_NESTED_REGIONS 0
#endif

#if TRIMD_TEST_NESTED_REGIONS

TRIMD_FAST_FP_BEGIN
TRIMD_PRECISE_FP_BEGIN

void preciseInsideFastMultiplyAdd(const MultiplyAddOperands& operands, float* result) {
    const float a = operands.a;
    const float b = operands.b;
    const float c = operands.c;
    *result = a * b + c;
}

TRIMD_PRECISE_FP_END

void fastAfterPreciseMultiplyAdd(const MultiplyAddOperands& operands, float* result) {
    const float a = operands.a;
    const float b = operands.b;
    const float c = operands.c;
    *result = a * b + c;
}

TRIMD_FAST_FP_END

TRIMD_PRECISE_FP_BEGIN
TRIMD_FAST_FP_BEGIN

void fastInsidePreciseMultiplyAdd(const MultiplyAddOperands& operands, float* result) {
    const float a = operands.a;
    const float b = operands.b;
    const float c = operands.c;
    *result = a * b + c;
}

TRIMD_FAST_FP_END

void preciseAfterFastMultiplyAdd(const MultiplyAddOperands& operands, float* result) {
    const float a = operands.a;
    const float b = operands.b;
    const float c = operands.c;
    *result = a * b + c;
}

TRIMD_PRECISE_FP_END

#endif  // TRIMD_TEST_NESTED_REGIONS

}  // namespace

// Clang's -ffp-contract=fast disregards pragmas by its documentation, so a TU built with it cannot pass this pin; an
// x87 evaluation gives the fused sum without contracting, so there the pin asserts one of the two roundings.
TEST(FPModel, PreciseNeverContracts) {
    const MultiplyAddOperands operands = splittingOperands();
    float results[3];
    std::size_t count = {};
    preciseMultiplyAdd(operands, &results[count++]);
#if TRIMD_TEST_NESTED_REGIONS
    preciseInsideFastMultiplyAdd(operands, &results[count++]);
    preciseAfterFastMultiplyAdd(operands, &results[count++]);
#endif
    for (std::size_t i = 0ul; i < count; ++i) {
        const float result = results[i];
#if FLT_EVAL_METHOD == 0
        EXPECT_EQ(result, unfused);
#else
        EXPECT_TRUE(result == fused || result == unfused);
#endif
    }
}

// A finite-math model folds the comparison to false.
TEST(FPModel, FastKeepsNaNSemantics) {
    // From bits read at run time: a finite-math command line gives a NaN constant of the TU no value.
    const volatile std::uint32_t quietNaN = 0x7fc00000u;
    const std::uint32_t bits = quietNaN;
    float value = {};
    std::memcpy(&value, &bits, sizeof(value));
    const volatile float nan = value;
    EXPECT_TRUE(fastIsNaN(nan));
}

// Contraction needs the regions on (TRIMD_FP_REGIONS_AVAILABLE), a fused multiply-add in the ISA (x86 only under
// TRIMD_ENABLE_FMA, every AArch64 build but MSVC's, whose ARM64 target is in no cell that could measure it) and an
// optimizing build (no compiler contracts at -O0 or /Od), and neither TRIMD_TEST_FAST_SCALAR_UNFUSED nor an x87
// evaluation; elsewhere a Fast region can only yield one of the two roundings, so that is all the pin asserts there.
TEST(FPModel, FastContractsWhereTheISAFuses) {
    const MultiplyAddOperands operands = splittingOperands();
    float results[3];
    std::size_t count = {};
    fastMultiplyAdd(operands, &results[count++]);
#if TRIMD_TEST_NESTED_REGIONS
    fastInsidePreciseMultiplyAdd(operands, &results[count++]);
    fastAfterPreciseMultiplyAdd(operands, &results[count++]);
#endif
    for (std::size_t i = 0ul; i < count; ++i) {
        const float result = results[i];
#if defined(TRIMD_FP_REGIONS_AVAILABLE) && !defined(TRIMD_HAS_X87_FLOAT_MATH) &&                                                 \
    (defined(__FMA__) || defined(__ARM_FEATURE_FMA) ||                                                                           \
     (defined(_MSC_VER) && defined(__AVX2__) && !defined(TRIMD_TEST_FAST_SCALAR_UNFUSED))) &&                                    \
    (defined(__OPTIMIZE__) || (defined(_MSC_VER) && defined(NDEBUG)))
        EXPECT_EQ(result, fused);
#else
        EXPECT_TRUE(result == fused || result == unfused);
#endif
    }
}

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP
