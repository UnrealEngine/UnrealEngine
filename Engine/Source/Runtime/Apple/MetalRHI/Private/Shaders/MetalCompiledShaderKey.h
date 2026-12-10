// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCompiledShaderKey.h: Metal RHI Compiled Shader Key.
=============================================================================*/

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Hash/CityHash.h"
#include "MetalRHIPrivate.h"
#include "RHIDefinitions.h"
#include "Templates/TypeHash.h"

/** 64-bit hash of a specialization constant set, used to tell specialized variants apart. Returns 0 for an empty (unspecialized) set. */
[[nodiscard]] inline uint64 GetMetalSpecializationConstantsHash(const FSpecializationContainerType& SpecConstants)
{
	if (SpecConstants.IsEmpty())
	{
		return 0;
	}
	return CityHash64(reinterpret_cast<const char*>(SpecConstants.GetData()), static_cast<uint32>(SpecConstants.NumBytes()));
}

#if METAL_RHI_RAYTRACING
/** 64-bit case-sensitive hash of a Metal shader function name. */
[[nodiscard]] inline uint64 GetMetalFunctionNameHash(const FString& FunctionName)
{
	return CityHash64(reinterpret_cast<const char*>(*FunctionName), static_cast<uint32>(FunctionName.Len() * sizeof(TCHAR)));
}
#endif

// Fields only some features need are compiled out when the feature is, keeping the key small and the compare short.
struct FMetalCompiledShaderKey
{
	FMetalCompiledShaderKey(uint32 InCodeSize, uint32 InCodeCRC, uint64 InLibrarySeed, uint64 InSpecConstHash)
		: LibrarySeed(InLibrarySeed)
		, SpecConstHash(InSpecConstHash)
		, CodeSize(InCodeSize)
		, CodeCRC(InCodeCRC)
	{
	}

	friend bool operator ==(const FMetalCompiledShaderKey& A, const FMetalCompiledShaderKey& B)
	{
		return A.CodeSize == B.CodeSize
			&& A.CodeCRC == B.CodeCRC
			&& A.SpecConstHash == B.SpecConstHash
			&& A.LibrarySeed == B.LibrarySeed
#if METAL_RHI_RAYTRACING
			&& A.FunctionNameHash == B.FunctionNameHash
			&& A.bIsExtendedBytecode == B.bIsExtendedBytecode
#endif
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
			&& A.LibraryFunctionIndex == B.LibraryFunctionIndex
#endif
			;
	}

	friend uint32 GetTypeHash(const FMetalCompiledShaderKey& Key)
	{
		return HashCombineFast(GetTypeHash(Key.CodeSize), GetTypeHash(Key.CodeCRC), GetTypeHash(Key.LibrarySeed), GetTypeHash(Key.SpecConstHash)
#if METAL_RHI_RAYTRACING
			, GetTypeHash(Key.FunctionNameHash), (uint32)Key.bIsExtendedBytecode
#endif
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
			, (uint32)Key.LibraryFunctionIndex
#endif
			);
	}

	// Field order gives the smallest key in every configuration: 24 bytes base, 32 with geometry shaders, 40 with ray tracing (with or without geometry shaders).
	// Prevent multiple FRHIShaderLibrary from sharing MTLLibrary & MTLFunction by keying on the LibrarySeed
	uint64 LibrarySeed;
	uint64 SpecConstHash;
	uint32 CodeSize;
	uint32 CodeCRC;
#if METAL_RHI_RAYTRACING
	// Ray tracing entry points from one .usf share a DXIL blob (same size and CRC), so the entry point name hash tells them apart.
	uint64 FunctionNameHash = 0;
	// Ray tracing hit group sub-shaders compiled from the extended code section.
	bool bIsExtendedBytecode = false;
#endif
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
	// Geometry shader emulation selects the object function by library index rather than by name.
	int32 LibraryFunctionIndex = -1;
#endif
};
