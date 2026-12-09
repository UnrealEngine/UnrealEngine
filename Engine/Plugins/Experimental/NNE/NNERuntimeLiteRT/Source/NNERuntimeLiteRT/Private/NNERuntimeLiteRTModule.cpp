// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTModule.h"

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"
#include "NNERuntimeLiteRTLog.h"

#if WITH_NNE_RUNTIME_LITERT
#if !defined(LITERT_SHAREDLIB_PATH)
#error "WITH_NNE_RUNTIME_LITERT=1 requires LITERT_SHAREDLIB_PATH - coupled in the platform's NNELiteRT Build.cs."
#endif

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "NNE.h"
#include "NNERuntimeLiteRT.h"
#include "NNERuntimeLiteRTEnvironment.h"
#include "NNERuntimeLiteRTNpuSupport.h"
#endif // WITH_NNE_RUNTIME_LITERT

DEFINE_LOG_CATEGORY(LogNNERuntimeLiteRT);

void FNNERuntimeLiteRTModule::StartupModule()
{
#if WITH_NNE_RUNTIME_LITERT
	using namespace UE::NNERuntimeLiteRT::Private;

#if defined(LITERT_SHAREDLIB_FILENAME_ONLY)
	const FString LiteRTSharedLibPath = FPaths::GetCleanFilename(TEXT(UE_STRINGIZE(LITERT_SHAREDLIB_PATH)));
#else
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin("NNERuntimeLiteRT");
	if (!Plugin.IsValid())
	{
		UE_LOGF(LogNNERuntimeLiteRT, Error, "NNERuntimeLiteRT plugin not found via IPluginManager from inside its own StartupModule — check .uplugin name. NNERuntimeLiteRT will not be available.");
		return;
	}
	const FString PluginDir = Plugin->GetBaseDir();
	const FString LiteRTSharedLibPath = FPaths::Combine(PluginDir, TEXT(UE_STRINGIZE(LITERT_SHAREDLIB_PATH)));
#endif

	const TOptional<FNpuDispatchSetup> NpuSetup = PrepareNpuDispatchDirectory();

	Environment = FLiteRTEnvironment::Make(LiteRTSharedLibPath, NpuSetup);
	if (Environment.IsValid())
	{
		UNNERuntimeLiteRTCpu* NewRuntime = NpuSetup.IsSet() ? NewObject<UNNERuntimeLiteRTCpuNpu>() : NewObject<UNNERuntimeLiteRTCpu>();
		NewRuntime->Init(Environment.ToSharedRef());
		
		Runtime.Reset(NewRuntime);
	}
#if WITH_EDITOR
	else
	{
		Runtime.Reset(NewObject<UNNERuntimeLiteRT>());
	}
#endif

	if (Runtime.IsValid())
	{
		UE::NNE::RegisterRuntime(Runtime.Get());
	}
#endif // WITH_NNE_RUNTIME_LITERT
}

void FNNERuntimeLiteRTModule::ShutdownModule()
{
#if WITH_NNE_RUNTIME_LITERT
	// On engine exit the UObject is purged before modules unload and the NNE registry is torn down anyway, so
	// only unregister on a live module unload.
	if (Runtime.IsValid() && UObjectInitialized() && !IsEngineExitRequested())
	{
		UE::NNE::UnregisterRuntime(Runtime.Get());
	}
	Runtime.Reset();
	Environment.Reset();
#endif // WITH_NNE_RUNTIME_LITERT
}

IMPLEMENT_MODULE(FNNERuntimeLiteRTModule, NNERuntimeLiteRT)
