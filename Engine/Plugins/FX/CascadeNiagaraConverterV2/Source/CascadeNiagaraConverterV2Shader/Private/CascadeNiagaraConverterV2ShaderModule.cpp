// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FCascadeNiagaraConverterV2ShaderModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		const FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("CascadeNiagaraConverterV2"))->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/FX/CascadeNiagaraConverterV2"), PluginShaderDir);
	}
};

IMPLEMENT_MODULE(FCascadeNiagaraConverterV2ShaderModule, CascadeNiagaraConverterV2Shader)
