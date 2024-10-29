// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if defined(RL_AUTODETECT_SSE) && !defined(RL_BUILD_WITH_SSE)
    // Assume any x86 architecture we try to build on will support SSE
    #if defined(i386) || defined(__i386) || defined(__i386__) || defined(__IA32__) || defined(_M_IX86) || defined(__X86__) || \
    defined(_X86_) || defined(__THW_INTEL__) || defined(__I86__) || defined(__amd64__) || defined(__amd64) || \
    defined(__x86_64__) || defined(__x86_64) || defined(_M_X64) || defined(_M_AMD64)
        #define RL_BUILD_WITH_SSE 1
        #if defined(RL_AUTODETECT_HALF_FLOATS) && !defined(RL_USE_HALF_FLOATS)
            #if defined(__F16C__) || (defined(_MSC_VER) && (_MSC_VER >= 1700) && defined(__AVX__)) || \
            (defined(__INTEL_COMPILER) && defined(__AVX__))
                #define RL_USE_HALF_FLOATS 1
            #endif
        #endif  // RL_AUTODETECT_HALF_FLOATS
    #endif
#endif  // RL_AUTODETECT_SSE

#if defined(RL_AUTODETECT_NEON) && !defined(RL_BUILD_WITH_NEON)
    #if defined(__ARM_NEON)
        #define RL_BUILD_WITH_NEON 1
        #if defined(RL_AUTODETECT_HALF_FLOATS) && !defined(RL_USE_HALF_FLOATS)
            #if (defined(__GNUC__) && (defined(__arm__) || defined(__aarch64__))) || (defined(_MSC_VER) && defined(_M_ARM64))
                #define RL_USE_HALF_FLOATS 1
            #endif
        #endif  // RL_AUTODETECT_HALF_FLOATS
    #endif
#endif  // RL_AUTODETECT_NEON
