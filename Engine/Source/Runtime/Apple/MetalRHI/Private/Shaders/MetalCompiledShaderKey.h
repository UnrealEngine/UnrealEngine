// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalCompiledShaderKey.h: Metal RHI Compiled Shader Key.
=============================================================================*/

#pragma once

#include "HAL/Platform.h"
#include "Templates/TypeHash.h"

struct FMetalCompiledShaderKey
{
	FMetalCompiledShaderKey(uint32 InCodeSize, uint32 InCodeCRC)
		: CodeSize(InCodeSize)
		, CodeCRC(InCodeCRC)
	{
		// VOID
	}

	friend bool operator ==(const FMetalCompiledShaderKey& A, const FMetalCompiledShaderKey& B)
	{
		return A.CodeSize == B.CodeSize && A.CodeCRC == B.CodeCRC;
	}

	friend uint32 GetTypeHash(const FMetalCompiledShaderKey &Key)
	{
		return HashCombine(HashCombine(GetTypeHash(Key.CodeSize), GetTypeHash(Key.CodeCRC)));
	}

	uint32 CodeSize;
	uint32 CodeCRC;
};
