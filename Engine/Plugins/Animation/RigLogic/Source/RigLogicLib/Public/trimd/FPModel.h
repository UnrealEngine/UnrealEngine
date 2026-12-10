// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trimd/Macros.h"

// TRIMD_FP_REGIONS_AVAILABLE is defined where the regions are on, for the Precise and the Fast pair alike: the TU opts
// in with TRIMD_ENABLE_FP_REGIONS and the compiler has them (TRIMD_HAS_FP_REGIONS). The opt-in is read at this header's
// first inclusion, which the ISA headers perform, so a TU defines it before its first ISA header include
// (trimd/Platform.h and trimd/Macros.h may come earlier). Where the regions are off, both pairs below are empty and
// every function follows its TU's command line, so each TU has the one floating-point model its flags state and a Fast
// or Precise request makes no difference. The contraction of a Fast region needs a fused multiply-add in the ISA, from
// the FMA feature of the TU's target region or its `-mfma` / `/arch:AVX2` command line, so a consumer selecting the
// Fast arm at runtime checks CPUFeatures::FMA3 (x86) or CPUFeatures::FMA (ARM) first or falls back to Precise.
#if defined(TRIMD_ENABLE_FP_REGIONS) && defined(TRIMD_HAS_FP_REGIONS) && !defined(TRIMD_FP_REGIONS_AVAILABLE)
    #define TRIMD_FP_REGIONS_AVAILABLE
#endif

// TRIMD_FAST_FP_BEGIN/END and TRIMD_PRECISE_FP_BEGIN/END pin one floating-point model on a lexical
// region (typically a kernel function template); a TU that writes a pair ahead of the ISA headers,
// as a target-region TU does, includes this header itself. Fast permits contracting `a * b + c`
// into a fused multiply-add wherever the target ISA has one and relaxes nothing else; Precise
// forbids contraction as well, so its results are bit-reproducible across builds; neither
// reassociates, assumes finite math or approximates, whatever the TU's command line says, except
// under Clang's -ffp-contract=fast, below. The processor's floating-point environment (rounding mode,
// flush-to-zero, denormals-are-zero, which a -ffast-math link sets at start-up) is the process's
// and no region's. Both pairs are true push/pop, END restoring the model in effect before BEGIN, so
// they nest either way round and the code after a region is compiled as the code before it. The
// exception is a Clang without the float_control stack (TRIMD_CLANG_FLOAT_CONTROL 0), which pins
// the model from BEGIN on: END restores nothing there, a region lasts until the next BEGIN or the
// end of the TU, regions do not nest, and neither pair switches off a -ffast-math command line. A
// region governs the code it owns, which differs per compiler (measured with the FPModel test's
// operands): GCC and MSVC own the functions defined inside the region, Clang the arithmetic
// written inside it: a statement's own `a * b + c` on every version, the arithmetic of the
// functions defined inside it (TRiMD's operators) from Clang 13. Inline functions defined in
// headers before the region (TRiMD's operators, std::isnan) keep the TU's model on Clang, on MSVC
// contract only where both the TU's flags and the region permit it, and on GCC keep what the front
// end folded at parse time; a consumer that wants TRiMD's operators governed by the region includes
// TRiMD's headers for the first time inside it. 32-bit x86 MSVC under /arch:SSE2 evaluates a
// returned float expression on x87, which keeps the product at the register's precision under
// either model and which a kernel avoids by storing its result.
// -ffp-contract=fast disregards the pragmas on every Clang, and no predefined macro reveals it
// (-ffp-contract=fast-honor-pragmas, from Clang 18, keeps them); -ffast-math implies it and, with no
// fast flag withdrawn, is seen through __FAST_MATH__, and there an x86 Clang with the float_control
// stack keeps a Precise region uncontracted all the same. Under a global /fp:strict an MSVC from VS 2026 (1950) contracts a Fast
// region's intrinsic pairs and not its scalar code.
#if !defined(TRIMD_FAST_FP_BEGIN)
    #if defined(TRIMD_FP_REGIONS_AVAILABLE)
        #if defined(__clang__)
            #if TRIMD_CLANG_FAST_MATH_FLOAT_CONTROL
                // `except, off` ends an enclosing Precise region's constrained operations, which never contract.
                #define TRIMD_FAST_FP_BEGIN                                                                                      \
                    _Pragma("float_control(precise, on, push)") _Pragma("clang fp contract(fast)")                               \
                        _Pragma("float_control(except, off)")
                #define TRIMD_FAST_FP_END _Pragma("float_control(pop)")
            #elif TRIMD_CLANG_FLOAT_CONTROL
                #define TRIMD_FAST_FP_BEGIN _Pragma("float_control(precise, on, push)") _Pragma("clang fp contract(fast)")
                #define TRIMD_FAST_FP_END _Pragma("float_control(pop)")
            #elif TRIMD_CLANG_AT_LEAST(12, 13000000)
                #define TRIMD_FAST_FP_BEGIN _Pragma("clang fp contract(fast)")
                #define TRIMD_FAST_FP_END
            #else
                // `fast` only flags the separate multiply and add as contractable, and LLVM before 12 forms the
                // AArch64 fused ops of a -O3 build in its MachineCombiner, which fuses flagged pairs only under
                // a TU-wide -ffp-contract=fast. `on` emits the fused form per statement (llvm.fmuladd), which
                // every level lowers to the ISA's FMA; across statements nothing contracts on these versions.
                #define TRIMD_FAST_FP_BEGIN _Pragma("clang fp contract(on)")
                #define TRIMD_FAST_FP_END
            #endif
        #elif defined(_MSC_VER)
            #define TRIMD_FAST_FP_BEGIN __pragma(float_control(precise, on, push)) __pragma(fp_contract(on))
            #define TRIMD_FAST_FP_END __pragma(float_control(pop))
        #elif defined(__GNUC__)
            // These two undo exactly the result-changing relaxations of -ffast-math (reassociation,
            // reciprocal, signed zeros, trapping, finite math) and leave math-errno and excess precision alone.
            #define TRIMD_FAST_FP_BEGIN                                                                                          \
                _Pragma("GCC push_options")                                                                                      \
                    _Pragma("GCC optimize(\"no-unsafe-math-optimizations\",\"no-finite-math-only\",\"fp-contract=fast\")")
            #define TRIMD_FAST_FP_END _Pragma("GCC pop_options")
        #endif
    #else
        #define TRIMD_FAST_FP_BEGIN
        #define TRIMD_FAST_FP_END
    #endif  // TRIMD_FP_REGIONS_AVAILABLE
