// Copyright Epic Games, Inc. All Rights Reserved.

#include "Velocity/VelocitySceneExtension.h"
#include "ScenePrivate.h"
#include "ScenePrimitiveDataRenderer.h"
#include "ScenePrimitiveUpdates.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "RenderUtils.h"

IMPLEMENT_SCENE_EXTENSION(FVelocitySceneExtension);

FVelocitySceneExtension::FVelocitySceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, RegisteredPrimitives(InScene.PrimitiveData)
{
}

void FVelocitySceneExtension::InitExtension(FScene& InScene)
{
	// The previous transform of a moved primitive is read via GetPreviousValue in PostSceneUpdate.
	InScene.PrimitiveData.Transforms.EnableCopyOnWrite();
}

ISceneExtensionUpdater* FVelocitySceneExtension::CreateUpdater()
{
	return new FVelocitySceneExtensionUpdater(*this);
}

bool FVelocitySceneExtension::ShouldPrimitiveOutputVelocity(const FPrimitiveSceneProxy* Proxy, const FStaticShaderPlatform ShaderPlatform)
{
	bool bShouldPrimitiveOutputVelocity = Proxy->HasDynamicTransform();

	bool bPlatformSupportsVelocityRendering = PlatformSupportsVelocityRendering(ShaderPlatform);

	return bPlatformSupportsVelocityRendering && bShouldPrimitiveOutputVelocity;
}

void FVelocitySceneExtension::RecordPrimitiveTeleport(FPrimitiveComponentId PrimitiveComponentId)
{
	FComponentVelocityData& VelocityData = ComponentData.FindOrAdd(PrimitiveComponentId);
	VelocityData.bRenderTransformTeleported = true;
	VelocityData.LastFrameUpdated = InternalFrameIndex;
	PendingTeleportIds.Add(PrimitiveComponentId);
}

void FVelocitySceneExtension::ReleaseComponent(FPrimitiveComponentId PrimitiveComponentId)
{
	ComponentData.Remove(PrimitiveComponentId);
	PendingTeleportIds.Remove(PrimitiveComponentId);
}

void FVelocitySceneExtension::StartFrame()
{
	InternalFrameIndex++;

	const bool bTrimOld = InternalFrameIndex % 100 == 0;

	auto GPUSceneDirtyRW = Scene.PrimitiveData.GPUSceneDirty.GetWriteView();
	auto UniformBufferDirtyRW = Scene.PrimitiveData.PrimitivesNeedingUniformBufferUpdate.GetWriteView();

	for (TMap<FPrimitiveComponentId, FComponentVelocityData>::TIterator It(ComponentData); It; ++It)
	{
		FComponentVelocityData& VelocityData = It.Value();
		VelocityData.PreviousLocalToWorld = VelocityData.LocalToWorld;
		VelocityData.bPreviousLocalToWorldValid = true;

		if ((InternalFrameIndex - VelocityData.LastFrameUpdated == 1) && VelocityData.ScenePrimitiveId.IsValid())
		{
			// Force an update of the primitive data on the frame after the primitive moved, since it contains PreviousLocalToWorld
			UniformBufferDirtyRW.MarkDirty(VelocityData.ScenePrimitiveId);
			GPUSceneDirtyRW.MarkDirty(VelocityData.ScenePrimitiveId);
		}

		if (bTrimOld && (InternalFrameIndex - VelocityData.LastFrameUpdated) > 10)
		{
			if (VelocityData.ScenePrimitiveId.IsValid())
			{
				GPUSceneDirtyRW.MarkDirty(VelocityData.ScenePrimitiveId);
			}

			It.RemoveCurrent();
		}
	}
}

