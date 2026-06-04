// Copyright Epic Games, Inc. All Rights Reserved.

#include "CascadeVertexFactoriesModule.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FCascadeVertexFactoriesModule : public ICascadeVertexFactoriesModule
{
public:
	virtual void StartupModule() override
	{
		// Maps virtual shader source directory /Plugin/FX/Cascade to the plugin's actual Shaders directory
		// so the GPU sprite / tile simulation / curve injection / sort key gen shaders that we moved out
		// of Engine/Shaders/Private can be located by the shader compiler.
		const FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("Cascade"))->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/FX/Cascade"), PluginShaderDir);
	}

	virtual void ShutdownModule() override
	{}
};

IMPLEMENT_MODULE(FCascadeVertexFactoriesModule, CascadeVertexFactories);
