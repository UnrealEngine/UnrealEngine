// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderCompilerCore.h"

const FGuid UE_SHADER_CACHE_VERSION{"20CF3B36-EC96-4437-AD0C-11832EFB326C"};

bool FShaderCompilerInput::DumpDebugInfoEnabled() const 
{
	return DumpDebugInfoPath != TEXT("") && IFileManager::Get().DirectoryExists(*DumpDebugInfoPath);
}