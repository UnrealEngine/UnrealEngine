// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <dna3/Defs.h>

// The build system defines DNA3TOOLS_BUILD_SHARED while building a shared
// dna3tools, and propagates DNA3TOOLS_SHARED to consumers linking one.
#if defined(DNA3TOOLS_BUILD_SHARED)
    #define DNA3TOOLS_API DLL_EXPORT
#elif defined(DNA3TOOLS_SHARED)
    #define DNA3TOOLS_API DLL_IMPORT
#else
    #define DNA3TOOLS_API
#endif

// An exported class-template instantiation spells all three halves - the
// extern declaration, the definition, and every member declaration - and
// the DLL_ATTRIBUTE_* facts decide which carry DNA3TOOLS_API.
#if DLL_ATTRIBUTE_IS_VISIBILITY || (defined(DNA3TOOLS_SHARED) && !defined(DNA3TOOLS_BUILD_SHARED))
    #define DNA3TOOLS_API_TEMPLATE_DECL DNA3TOOLS_API
#else
    #define DNA3TOOLS_API_TEMPLATE_DECL
#endif

#if DLL_ATTRIBUTE_ON_INSTANTIATION
    #define DNA3TOOLS_API_TEMPLATE_CLASS_DEFN DNA3TOOLS_API
#else
    #define DNA3TOOLS_API_TEMPLATE_CLASS_DEFN
#endif

#if DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER && defined(DNA3TOOLS_BUILD_SHARED)
    #define DNA3TOOLS_API_TEMPLATE_MEMBER DNA3TOOLS_API
#else
    #define DNA3TOOLS_API_TEMPLATE_MEMBER
#endif
