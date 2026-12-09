// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNEDenoiser.h"

#include "Engine/Engine.h"
#include "NNEDenoiserLog.h"
#include "NNEDenoiserViewExtension.h"
#include "RenderUtils.h"
#include "RHIGlobals.h"

DEFINE_LOG_CATEGORY(LogNNEDenoiser);

void FNNEDenoiserModule::StartupModule()
{
#if RHI_RAYTRACING
	// During cook, we are not allowed to call IsRayTracingAllowed(), therefore we assume Ray Tracing is not available and do not register the View Extension.
	if (IsRunningCookCommandlet())
	{
		return;
	}
	if (!GRHIGlobals.IsRHIInitialized || !GEngine)
	{
		UE_LOGF(LogNNEDenoiser, Log, "RHI or Engine is not initialized, therefore NNEDenoiser is not registered!");
		return;
	}
	if (!IsRayTracingAllowed())
	{
		UE_LOGF(LogNNEDenoiser, Log, "Ray Tracing is not enabled, therefore NNEDenoiser is not registered!");
		return;
	}
	ViewExtension = FSceneViewExtensions::NewExtension<UE::NNEDenoiser::Private::FViewExtension>();
#endif // RHI_RAYTRACING
}

void FNNEDenoiserModule::ShutdownModule()
{
	ViewExtension.Reset();
}

IMPLEMENT_MODULE(FNNEDenoiserModule, NNEDenoiser)
