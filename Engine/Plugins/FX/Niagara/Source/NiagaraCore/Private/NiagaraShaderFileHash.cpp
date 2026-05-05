// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraShaderFileHash.h"
#include "ShaderCore.h"

namespace FNiagaraShaderFileHash
{
	FSHAHash GetShaderFileHash(const TCHAR* VirtualFilePath)
	{
		return ::GetShaderFileHashPlatformInvariant(VirtualFilePath);
	}
}
