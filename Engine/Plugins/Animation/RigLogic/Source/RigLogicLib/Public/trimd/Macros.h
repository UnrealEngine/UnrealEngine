// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if !defined(FORCE_INLINE)
    #if defined(_MSC_VER)
        #define FORCE_INLINE __forceinline
    #else
        #define FORCE_INLINE inline __attribute__((always_inline))
    #endif
#endif

// Written between the return type and the name of every function that returns a raw float or double defined by its
// bits or passed through unchanged: bitcast, the float forms of impl::negate and impl::abs, impl::copysign, a one-lane
// vector's value() and sum(). A 32-bit x86 call returns one in x87 ST(0), whose load quiets a signalling NaN, and MSVC
// inlines no FORCE_INLINE function under /Ob0 (its Debug default); __vectorcall returns it in XMM0, which needs SSE2,
// the set whose moves also carry a float or double parameter as its bits. Every other compiler inlines FORCE_INLINE at
// every optimization level.
#if !defined(TRIMD_VECTORCALL)
    #if defined(_MSC_VER) && !defined(__clang__) && defined(_M_IX86) && defined(_M_IX86_FP) && _M_IX86_FP >= 2
        #define TRIMD_VECTORCALL __vectorcall
    #else
        #define TRIMD_VECTORCALL
    #endif
#endif

// Written between a function name and its argument list, as in `min TRIMD_PREVENT_MACRO_SUBSTITUTION(a, b)`, keeps a
// function-like min / max macro (windows.h without NOMINMAX) from expanding while the call still finds the overload by
// argument-dependent lookup, which a parenthesized `(min)(a, b)` would not.
#if !defined(TRIMD_PREVENT_MACRO_SUBSTITUTION)
    #define TRIMD_PREVENT_MACRO_SUBSTITUTION
#endif

// Apple Clang's __clang_major__ runs ahead of the LLVM release it ships (12.0.0 = LLVM 10,
// 12.0.5 = 11, 13.0.0 = 12, 17.0.0 = 19), so its checks go through __apple_build_version__.
#if defined(__apple_build_version__)
    #define TRIMD_CLANG_AT_LEAST(llvmMajor, appleBuild) (__apple_build_version__ >= (appleBuild))
#elif defined(__clang__)
    #define TRIMD_CLANG_AT_LEAST(llvmMajor, appleBuild) (__clang_major__ >= (llvmMajor))
#endif

// Clang's float_control push/pop stack exists only where the target implements strict FP:
// x86 since clang 12, AArch64 since clang 18, never on 32-bit ARM. Elsewhere the pragma is
// rejected under -Wignored-pragmas and nothing can restore the ambient state at END.
// AArch64 is tested first because ARM64EC also defines the x86-64 compatibility macros.
// TRIMD_CLANG_FAST_MATH_FLOAT_CONTROL is that stack on x86 under a -ffast-math command line with no fast flag
// withdrawn (__FAST_MATH__), where a region's contraction pragma alone does not hold.
#if defined(__clang__)
    #if defined(__aarch64__) || defined(_M_ARM64) || defined(_M_ARM64EC)
        #define TRIMD_CLANG_FLOAT_CONTROL TRIMD_CLANG_AT_LEAST(18, 17000000)
        #define TRIMD_CLANG_FAST_MATH_FLOAT_CONTROL 0
    #elif defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
        #define TRIMD_CLANG_FLOAT_CONTROL TRIMD_CLANG_AT_LEAST(12, 13000000)
        #if defined(__FAST_MATH__)
            #define TRIMD_CLANG_FAST_MATH_FLOAT_CONTROL TRIMD_CLANG_FLOAT_CONTROL
        #else
            #define TRIMD_CLANG_FAST_MATH_FLOAT_CONTROL 0
        #endif
    #else
        #define TRIMD_CLANG_FLOAT_CONTROL 0
        #define TRIMD_CLANG_FAST_MATH_FLOAT_CONTROL 0
    #endif
#endif

