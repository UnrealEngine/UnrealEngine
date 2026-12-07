// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// C4251 fires on an exported Proxy or Buffer<Proxy> instantiation whose
// GenerationGate member is header-only and needs no dll-interface.
#if !defined(DNA3_IGNORE_DLL_INTERFACE_PUSH)
    #if defined(_MSC_VER)
        #define DNA3_IGNORE_DLL_INTERFACE_PUSH __pragma(warning(push)) __pragma(warning(disable : 4251))
    #else
        #define DNA3_IGNORE_DLL_INTERFACE_PUSH
    #endif
#endif
#if !defined(DNA3_IGNORE_DLL_INTERFACE_POP)
    #if defined(_MSC_VER)
        #define DNA3_IGNORE_DLL_INTERFACE_POP __pragma(warning(pop))
    #else
        #define DNA3_IGNORE_DLL_INTERFACE_POP
    #endif
#endif
