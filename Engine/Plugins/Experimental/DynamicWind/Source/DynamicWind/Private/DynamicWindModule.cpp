// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include <Interfaces/IPluginManager.h>
#include "Misc/Paths.h"
#include "ShaderCore.h"
#include "DynamicWindDebugView.h"

#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "DynamicWindMeshBoneDataCompiler.h"
#endif

#define LOCTEXT_NAMESPACE "DynamicWind"

class FDynamicWindModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FDynamicWindModule::OnPostEngineInit);
		FCoreDelegates::OnEnginePreExit.AddRaw(this, &FDynamicWindModule::OnEnginePreExit);

		const FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("DynamicWind"))->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/DynamicWind"), PluginShaderDir);
		AddShaderSourceSharedVirtualDirectory(TEXT("/Plugin/DynamicWind/Shared/"));
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnEnginePreExit.RemoveAll(this);
		FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
	}

private:
	void OnPostEngineInit()
	{
#if WITH_EDITOR
		FAssetCompilingManager::Get().RegisterManager(&FDynamicWindMeshBoneDataCompilingManager::Get());
#endif
#if UE_ENABLE_DEBUG_DRAWING
		FDynamicWindDebugViewExtension::Init();
#endif
	}

	void OnEnginePreExit()
	{
#if WITH_EDITOR
		FAssetCompilingManager::Get().UnregisterManager(&FDynamicWindMeshBoneDataCompilingManager::Get());
#endif
#if UE_ENABLE_DEBUG_DRAWING
		FDynamicWindDebugViewExtension::Shutdown();
#endif
	}
};

IMPLEMENT_MODULE(FDynamicWindModule, DynamicWind);

#undef LOCTEXT_NAMESPACE