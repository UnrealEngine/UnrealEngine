// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneViewRenderStateAccess.h"
#include "SceneRendering.h"
#include "SceneView.h"
#include "SceneViewState.h"

bool GValidateSceneViewRenderStateAccess = false;
FAutoConsoleVariableRef GCVarValidateSceneViewRenderStateAccess(
	TEXT("r.SceneViewRenderStateAccess.ValidateThread"),
	GValidateSceneViewRenderStateAccess,
	TEXT("Validates that UE::SceneViewRenderStateAccess functions are called from a rendering thread"),
	ECVF_Default
);

static bool ValidateSceneViewRenderStateAccessThread()
{
	if (!GValidateSceneViewRenderStateAccess)
	{
		return true;
	}

	const bool bIsInRenderingThread = IsInParallelRenderingThread();
	ensureMsgf(bIsInRenderingThread, TEXT("UE::SceneViewRenderStateAccess functions must be called from a rendering thread."));
	return bIsInRenderingThread;
}

float UE::SceneViewRenderStateAccess::GetLastAverageSceneLuminance(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread() || !ensure(InView.bIsViewInfo))
	{
		return 0.0f;
	}

	return static_cast<const FViewInfo&>(InView).GetLastAverageSceneLuminance();
}

float UE::SceneViewRenderStateAccess::GetLastEyeAdaptationExposure(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread() || !ensure(InView.bIsViewInfo))
	{
		return 0.0f;
	}

	return static_cast<const FViewInfo&>(InView).GetLastEyeAdaptationExposure();
}

bool UE::SceneViewRenderStateAccess::HasValidEyeAdaptationBuffer(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread() || !ensure(InView.bIsViewInfo))
	{
		return false;
	}

	return static_cast<const FViewInfo&>(InView).HasValidEyeAdaptationBuffer();
}

FRDGPooledBuffer* UE::SceneViewRenderStateAccess::GetEyeAdaptationBuffer(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread() || !ensure(InView.bIsViewInfo))
	{
		return nullptr;
	}

	return static_cast<const FViewInfo&>(InView).GetEyeAdaptationBuffer();
}

float UE::SceneViewRenderStateAccess::GetPreExposure(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread())
	{
		return 1.0f;
	}

	if (FSceneViewState* ViewState = GetSceneViewState(InView))
	{
		return ViewState->PreExposure;
	}

	return 1.0f;
}

FRDGTextureRef UE::SceneViewRenderStateAccess::GetVolumetricCloudTexture(const FSceneView& InView, FRDGBuilder& GraphBuilder)
{
	if (!ValidateSceneViewRenderStateAccessThread())
	{
		return nullptr;
	}

	if (FSceneViewState* ViewState = GetSceneViewState(InView))
	{
		return ViewState->VolumetricCloudRenderTarget.GetDstVolumetricReconstructRT(GraphBuilder);
	}

	return nullptr;
}

FVector2f UE::SceneViewRenderStateAccess::GetVolumetricCloudTextureUVScale(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread())
	{
		return FVector2f(1.0f, 1.0f);
	}

	if (FSceneViewState* ViewState = GetSceneViewState(InView))
	{
		return ViewState->VolumetricCloudRenderTarget.GetDstVolumetricReconstructUVScale();
	}

	return FVector2f(1.0f, 1.0f);
}

FVector2f UE::SceneViewRenderStateAccess::GetVolumetricCloudTextureUVMax(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread())
	{
		return FVector2f(1.0f, 1.0f);
	}

	if (FSceneViewState* ViewState = GetSceneViewState(InView))
	{
		return ViewState->VolumetricCloudRenderTarget.GetDstVolumetricReconstructUVMax();
	}

	return FVector2f(1.0f, 1.0f);
}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
const FViewMatrices* UE::SceneViewRenderStateAccess::GetFrozenViewMatrices(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread())
	{
		return nullptr;
	}

	const FSceneViewState* ViewState = GetSceneViewState(InView);
	return ViewState ? ViewState->GetFrozenViewMatrices() : nullptr;
}
#endif

#if RHI_RAYTRACING
FLandscapeRayTracingStateList* UE::SceneViewRenderStateAccess::GetLandscapeRayTracingStates(const FSceneView& InView)
{
	if (!ValidateSceneViewRenderStateAccessThread())
	{
		return nullptr;
	}

	const FSceneViewState* ViewState = GetSceneViewState(InView);
	return ViewState ? ViewState->GetLandscapeRayTracingStates() : nullptr;
}

void UE::SceneViewRenderStateAccess::SetLandscapeRayTracingStates(const FSceneView& InView, TPimplPtr<FLandscapeRayTracingStateList>&& InStates)
{
	if (!ValidateSceneViewRenderStateAccessThread())
	{
		return;
	}

	if (FSceneViewState* ViewState = GetSceneViewState(InView))
	{
		ViewState->SetLandscapeRayTracingStates(MoveTemp(InStates));
	}
}
#endif
