// Copyright Epic Games, Inc. All Rights Reserved.

#include "Velocity/VelocitySceneExtension.h"
#include "ScenePrivate.h"
#include "ScenePrimitiveDataRenderer.h"
#include "ScenePrimitiveUpdates.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "RenderUtils.h"

IMPLEMENT_SCENE_EXTENSION(FVelocitySceneExtension);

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

		if ((InternalFrameIndex - VelocityData.LastFrameUpdated == 1) && VelocityData.PrimitiveSceneInfo)
		{
			// Force an update of the primitive data on the frame after the primitive moved, since it contains PreviousLocalToWorld
			if (VelocityData.PrimitiveSceneInfo->IsIndexValid())
			{
				UniformBufferDirtyRW.MarkDirty(VelocityData.PrimitiveSceneInfo->GetPersistentIndex());
				GPUSceneDirtyRW.MarkDirty(VelocityData.PrimitiveSceneInfo->GetPersistentIndex());
			}
		}

		if (bTrimOld && (InternalFrameIndex - VelocityData.LastFrameUsed) > 10)
		{
			if (VelocityData.PrimitiveSceneInfo && VelocityData.PrimitiveSceneInfo->IsIndexValid())
			{
				GPUSceneDirtyRW.MarkDirty(VelocityData.PrimitiveSceneInfo->GetPersistentIndex());
			}

			It.RemoveCurrent();
		}
	}
}

void FVelocitySceneExtension::UpdateTransform(FPrimitiveSceneInfo* PrimitiveSceneInfo, const FMatrix& LocalToWorld, const FMatrix& PreviousLocalToWorld)
{
	check(PrimitiveSceneInfo->Proxy->HasDynamicTransform());

	const FPersistentPrimitiveIndex PersistentIndex = PrimitiveSceneInfo->GetPersistentIndex();
	RegisteredPrimitives.PadToId(PersistentIndex);
	RegisteredPrimitives[PersistentIndex] = true;

	FComponentVelocityData& VelocityData = ComponentData.FindOrAdd(PrimitiveSceneInfo->PrimitiveComponentId);
	VelocityData.LocalToWorld = LocalToWorld;
	VelocityData.LastFrameUsed = InternalFrameIndex;
	VelocityData.LastFrameUpdated = InternalFrameIndex;
	VelocityData.PrimitiveSceneInfo = PrimitiveSceneInfo;

	// If this transform state is newly added, use the passed in PreviousLocalToWorld for this frame
	if (!VelocityData.bPreviousLocalToWorldValid)
	{
		VelocityData.PreviousLocalToWorld = PreviousLocalToWorld;
		VelocityData.bPreviousLocalToWorldValid = true;
	}
}

void FVelocitySceneExtension::UpdatePrimitiveVelocityState(FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bIsBeingMoved)
{
	if (bIsBeingMoved)
	{
		if (ShouldPrimitiveOutputVelocity(PrimitiveSceneInfo->Proxy, Scene.GetShaderPlatform()))
		{
			if (PrimitiveSceneInfo->IsIndexValid())
			{
				// We must register the initial LocalToWorld with the velocity state.
				const FMatrix& LocalToWorld = Scene.PrimitiveData.Transforms[PrimitiveSceneInfo->GetPersistentIndex()];
				UpdateTransform(PrimitiveSceneInfo, LocalToWorld, LocalToWorld);
			}
		}
	}
	else
	{
		RemovePrimitive(PrimitiveSceneInfo, true);
	}
}

void FVelocitySceneExtension::RemovePrimitive(FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bImmediate)
{
	const FPersistentPrimitiveIndex PersistentIndex = PrimitiveSceneInfo->GetPersistentIndex();
	if (RegisteredPrimitives.IsValidIndex(PersistentIndex) && RegisteredPrimitives[PersistentIndex])
	{
		// Persistent IDs are recycled, so the bit must be cleared on unregister.
		RegisteredPrimitives[PersistentIndex] = false;
		RemoveFromScene(PrimitiveSceneInfo->PrimitiveComponentId, bImmediate);
	}
}

void FVelocitySceneExtensionUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.RemovedPrimitiveSceneInfos)
	{
		// Remove primitive's motion blur information (no-op for unregistered primitives).
		Extension->RemovePrimitive(PrimitiveSceneInfo, false);
	}
}

void FVelocitySceneExtensionUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.AddedPrimitiveSceneInfos)
	{
		if (FVelocitySceneExtension::ShouldPrimitiveOutputVelocity(PrimitiveSceneInfo->Proxy, PrimitiveSceneInfo->Scene->GetShaderPlatform()))
		{
			// We must register the initial LocalToWorld with the velocity state.
			// In the case of a moving component with MarkRenderStateDirty() called every frame, UpdateTransform will never happen.
			const FMatrix LocalToWorld = PrimitiveSceneInfo->Proxy->GetLocalToWorld();
			Extension->UpdateTransform(PrimitiveSceneInfo, LocalToWorld, LocalToWorld);
		}
	}

	// Drain the FUpdateOverridePreviousTransformData command queue (GT-enqueued explicit overrides).
	// Runs after the inline transform-update loop, preserving override-wins ordering.
	for (const auto& Item : ChangeSet.PrimitiveUpdates.GetRangeView<FUpdateOverridePreviousTransformData>())
	{
		Extension->OverridePreviousTransform(Item.SceneInfo->PrimitiveComponentId, Item.Payload.Value);
	}
}
