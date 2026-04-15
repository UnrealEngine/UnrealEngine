// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/SecureHash.h"

namespace FNiagaraShaderFileHash
{
	NIAGARACORE_API FSHAHash GetShaderFileHash(const TCHAR* ShaderFilePath);
}