// TRIMD_HAS_X87_FLOAT_MATH: the command line's scalar float math is x87, in whole or in part: 32-bit cl below
// /arch:SSE2; GCC or Clang without __SSE2_MATH__, which GCC's -m32 leaves undefined under -msse2 until -mfpmath=sse and
// its -mfpmath=387 undefines on x86-64; GCC's -mfpmath=both, which keeps the macro and states no evaluation method.
#if defined(_MSC_VER)
    #if defined(_M_IX86) && !defined(__SSE2__) && !(defined(_M_IX86_FP) && _M_IX86_FP >= 2)
        #define TRIMD_HAS_X87_FLOAT_MATH 1
    #endif
#elif defined(__i386__) || defined(__x86_64__)
    #if !defined(__SSE2_MATH__) || (!defined(__clang__) && defined(__FLT_EVAL_METHOD__) && __FLT_EVAL_METHOD__ != 0)
        #define TRIMD_HAS_X87_FLOAT_MATH 1
    #endif
#endif

// TRIMD_HAS_FP_REGIONS: the compiler compiles the code a lexical region owns under the floating-point model the region
// states: GCC, Clang and MSVC from VS 2022 (1930). An MSVC before that contracts nothing under a stated
// float_control(precise), carries no fp_contract on its float_control stack and compiles a template instantiation
// under the fp_contract setting at the end of the TU.
#if defined(__clang__) || defined(__GNUC__) || (defined(_MSC_VER) && _MSC_VER >= 1930)
    #define TRIMD_HAS_FP_REGIONS 1
#endif

// VS 2019's x64 cl miscompiles the integer AND, OR or XOR of two broadcast floats or doubles: it emits one scalar
// operation on the general registers of the XMM registers' numbers (and esp,esi for xmm4 and xmm6), so the result is the
// first operand, or the stack pointer is lost. There every x86 vector's &, | and ^ are a form it compiles, each inside
// its own tier: the float one at 128 and 256 bits, and at 512, where the float one is AVX-512DQ, the integer one under an
// all-ones mask, which emits the unmasked instruction.
#if defined(_M_X64) && !defined(__clang__) && defined(_MSC_VER) && _MSC_VER >= 1920 && _MSC_VER < 1930
    #define TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS 1
#endif

// VS2015's x64 cl miscompiles 256-bit code in a TU without /arch:AVX at /O1, /O2 and /Ox: beside legacy encodings it
// emits every VEX movhlps and movlhps without its ModRM byte, which faults, and places vzeroupper ahead of a read of a
// live upper half, which reads zero (VS 2017 before 15.9 is unmeasured and held alike). There a declared AVX or AVX512
// tier is refused in a TU whose command line has no AVX, and the features declared with it go with it.
#if defined(_M_X64) && !defined(__clang__) && defined(_MSC_VER) && _MSC_VER >= 1900 && _MSC_VER < 1916
    #define TRIMD_HAS_MISCOMPILED_AVX_WITHOUT_ARCH 1
#endif

// TRIMD_IGNORE_<WARNING>_PUSH/_POP silence one warning family on a lexical region: a true push/pop pair
// under the compiler that knows the warning, nothing elsewhere; pairs nest.
#if !defined(TRIMD_IGNORE_OLD_STYLE_CAST_PUSH)
    #if defined(__clang__) || defined(__GNUC__)
        #define TRIMD_IGNORE_OLD_STYLE_CAST_PUSH                                                                                 \
            _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wold-style-cast\"")
        #define TRIMD_IGNORE_OLD_STYLE_CAST_POP _Pragma("GCC diagnostic pop")
    #else
        #define TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        #define TRIMD_IGNORE_OLD_STYLE_CAST_POP
    #endif
#endif

#if !defined(TRIMD_IGNORE_USELESS_CAST_PUSH)
    #if !defined(__clang__) && defined(__GNUC__)
        #define TRIMD_IGNORE_USELESS_CAST_PUSH _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wuseless-cast\"")
        #define TRIMD_IGNORE_USELESS_CAST_POP _Pragma("GCC diagnostic pop")
    #else
        #define TRIMD_IGNORE_USELESS_CAST_PUSH
        #define TRIMD_IGNORE_USELESS_CAST_POP
    #endif
