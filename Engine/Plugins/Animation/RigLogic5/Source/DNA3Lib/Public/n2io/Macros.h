// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if !defined(N2IO_FORCE_INLINE)
    #if defined(_MSC_VER)
        #define N2IO_FORCE_INLINE __forceinline
    #else
        #define N2IO_FORCE_INLINE inline __attribute__((always_inline))
    #endif
#endif

#if !defined(N2IO_NO_INLINE)
    #if defined(_MSC_VER)
        #define N2IO_NO_INLINE __declspec(noinline) inline
    #else
        #define N2IO_NO_INLINE inline __attribute__((noinline))
    #endif
#endif

#if !defined(N2IO_ASSUME_TRUE)
    #if defined(_MSC_VER) && !defined(__clang__)
        #define N2IO_ASSUME_TRUE(condition) __assume(condition)
    #else
        #define N2IO_ASSUME_TRUE(condition)                                                                                      \
            do {                                                                                                                 \
                if (!(condition))                                                                                                \
                    __builtin_unreachable();                                                                                     \
            } while (0)
    #endif
#endif

#if !defined(N2IO_UNUSED)
    #define N2IO_UNUSED(x) static_cast<void>(x)
#endif

#if !defined(N2IO_TEMPLATE_KEYWORD)
    #if defined(_MSC_VER) && (_MSC_VER < 1911)
        #define N2IO_TEMPLATE_KEYWORD
    #else
        #define N2IO_TEMPLATE_KEYWORD template
    #endif
#endif

#if !defined(N2IO_IGNORE_USELESS_CAST_PUSH)
    #if !defined(__clang__) && defined(__GNUC__)
        #define N2IO_IGNORE_USELESS_CAST_PUSH _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wuseless-cast\"")
        #define N2IO_IGNORE_USELESS_CAST_POP _Pragma("GCC diagnostic pop")
    #else
        #define N2IO_IGNORE_USELESS_CAST_PUSH
        #define N2IO_IGNORE_USELESS_CAST_POP
    #endif
#endif

#if !defined(N2IO_IGNORE_STRINGOP_OVERFLOW_PUSH)
    #if !defined(__clang__) && defined(__GNUC__) && (__GNUC__ >= 7)
        #define N2IO_IGNORE_STRINGOP_OVERFLOW_PUSH                                                                               \
            _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wstringop-overflow\"")
        #define N2IO_IGNORE_STRINGOP_OVERFLOW_POP _Pragma("GCC diagnostic pop")
    #else
        #define N2IO_IGNORE_STRINGOP_OVERFLOW_PUSH
        #define N2IO_IGNORE_STRINGOP_OVERFLOW_POP
    #endif
#endif

#if !defined(N2IO_IGNORE_NULL_DEREFERENCE_PUSH)
    #if !defined(__clang__) && defined(__GNUC__)
        #define N2IO_IGNORE_NULL_DEREFERENCE_PUSH                                                                                \
            _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wnull-dereference\"")
        #define N2IO_IGNORE_NULL_DEREFERENCE_POP _Pragma("GCC diagnostic pop")
    #else
        #define N2IO_IGNORE_NULL_DEREFERENCE_PUSH
        #define N2IO_IGNORE_NULL_DEREFERENCE_POP
    #endif
#endif

#if !defined(N2IO_IGNORE_SUGGEST_NORETURN_PUSH)
    #if !defined(__clang__) && defined(__GNUC__)
        #define N2IO_IGNORE_SUGGEST_NORETURN_PUSH                                                                                \
            _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wsuggest-attribute=noreturn\"")
        #define N2IO_IGNORE_SUGGEST_NORETURN_POP _Pragma("GCC diagnostic pop")
    #else
        #define N2IO_IGNORE_SUGGEST_NORETURN_PUSH
        #define N2IO_IGNORE_SUGGEST_NORETURN_POP
    #endif
#endif

#if !defined(N2IO_IGNORE_WEAK_VTABLES_PUSH)
    #if defined(__clang__)
        #define N2IO_IGNORE_WEAK_VTABLES_PUSH                                                                                    \
            _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wweak-vtables\"")
        #define N2IO_IGNORE_WEAK_VTABLES_POP _Pragma("clang diagnostic pop")
    #else
        #define N2IO_IGNORE_WEAK_VTABLES_PUSH
        #define N2IO_IGNORE_WEAK_VTABLES_POP
    #endif
#endif

#if !defined(N2IO_IGNORE_DLL_INTERFACE_PUSH)
    #if defined(_MSC_VER)
        #define N2IO_IGNORE_DLL_INTERFACE_PUSH __pragma(warning(push)) __pragma(warning(disable : 4251))
        #define N2IO_IGNORE_DLL_INTERFACE_POP __pragma(warning(pop))
    #else
        #define N2IO_IGNORE_DLL_INTERFACE_PUSH
        #define N2IO_IGNORE_DLL_INTERFACE_POP
    #endif
#endif

#if !defined(N2IO_IGNORE_STDLIB_WARNINGS_PUSH)
    #if defined(_MSC_VER)
        // MSVC v140 does not recognize _Pragma, only works with __pragma
        #define N2IO_IGNORE_STDLIB_WARNINGS_PUSH __pragma(warning(push)) __pragma(warning(disable : 4061 4365 4987))
        #define N2IO_IGNORE_STDLIB_WARNINGS_POP __pragma(warning(pop))
    #else
        #define N2IO_IGNORE_STDLIB_WARNINGS_PUSH
        #define N2IO_IGNORE_STDLIB_WARNINGS_POP
    #endif
#endif
