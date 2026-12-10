// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Auxiliary input for InlineDefinedInHeader.cpp. Not a test.

#pragma once

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#define FORCEINLINE __forceinline
#else
#define MODULE_API __attribute__((visibility("default")))
#define FORCEINLINE inline __attribute__((always_inline))
#endif

struct HeaderDefined
{
	// Declared inline here and defined further down this header, so every
	// consumer of the header has the body and the export is redundant.
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API inline void DefinedBelow();

	// Same, spelled the way the Engine spells it.
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API FORCEINLINE int AlsoDefinedBelow(int A);

	// Declared inline but defined in the source file that includes this header.
	// A consumer cannot see that body, so the export is needed.
	MODULE_API inline void DefinedInSource();

	// Plain out-of-line member: the export is needed.
	MODULE_API void OutOfLine();
};

inline void HeaderDefined::DefinedBelow() {}

FORCEINLINE int HeaderDefined::AlsoDefinedBelow(int A) { return A; }
