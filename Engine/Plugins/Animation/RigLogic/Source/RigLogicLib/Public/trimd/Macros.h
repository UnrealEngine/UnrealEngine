// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if !defined(FORCE_INLINE)
    #if defined(_MSC_VER)
        #define FORCE_INLINE __forceinline
    #else
        #define FORCE_INLINE inline __attribute__((always_inline))
    #endif
#endif

// TRIMD_FAST_FP_BEGIN/END narrow `/fp:fast`-equivalent FP-model semantics to a
// specific lexical region (typically a kernel function template). The region
// gains permission to fuse `a*b + c` into FMA, reassociate FP expressions, and
// drop denormal/NaN guarantees. Surrounding code in the same TU keeps the
// compiler's default strict FP model - useful when only the SIMD hot loop wants
// the relaxation. Opt-in via TRIMD_ENABLE_FAST_FP (no-op otherwise).
//
// Note: the ISA enable (`/arch:AVX2` for FMA intrinsics on MSVC) is orthogonal
// and must still be set per-TU. These macros only affect FP model, not codegen
// target capability.
#if !defined(TRIMD_FAST_FP_BEGIN)
    #if defined(TRIMD_ENABLE_FAST_FP)
        #if defined(_MSC_VER)
            // MSVC: float_control(precise, off) enables fast-FP semantics (reassoc,
            // denormal flush, no NaN guarantee) BUT it does not by itself enable
            // mul-add contraction into FMA. The separate fp_contract pragma controls
            // that. We need both for `sum += a*b` to fuse into vfmadd231ps.
            #define TRIMD_FAST_FP_BEGIN __pragma(float_control(precise, off, push)) __pragma(fp_contract(on))
            #define TRIMD_FAST_FP_END __pragma(fp_contract(off)) __pragma(float_control(pop))
        #elif defined(__clang__)
            // Clang's `fp contract(fast)` is the narrow option - just enables FMA
            // contraction without the rest of fast-math. The pragma applies at file,
            // namespace, or compound-statement scope; on END we restore the default
            // (`on`) so the relaxation stays scoped to the wrapped region.
            #define TRIMD_FAST_FP_BEGIN _Pragma("clang fp contract(fast)")
            #define TRIMD_FAST_FP_END _Pragma("clang fp contract(on)")
        #elif defined(__GNUC__)
            #define TRIMD_FAST_FP_BEGIN _Pragma("GCC push_options") _Pragma("GCC optimize(\"fast-math\")")
            #define TRIMD_FAST_FP_END _Pragma("GCC pop_options")
        #else
            #define TRIMD_FAST_FP_BEGIN
            #define TRIMD_FAST_FP_END
        #endif
    #else
        #define TRIMD_FAST_FP_BEGIN
        #define TRIMD_FAST_FP_END
    #endif  // TRIMD_ENABLE_FAST_FP
#endif
