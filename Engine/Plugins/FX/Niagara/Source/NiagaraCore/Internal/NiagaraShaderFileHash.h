// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Hash/ShaderHash.h"

namespace FNiagaraShaderFileHash
{
	NIAGARACORE_API FShaderHash GetShaderFileHash(const TCHAR* ShaderFilePath);
}