void FVelocitySceneExtension::UpdateTransform(FRegisteredWriteView& RegisteredRW, FPersistentPrimitiveIndex ScenePrimitiveId, FPrimitiveComponentId PrimitiveComponentId, const FMatrix& LocalToWorld, const FMatrix& PreviousLocalToWorld)
{
	check(ScenePrimitiveId.IsValid());

	RegisteredRW[ScenePrimitiveId] = true;

	FComponentVelocityData& VelocityData = ComponentData.FindOrAdd(PrimitiveComponentId);
	VelocityData.LocalToWorld = LocalToWorld;
	VelocityData.LastFrameUpdated = InternalFrameIndex;
	VelocityData.ScenePrimitiveId = ScenePrimitiveId;

	// If this transform state is newly added, use the passed in PreviousLocalToWorld for this frame
	if (!VelocityData.bPreviousLocalToWorldValid)
	{
		VelocityData.PreviousLocalToWorld = PreviousLocalToWorld;
		VelocityData.bPreviousLocalToWorldValid = true;
	}
}

void FVelocitySceneExtension::UpdatePrimitiveVelocityState(FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bIsBeingMoved)
{
	const FPersistentPrimitiveIndex ScenePrimitiveId = PrimitiveSceneInfo->GetPersistentIndex();

	if (bIsBeingMoved)
	{
		if (Scene.PrimitiveData.IsValidIndex(ScenePrimitiveId))
		{
			if (ShouldPrimitiveOutputVelocity(Scene.PrimitiveData.PrimitiveSceneProxies[ScenePrimitiveId], Scene.GetShaderPlatform()))
			{
				// We must register the initial LocalToWorld with the velocity state.
				FRegisteredWriteView RegisteredRW = RegisteredPrimitives.GetWriteView();
				const FMatrix& LocalToWorld = Scene.PrimitiveData.Transforms[ScenePrimitiveId];
				UpdateTransform(RegisteredRW, ScenePrimitiveId, Scene.PrimitiveData.PrimitiveComponentIds[ScenePrimitiveId], LocalToWorld, LocalToWorld);
			}
		}
	}
	else
	{
		// Keyed by component id: move-end/reset can race a recreate, arriving with the new scene info before
		// its id is allocated while the tracked entry still holds the old primitive's id. Dropping the entry
		// ends the recreate-spanning velocity inheritance for this component.
		if (FComponentVelocityData* VelocityData = ComponentData.Find(PrimitiveSceneInfo->PrimitiveComponentId))
		{
			if (VelocityData->ScenePrimitiveId.IsValid())
			{
				FRegisteredWriteView RegisteredRW = RegisteredPrimitives.GetWriteView();
				RegisteredRW[VelocityData->ScenePrimitiveId] = false;
			}

			if (VelocityData->bRenderTransformTeleported)
			{
				// Move-end may arrive after the teleport command but before its transform is applied.
				// Drop the old history without discarding the pending teleport.
				VelocityData->ScenePrimitiveId = FPersistentPrimitiveIndex{};
				VelocityData->bPreviousLocalToWorldValid = false;
			}
			else
			{
				ComponentData.Remove(PrimitiveSceneInfo->PrimitiveComponentId);
			}
		}
	}
}

void FVelocitySceneExtension::RemovePrimitive(FRegisteredWriteView& RegisteredRW, FPersistentPrimitiveIndex ScenePrimitiveId, FPrimitiveComponentId PrimitiveComponentId, bool bImmediate)
{
	if (RegisteredRW[ScenePrimitiveId])
	{
		// The clear matters for unregistering a live primitive; freed ids are reset by the data array.
		RegisteredRW[ScenePrimitiveId] = false;
		
		if (bImmediate)
		{
			ComponentData.Remove(PrimitiveComponentId);
		}
		else
		{
			if (FComponentVelocityData* VelocityData = ComponentData.Find(PrimitiveComponentId))
			{
				VelocityData->ScenePrimitiveId = FPersistentPrimitiveIndex{};
			}
		}
	}
}

void FVelocitySceneExtensionUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	FScenePrimitiveDataRenderer& PrimitiveData = Extension->Scene.PrimitiveData;
	const auto PrimitiveComponentIds = PrimitiveData.PrimitiveComponentIds.GetReadView();
	auto RegisteredRW = Extension->RegisteredPrimitives.GetWriteView();

	auto Filter = PrimitiveData.MakeFilter()
		.OnlyDeleted()
		.All(Extension->RegisteredPrimitives);

	for (FPersistentPrimitiveIndex ScenePrimitiveId : PrimitiveData.GetIdView(Filter))
	{
		Extension->RemovePrimitive(RegisteredRW, ScenePrimitiveId, PrimitiveComponentIds[ScenePrimitiveId], false);
	}
}

void FVelocitySceneExtensionUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	FScene& Scene = Extension->Scene;
	FScenePrimitiveDataRenderer& PrimitiveData = Scene.PrimitiveData;
	const auto Proxies = PrimitiveData.PrimitiveSceneProxies.GetReadView();
	const auto Transforms = PrimitiveData.Transforms.GetReadView();
	const auto PrimitiveComponentIds = PrimitiveData.PrimitiveComponentIds.GetReadView();
	auto RegisteredRW = Extension->RegisteredPrimitives.GetWriteView();

	for (FPersistentPrimitiveIndex ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().IncludeAdded()))
	{
		if (FVelocitySceneExtension::ShouldPrimitiveOutputVelocity(Proxies[ScenePrimitiveId], Scene.GetShaderPlatform()))
		{
			// We must register the initial LocalToWorld with the velocity state.
			// In the case of a moving component with MarkRenderStateDirty() called every frame, UpdateTransform will never happen.
			const FMatrix& LocalToWorld = Transforms[ScenePrimitiveId];
			Extension->UpdateTransform(RegisteredRW, ScenePrimitiveId, PrimitiveComponentIds[ScenePrimitiveId], LocalToWorld, LocalToWorld);
		}
	}

	// Register this update's transform changes; Transforms is CoW-enabled (see InitExtension) so the pre-update
	// value is available here. Same-value rewrites (the AddToScene bounds refresh, world-offset marks) and added
	// primitives (no CoW snapshot, so previous falls through to current) compare equal and are skipped.
	for (FPersistentPrimitiveIndex ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().Dirty(PrimitiveData.Transforms)))
	{
		const FMatrix& LocalToWorld = Transforms[ScenePrimitiveId];
		const FMatrix& PreviousLocalToWorld = Transforms.GetPreviousValue(ScenePrimitiveId);
		if (LocalToWorld.Equals(PreviousLocalToWorld, 0.0))
		{
			continue;
		}

		if (FVelocitySceneExtension::ShouldPrimitiveOutputVelocity(Proxies[ScenePrimitiveId], Scene.GetShaderPlatform()))
		{
			Extension->UpdateTransform(RegisteredRW, ScenePrimitiveId, PrimitiveComponentIds[ScenePrimitiveId], LocalToWorld, PreviousLocalToWorld);
		}
	}

	// Drain the FUpdateOverridePreviousTransformData command queue (GT-enqueued explicit overrides).
	// Runs after the transform-update loop, preserving override-wins ordering.
	for (const auto& Item : ChangeSet.PrimitiveUpdates.GetRangeView<FUpdateOverridePreviousTransformData>())
	{
		Extension->OverridePreviousTransform(Item.SceneInfo->PrimitiveComponentId, Item.Payload.Value);
	}

	// Resolve against the surviving primitive and final transform, after ordinary overrides. Unlike
	// scene-info payloads, this intent survives deletion of the proxy that originally received it.
	auto GPUSceneDirtyRW = PrimitiveData.GPUSceneDirty.GetWriteView();
	auto UniformBufferDirtyRW = PrimitiveData.PrimitivesNeedingUniformBufferUpdate.GetWriteView();
	for (auto It = Extension->PendingTeleportIds.CreateIterator(); It; ++It)
	{
		FComponentVelocityData* VelocityData = Extension->ComponentData.Find(*It);
		if (!VelocityData || !VelocityData->bRenderTransformTeleported)
		{
			It.RemoveCurrent();
		}
		else if (VelocityData->ResetPreviousTransformIfTeleported())
		{
			VelocityData->LastFrameUpdated = Extension->InternalFrameIndex;
			GPUSceneDirtyRW.MarkDirty(VelocityData->ScenePrimitiveId);
			UniformBufferDirtyRW.MarkDirty(VelocityData->ScenePrimitiveId);
			It.RemoveCurrent();
		}
	}
}
