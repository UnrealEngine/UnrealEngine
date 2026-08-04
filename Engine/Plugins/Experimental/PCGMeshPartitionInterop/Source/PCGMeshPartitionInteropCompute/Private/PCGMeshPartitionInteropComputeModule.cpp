// Copyright Epic Games, Inc. All Rights Reserved.

#include "GlobalShader.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class FPCGMeshPartitionInteropComputeModule final : public IModuleInterface
{
public:
	//~ IModuleInterface implementation
#if WITH_EDITOR
	virtual void StartupModule() override;
#endif
	//~ End IModuleInterface implementation
};

#if WITH_EDITOR
void FPCGMeshPartitionInteropComputeModule::StartupModule()
{
	// Maps virtual shader source directory to the plugin's actual shaders directory.
	const FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("PCGMeshPartitionInterop"))->GetBaseDir(), TEXT("Shaders/Private"));
	AddShaderSourceDirectoryMapping(TEXT("/PCGMeshPartitionInteropShaders"), PluginShaderDir);
}
#endif

IMPLEMENT_MODULE(FPCGMeshPartitionInteropComputeModule, PCGMeshPartitionInteropCompute);
