// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"
#include "IREEDriverRDGShadersLog.h"

DEFINE_LOG_CATEGORY(LogIREEDriverRDGShaders);

class FIREEDriverRDGShadersModule : public IModuleInterface
{
public:
	// Begin IModuleInterface
	virtual void StartupModule() override
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NNERuntimeIREE"));
		if (Plugin.IsValid())
		{
			const FString ShadersDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));

			AddShaderSourceDirectoryMapping(TEXT("/IREEDriverRDGShaders"), ShadersDir);
		}
		else
		{
			UE_LOG(LogIREEDriverRDGShaders, Warning, TEXT("Shaders directory not added. Failed to find IREEDriverRDG plugin"));
		}
	}

	virtual void ShutdownModule() override
	{

	}
};

IMPLEMENT_MODULE(FIREEDriverRDGShadersModule, IREEDriverRDGShaders);
