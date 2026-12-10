// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AsyncFunctionResult/AsyncFunctionResultCaptureStep.h"

#include "CoreGlobals.h"
#include "Features/IModularFeatures.h"
#include "Misc/AssertionMacros.h"
#include "Modules/ModuleManager.h"

#include "AsyncFunctionResultLog.h"

FName UE::AsyncFunctionResult::ICaptureStepProvider::GetModularFeatureName()
{
	static const FName FeatureName(TEXT("AsyncFunctionResultCaptureStepProvider"));
	return FeatureName;
}

TUniquePtr<UE::AsyncFunctionResult::ICaptureStep> UE::AsyncFunctionResult::BeginCaptureStep(UTransactor* Buffer)
{
	if (!Buffer)
	{
		return nullptr;
	}
	check(IsInGameThread());

	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	const FName FeatureName = ICaptureStepProvider::GetModularFeatureName();
	if (!ModularFeatures.IsModularFeatureAvailable(FeatureName))
	{
		FModuleManager::Get().LoadModule(TEXT("AsyncFunctionResultEditor"));
	}
	if (!ModularFeatures.IsModularFeatureAvailable(FeatureName))
	{
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
		checkf(false,
			TEXT("A capture step was requested but the AsyncFunctionResultEditor module could not "
				"be loaded"));
#else
		UE_LOGF(
			LogAsyncFunctionResult, Warning,
			"A capture step was requested but the AsyncFunctionResultEditor module could not be "
			"loaded; the step runs uncaptured");
#endif
		return nullptr;
	}
	return ModularFeatures.GetModularFeature<ICaptureStepProvider>(FeatureName).BeginCaptureStep(Buffer);
}
