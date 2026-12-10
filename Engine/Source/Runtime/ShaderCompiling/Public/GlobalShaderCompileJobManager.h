// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderCompileJobManager.h"

#define UE_API SHADERCOMPILING_API

#if WITH_EDITOR

// The manager of a process that compiles global shaders only: finished jobs go into the global shader map.
class FGlobalShaderCompileJobManager final : public FShaderCompileJobManager
{
public:
	UE_API virtual ~FGlobalShaderCompileJobManager() override;

protected:
	UE_API virtual void ProcessCompiledShaderMaps(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps, float TimeBudget) override;
};

#endif // WITH_EDITOR

#undef UE_API
