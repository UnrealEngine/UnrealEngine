// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IImageWrapperModule.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ResourceSource.h"
#include "Stylization/StylizationPipeline.h"
#include "TextureModel.h"
#include "TextureSynthesisConfigPrivate.h"
#include "TextureSynthesisGPUImagePrivate.h"
#include "TextureSynthesisLog.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#include "Misc/App.h"
#include "Stylization/FNv1Reprojection.h"
#include "Stylization/LipCoverage.h"
#endif

DEFINE_LOG_CATEGORY(LogTextureSynthesis);

/**
 * Registers the default model source of TextureSynthesisCore: the TS config asset of the texture synthesis settings
 * (TextureSynthesisSettings.h).
 *
 * In the editor the module also starts, once the engine is up, the build of the default FNv1 sampling map and the load
 * of the default lip coverage on background tasks, so that the first head and the first Load do not wait for them (about
 * 0.2 s and 62 to 70 ms). A game that enables the plugin may never synthesize, so it starts nothing here: a game-thread
 * FTextureModel::Load of the default source starts both, and otherwise each is made when a model or layout first needs
 * it. A Load of any other source reads the lip mask of that source.
 */
class FTextureSynthesisModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// A model Load decodes images on any thread, where the module manager only finds modules that are loaded already.
		FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		UE::TextureSynthesis::SetDefaultResourceSourceResolver(&UE::TextureSynthesis::ConfigPrivate::ResolveDefaultConfigSource);
		PackageReloadedHandle = FCoreUObjectDelegates::OnPackageReloaded.AddStatic(&UE::TextureSynthesis::ConfigPrivate::HandlePackageReloaded);
		// Before the engine shuts down its subsystems and the RHI: a request still running enqueues render commands and holds GPU objects.
		EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&FTextureSynthesisModule::StopRequests);

#if WITH_EDITOR
		// A process that cannot render cannot serve a texture request.
		if (FApp::CanEverRender())
		{
			if (GIsRunning)
			{
				StartDefaultBuilds();
			}
			else
			{
				PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(&FTextureSynthesisModule::StartDefaultBuilds);
			}
		}
#endif
	}

	virtual void ShutdownModule() override
	{
		StopRequests();
		FCoreDelegates::OnEnginePreExit.Remove(EnginePreExitHandle);
		// The default builds read the default config asset through its source; they end before the asset is released.
		UE::TextureSynthesis::Stylization::WaitForDefaultBuilds();
#if WITH_EDITOR
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
#endif
		FCoreUObjectDelegates::OnPackageReloaded.Remove(PackageReloadedHandle);
		UE::TextureSynthesis::SetDefaultResourceSourceResolver({});
		UE::TextureSynthesis::ConfigPrivate::ResetDefaultConfig();
	}

private:
	/** The longest wait for the requests still running when the engine exits: a request stops at its next step. */
	static constexpr double StopRequestsTimeoutSeconds = 30.0;

	static void StopRequests()
	{
		UE::TextureSynthesis::FTextureModel::CancelRequestsInFlight(StopRequestsTimeoutSeconds, /*bStopNewRequests*/ true);
		UE::TextureSynthesis::GPUImagePrivate::WaitForReadbacks(StopRequestsTimeoutSeconds);
	}

	FDelegateHandle PackageReloadedHandle;
	FDelegateHandle EnginePreExitHandle;

#if WITH_EDITOR
	static void StartDefaultBuilds()
	{
		UE::TextureSynthesis::Stylization::StartDefaultFNv1SamplingMapBuild();
		UE::TextureSynthesis::Stylization::StartDefaultLipCoverageLoad();
	}

	FDelegateHandle PostEngineInitHandle;
#endif
};

IMPLEMENT_MODULE(FTextureSynthesisModule, TextureSynthesis)