#endif

#if !defined(TRIMD_IGNORE_MACRO_REDEFINITION_PUSH)
    #if defined(_MSC_VER)
        #define TRIMD_IGNORE_MACRO_REDEFINITION_PUSH __pragma(warning(push)) __pragma(warning(disable : 4005))
        #define TRIMD_IGNORE_MACRO_REDEFINITION_POP __pragma(warning(pop))
    #else
        #define TRIMD_IGNORE_MACRO_REDEFINITION_PUSH
        #define TRIMD_IGNORE_MACRO_REDEFINITION_POP
    #endif
#endif

#if !defined(TRIMD_IGNORE_STDLIB_WARNINGS_PUSH)
    #if defined(_MSC_VER)
        #define TRIMD_IGNORE_STDLIB_WARNINGS_PUSH __pragma(warning(push)) __pragma(warning(disable : 4365 4987))
        #define TRIMD_IGNORE_STDLIB_WARNINGS_POP __pragma(warning(pop))
    #else
        #define TRIMD_IGNORE_STDLIB_WARNINGS_PUSH
        #define TRIMD_IGNORE_STDLIB_WARNINGS_POP
    #endif
#endif

#if !defined(TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH)
    #if defined(__clang__)
        #define TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH                                                                            \
            _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wglobal-constructors\"")
        #define TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP _Pragma("clang diagnostic pop")
    #else
        #define TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH
        #define TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP
    #endif
#endif

#if !defined(TRIMD_IGNORE_SIGN_CONVERSION_PUSH)
    #if defined(__clang__) || defined(__GNUC__)
        #define TRIMD_IGNORE_SIGN_CONVERSION_PUSH                                                                                \
            _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wsign-conversion\"")
        #define TRIMD_IGNORE_SIGN_CONVERSION_POP _Pragma("GCC diagnostic pop")
    #else
        #define TRIMD_IGNORE_SIGN_CONVERSION_PUSH
        #define TRIMD_IGNORE_SIGN_CONVERSION_POP
    #endif
#endif

// VS2017's C4310: its zmmintrin.h spells every unmasked 8-lane intrinsic as the masked form under (__mmask8)_MM_K0_REG,
// a 16-bit all-ones constant, so the truncating cast is the toolset's and each AVX-512 double or 64-bit call expands it.
#if !defined(TRIMD_IGNORE_TRUNCATED_CONSTANT_PUSH)
    #if defined(_MSC_VER) && !defined(__clang__) && _MSC_VER >= 1910 && _MSC_VER < 1920
        #define TRIMD_IGNORE_TRUNCATED_CONSTANT_PUSH __pragma(warning(push)) __pragma(warning(disable : 4310))
        #define TRIMD_IGNORE_TRUNCATED_CONSTANT_POP __pragma(warning(pop))
    #else
        #define TRIMD_IGNORE_TRUNCATED_CONSTANT_PUSH
        #define TRIMD_IGNORE_TRUNCATED_CONSTANT_POP
    #endif
#endif

// VS2015's C4752: an AVX intrinsic in a TU without /arch:AVX, which a target region does on purpose.
#if !defined(TRIMD_IGNORE_AVX_WITHOUT_ARCH_PUSH)
    #if defined(_MSC_VER) && !defined(__clang__)
        #define TRIMD_IGNORE_AVX_WITHOUT_ARCH_PUSH __pragma(warning(push)) __pragma(warning(disable : 4752))
        #define TRIMD_IGNORE_AVX_WITHOUT_ARCH_POP __pragma(warning(pop))
    #else
        #define TRIMD_IGNORE_AVX_WITHOUT_ARCH_PUSH
        #define TRIMD_IGNORE_AVX_WITHOUT_ARCH_POP
    #endif
#endif
