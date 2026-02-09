// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalCompiledShaderKey.h: Metal RHI Compiled Shader Key.
=============================================================================*/

#pragma once

#include "HAL/Platform.h"
#include "Templates/TypeHash.h"

struct FMetalCompiledShaderKey
{
	FMetalCompiledShaderKey(uint32 CodeSize, uint32 CodeCRC, bool bIsExtendedBytecode = false)
	{
		Hash = HashCombine(HashCombine(GetTypeHash(CodeSize), GetTypeHash(CodeCRC)), bIsExtendedBytecode);
	}

	friend bool operator ==(const FMetalCompiledShaderKey& A, const FMetalCompiledShaderKey& B)
	{
		return A.Hash == B.Hash;
	}

	friend uint32 GetTypeHash(const FMetalCompiledShaderKey &Key)
	{
		return Key.Hash;
	}

	uint32 Hash;
};
