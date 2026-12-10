// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WaterSceneExtension.h"

#include "RenderingThread.h"
#include "ScenePrivate.h"
#include "DynamicData/WaterInputsProxy.h"
#include "Inputs/WaterInputProxy.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

IMPLEMENT_SCENE_EXTENSION(FWaterSceneExtension);

FWaterSceneExtension::FWaterSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, WaterInputsProxy(MakeShared<FWaterInputsProxy>())
{
}

FWaterSceneExtension::~FWaterSceneExtension()
{
	AuthoredInputHandles.Reset();
}

void FWaterSceneExtension::RegisterStage_GameThread(FWaterStageRegistrationHandle Handle, TUniquePtr<IWaterRenderStage> Stage)
{
	check(IsInGameThread() && !bUpdatingStages_GT);
	check(Handle.IsValid() && Stage);
	const FWaterStageTypeId TypeId = Stage->GetTypeId();
	const int32 Order = Stage->GetOrder();
	const bool bTypeInUse = GameThreadStages.ContainsByPredicate([TypeId](const FGameThreadStage& Entry)
	{
		return Entry.TypeId == TypeId;
	});
	const bool bAccepted = ensureMsgf(!bTypeInUse, TEXT("Water stage registration failed: stage type %s is already registered in this scene."), TypeId.GetName());
	if (bAccepted)
	{
		GameThreadStages.Add({ Handle, TypeId, Order, Stage.Get() });
		GameThreadStages.StableSort([](const FGameThreadStage& A, const FGameThreadStage& B)
		{
			return A.Order < B.Order;
		});
	}

	// Even a rejected stage is destroyed on the render thread, matching accepted stages' lifetime contract.
	ENQUEUE_RENDER_COMMAND(RegisterWaterStage)([ScenePointer = &Scene, Handle, bAccepted, Stage = MoveTemp(Stage)](FRHICommandListImmediate&) mutable
	{
		if (FWaterSceneExtension* Extension = FWaterSceneExtension::Get(ScenePointer); Extension && bAccepted)
		{
			Extension->RenderStages.RegisterWithHandle(Handle, MoveTemp(Stage));
		}
	});
}

void FWaterSceneExtension::UnregisterStage_GameThread(FWaterStageRegistrationHandle Handle)
{
	check(IsInGameThread() && !bUpdatingStages_GT);
	GameThreadStages.RemoveAll([Handle](const FGameThreadStage& Stage)
	{
		return Stage.Handle == Handle;
	});

	ENQUEUE_RENDER_COMMAND(UnregisterWaterStage)([ScenePointer = &Scene, Handle](FRHICommandListImmediate&)
	{
		if (FWaterSceneExtension* Extension = FWaterSceneExtension::Get(ScenePointer))
		{
			Extension->RenderStages.Unregister(Handle);
		}
	});
}

void FWaterSceneExtension::UpdateStages_GameThread(const FWaterStageUpdateContext& Context)
{
	check(IsInGameThread() && !bUpdatingStages_GT);
	TRACE_CPUPROFILER_EVENT_SCOPE(WaterStageUpdate);
	TGuardValue<bool> UpdatingStages(bUpdatingStages_GT, true);
	for (const FGameThreadStage& Stage : GameThreadStages)
	{
		Stage.Implementation->Update_GameThread(Context);
	}
}

IWaterRenderStage* FWaterSceneExtension::FindStageByType_RT(FWaterStageTypeId TypeId) const
{
	check(IsInRenderingThread());
	return RenderStages.Find(TypeId);
}

FWaterSceneExtension* FWaterSceneExtension::Get(FSceneInterface* SceneInterface)
{
	FScene* RenderScene = SceneInterface ? SceneInterface->GetRenderScene() : nullptr;
	return RenderScene ? RenderScene->GetExtensionPtr<FWaterSceneExtension>() : nullptr;
}

void FWaterSceneExtension::SetWaterInputProxy_RenderThread(uint64 RegistrationId, TUniquePtr<FWaterInputProxy> Proxy)
{
	check(IsInRenderingThread());
	if (!ensureMsgf(WaterInputsProxy->InputConsumptionDepth == 0, TEXT("Cannot update authored water inputs while input lists are in use.")))
	{
		return;
	}

	AuthoredInputHandles.Remove(RegistrationId);
	if (Proxy)
	{
		AuthoredInputHandles.Add(RegistrationId, WaterInputsProxy->RegisterInput(MakeShareable(Proxy.Release()), RegistrationId));
	}
}

