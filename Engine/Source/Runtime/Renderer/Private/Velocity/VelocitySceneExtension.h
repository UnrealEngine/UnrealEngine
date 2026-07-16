// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PersistentPrimitiveIndex.h"
#include "PrimitiveComponentId.h"
#include "RHIDefinitions.h"
#include "SceneExtensions.h"
#include "ScenePrivateBase.h"  // FScenePrimitiveBitArray

class FPrimitiveSceneInfo;
class FPrimitiveSceneProxy;
class FScene;

/** Velocity state for a single component. */
class FComponentVelocityData
{
public:

	FPrimitiveSceneInfo* PrimitiveSceneInfo;
	FMatrix LocalToWorld;
	FMatrix PreviousLocalToWorld;
	mutable uint64 LastFrameUsed;
	uint64 LastFrameUpdated;
	bool bPreviousLocalToWorldValid = false;
};

/**
 * Tracks primitive transforms so they will be persistent across rendering state recreates.
 */
class FVelocitySceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FVelocitySceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	// Preserve the legacy always-allocated semantics. Narrowing this against platform support is a follow-up.
	static bool ShouldCreateExtension(FScene& InScene) { return true; }
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	/** True if the primitive should register with the velocity data (dynamic transform on a platform with velocity rendering). */
	static bool ShouldPrimitiveOutputVelocity(const FPrimitiveSceneProxy* Proxy, const FStaticShaderPlatform ShaderPlatform);

	/**
	 * Must be called once per frame, even when there are multiple EndDrawingViewports.
	 */
	void StartFrame();

	/**
	 * Registers (bIsBeingMoved) or unregisters a primitive's velocity tracking. Forwarded from
	 * FScene::UpdatePrimitiveVelocityState_RenderThread.
	 */
	void UpdatePrimitiveVelocityState(FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bIsBeingMoved);

	/**
	 * Unregisters a primitive if it was registered (no-op otherwise). bImmediate drops the tracked
	 * transform entry outright; otherwise the entry lingers for trailing velocity until trimmed.
	 */
	void RemovePrimitive(FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bImmediate);

	/**
	 * Looks up the PreviousLocalToWorld state for the given component.  Returns false if none is found (the primitive has never been moved).
	 */
	inline bool GetComponentPreviousLocalToWorld(FPrimitiveComponentId PrimitiveComponentId, FMatrix& OutPreviousLocalToWorld) const
	{
		const FComponentVelocityData* VelocityData = ComponentData.Find(PrimitiveComponentId);

		if (VelocityData && VelocityData->PrimitiveSceneInfo)
		{
			check(VelocityData->bPreviousLocalToWorldValid);
			VelocityData->LastFrameUsed = InternalFrameIndex;
			OutPreviousLocalToWorld = VelocityData->PreviousLocalToWorld;
			return true;
		}

		return false;
	}

	/**
	 * Looks up the PreviousLocalToWorld state for the given component.
	 * Returns null if none is found (the primitive has never been moved).
	 */
	const FMatrix* RESTRICT GetComponentPreviousLocalToWorld(FPrimitiveComponentId PrimitiveComponentId) const
	{
		const FComponentVelocityData* VelocityData = ComponentData.Find(PrimitiveComponentId);

		if (VelocityData && VelocityData->PrimitiveSceneInfo)
		{
			check(VelocityData->bPreviousLocalToWorldValid);
			VelocityData->LastFrameUsed = InternalFrameIndex;
			return &VelocityData->PreviousLocalToWorld;
		}

		return nullptr;
	}

	/**
	 * Updates a primitives current LocalToWorld state and registers the primitive with the velocity
	 * tracking. Body in cpp (dereferences the proxy).
	 */
	void UpdateTransform(FPrimitiveSceneInfo* PrimitiveSceneInfo, const FMatrix& LocalToWorld, const FMatrix& PreviousLocalToWorld);

	/**
	 * Overrides a primitive's previous LocalToWorld matrix for this frame only
	 */
	void OverridePreviousTransform(FPrimitiveComponentId PrimitiveComponentId, const FMatrix& PreviousLocalToWorld)
	{
		FComponentVelocityData* VelocityData = ComponentData.Find(PrimitiveComponentId);
		if (VelocityData)
		{
			VelocityData->PreviousLocalToWorld = PreviousLocalToWorld;
			VelocityData->bPreviousLocalToWorldValid = true;
		}
	}

	void ApplyOffset(FVector Offset)
	{
		for (TMap<FPrimitiveComponentId, FComponentVelocityData>::TIterator It(ComponentData); It; ++It)
		{
			FComponentVelocityData& VelocityData = It.Value();
			VelocityData.LocalToWorld.SetOrigin(VelocityData.LocalToWorld.GetOrigin() + Offset);
			VelocityData.PreviousLocalToWorld.SetOrigin(VelocityData.PreviousLocalToWorld.GetOrigin() + Offset);
		}
	}

private:

	void RemoveFromScene(FPrimitiveComponentId PrimitiveComponentId, bool bImmediate)
	{
		if (bImmediate)
		{
			ComponentData.Remove(PrimitiveComponentId);
		}
		else
		{
			FComponentVelocityData* VelocityData = ComponentData.Find(PrimitiveComponentId);

			if (VelocityData)
			{
				VelocityData->PrimitiveSceneInfo = nullptr;
			}
		}
	}

	uint64 InternalFrameIndex = 0;
	TMap<FPrimitiveComponentId, FComponentVelocityData> ComponentData;
	/** One bit per persistent primitive ID: set while the primitive has velocity tracking registered. */
	FScenePrimitiveBitArray RegisteredPrimitives;
};

/**
 * Drives the velocity-data primitive lifecycle from the scene change sets:
 * PreSceneUpdate handles removes; PostSceneUpdate registers added primitives and drains the
 * FUpdateOverridePreviousTransformData command queue.
 */
class FVelocitySceneExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FVelocitySceneExtensionUpdater, FVelocitySceneExtension);

public:
	FVelocitySceneExtensionUpdater(FVelocitySceneExtension& InExtension) : Extension(&InExtension) {}

	virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override;
	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override;

private:
	FVelocitySceneExtension* Extension = nullptr;
};
