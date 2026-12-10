// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LateUpdateManager.h"
#include "PrimitiveSceneProxy.h"
#include "Components/PrimitiveComponent.h"
#include "PrimitiveSceneInfo.h"
#include "HeadMountedDisplayTypes.h"
#include "SceneInterface.h"

static TAutoConsoleVariable<bool> CVarXRLateUpdateMangerDisable(
	TEXT("xr.LateUpdateManager.Disable"),
	false,
	TEXT("Disable the LateUpdateManager preventing child components from receiving late updates.\n"),
	ECVF_Default);

void FLateUpdateManager::Setup(const FTransform& ParentToWorld, USceneComponent* Component, bool bSkipLateUpdate)
{
	check(IsInGameThread());
	bSkipLateUpdate = bSkipLateUpdate || CVarXRLateUpdateMangerDisable.GetValueOnGameThread();

	PipelinedUpdateStatesGame.Primitives.Reset();
	PipelinedUpdateStatesGame.ParentToWorld = ParentToWorld;
	GatherLateUpdatePrimitives(Component);
	PipelinedUpdateStatesGame.bSkip = bSkipLateUpdate;

	ENQUEUE_RENDER_COMMAND(UpdateLateUpdateStatesRendering)(
		[UpdateStatesGame = PipelinedUpdateStatesGame, this](FRHICommandListImmediate& RHICmdList) mutable
		{
			PipelinedUpdateStatesRendering = MoveTemp(UpdateStatesGame);
		});
}

void FLateUpdateManager::Apply_RenderThread(FSceneInterface* Scene, const FTransform& OldRelativeTransform, const FTransform& NewRelativeTransform)
{
	FRHICommandListBase& RHICmdList = FRHICommandListImmediate::Get();

	if (!PipelinedUpdateStatesRendering.Primitives.Num() || PipelinedUpdateStatesRendering.bSkip)
	{
		return;
	}

	const FTransform OldCameraTransform = OldRelativeTransform * PipelinedUpdateStatesRendering.ParentToWorld;
	const FTransform NewCameraTransform = NewRelativeTransform * PipelinedUpdateStatesRendering.ParentToWorld;
	const FMatrix LateUpdateTransform = (OldCameraTransform.Inverse() * NewCameraTransform).ToMatrixWithScale();

	// Apply the delta to the scene proxy currently registered for each cached component id.
	for (const FPrimitiveComponentId PrimitiveId : PipelinedUpdateStatesRendering.Primitives)
	{
		if (FPrimitiveSceneInfo* SceneInfo = Scene->GetPrimitiveSceneInfo(PrimitiveId))
		{
			check(SceneInfo->Proxy);
			SceneInfo->Proxy->ApplyLateUpdateTransform(RHICmdList, LateUpdateTransform);
		}
	}
}

void FLateUpdateManager::CacheSceneInfo(USceneComponent* Component)
{
	ensureMsgf(!Component->IsUsingAbsoluteLocation() && !Component->IsUsingAbsoluteRotation(), TEXT("SceneComponents that use absolute location or rotation are not supported by the LateUpdateManager"));
	if (UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component))
	{
		PipelinedUpdateStatesGame.Primitives.Add(PrimitiveComponent->GetPrimitiveSceneId());
	}
}

void FLateUpdateManager::GatherLateUpdatePrimitives(USceneComponent* ParentComponent)
{
	CacheSceneInfo(ParentComponent);

	TArray<USceneComponent*> Components;
	ParentComponent->GetChildrenComponents(true, Components);
	for(USceneComponent* Component : Components)
	{
		if (Component != nullptr)
		{
			CacheSceneInfo(Component);
		}
	}
}