#endif

#if !defined(TRIMD_PRECISE_FP_BEGIN)
    #if defined(TRIMD_FP_REGIONS_AVAILABLE)
        #if defined(__clang__)
            // `precise, on` leaves within-statement contraction on, hence the explicit `contract(off)`.
            #if TRIMD_CLANG_FAST_MATH_FLOAT_CONTROL
                // Under -ffast-math the back end fuses a multiply and an add whatever `contract(off)` says.
                // `except, on` compiles the region's arithmetic as constrained operations, which the x86 back end
                // never fuses (AArch64's does); they also neither auto-vectorize nor fold, so a command line without
                // -ffast-math, where `contract(off)` holds, keeps the plain form.
                #define TRIMD_PRECISE_FP_BEGIN                                                                                   \
                    _Pragma("float_control(precise, on, push)") _Pragma("clang fp contract(off)")                                \
                        _Pragma("float_control(except, on)")
                #define TRIMD_PRECISE_FP_END _Pragma("float_control(pop)")
            #elif TRIMD_CLANG_FLOAT_CONTROL
                #define TRIMD_PRECISE_FP_BEGIN _Pragma("float_control(precise, on, push)") _Pragma("clang fp contract(off)")
                #define TRIMD_PRECISE_FP_END _Pragma("float_control(pop)")
            #elif TRIMD_CLANG_AT_LEAST(11, 12050000)
                #define TRIMD_PRECISE_FP_BEGIN _Pragma("clang fp contract(off) reassociate(off)")
                #define TRIMD_PRECISE_FP_END
            #else
                #define TRIMD_PRECISE_FP_BEGIN _Pragma("clang fp contract(off)")
                #define TRIMD_PRECISE_FP_END
            #endif
        #elif defined(_MSC_VER)
            #define TRIMD_PRECISE_FP_BEGIN __pragma(float_control(precise, on, push)) __pragma(fp_contract(off))
            #define TRIMD_PRECISE_FP_END __pragma(float_control(pop))
        #elif defined(__GNUC__)
            #define TRIMD_PRECISE_FP_BEGIN                                                                                       \
                _Pragma("GCC push_options")                                                                                      \
                    _Pragma("GCC optimize(\"no-unsafe-math-optimizations\",\"no-finite-math-only\",\"fp-contract=off\")")
            #define TRIMD_PRECISE_FP_END _Pragma("GCC pop_options")
        #endif
    #else
        #define TRIMD_PRECISE_FP_BEGIN
        #define TRIMD_PRECISE_FP_END
    #endif  // TRIMD_FP_REGIONS_AVAILABLE
#endif
