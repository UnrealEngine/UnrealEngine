// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraShaderFileHash.h"
#include "ShaderCore.h"

namespace FNiagaraShaderFileHash
{
	FShaderHash GetShaderFileHash(const TCHAR* VirtualFilePath)
	{
		return ::GetShaderFileHashPlatformInvariant(VirtualFilePath);
	}
}
