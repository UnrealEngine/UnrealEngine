// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ScenePrimitiveId.h"
#include "PrimitiveComponentId.h"
#include "RHIDefinitions.h"
#include "SceneExtensions.h"
#include "ScenePrimitiveDataRenderer.h"

class FPrimitiveSceneInfo;
class FPrimitiveSceneProxy;
class FScene;

/** Velocity state for a single component. */
class FComponentVelocityData
{
public:

	/** Invalid while the entry lingers for trailing velocity after unregister/removal. */
	SceneData::FPrimitiveId ScenePrimitiveId;
	FMatrix LocalToWorld = FMatrix::Identity;
	FMatrix PreviousLocalToWorld = FMatrix::Identity;
	uint64 LastFrameUpdated = 0;
	bool bPreviousLocalToWorldValid = false;
	bool bRenderTransformTeleported = false;

	bool ResetPreviousTransformIfTeleported()
	{
		if (!bRenderTransformTeleported || !ScenePrimitiveId.IsValid())
		{
			return false;
		}

		PreviousLocalToWorld = LocalToWorld;
		bPreviousLocalToWorldValid = true;
		bRenderTransformTeleported = false;
		return true;
	}
};

/**
 * Tracks primitive transforms so they will be persistent across rendering state recreates.
 */
class FVelocitySceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FVelocitySceneExtension);

public:
	explicit FVelocitySceneExtension(FScene& InScene);

	// Preserve the legacy always-allocated semantics. Narrowing this against platform support is a follow-up.
	static bool ShouldCreateExtension(FScene& InScene) { return true; }
	virtual void InitExtension(FScene& InScene) override;
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	/** True if the primitive should register with the velocity data (dynamic transform on a platform with velocity rendering). */
	static bool ShouldPrimitiveOutputVelocity(const FPrimitiveSceneProxy* Proxy, const FStaticShaderPlatform ShaderPlatform);

	/**
	 * Must be called once per frame, even when there are multiple EndDrawingViewports.
	 */
	void StartFrame();

	/** Records a teleport by component identity so proxy replacement cannot discard it. Render thread only. */
	void RecordPrimitiveTeleport(FPrimitiveComponentId PrimitiveComponentId);

	/** Permanently releases velocity state and pending teleport intent for a component. Render thread only. */
	void ReleaseComponent(FPrimitiveComponentId PrimitiveComponentId);

	/**
	 * Registers (bIsBeingMoved) or unregisters a primitive's velocity tracking. Forwarded from
	 * FScene::UpdatePrimitiveVelocityState_RenderThread.
	 */
	void UpdatePrimitiveVelocityState(FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bIsBeingMoved);

	/**
	 * Looks up the PreviousLocalToWorld state for the given component.  Returns false if none is found (the primitive has never been moved).
	 */
	inline bool GetComponentPreviousLocalToWorld(FPrimitiveComponentId PrimitiveComponentId, FMatrix& OutPreviousLocalToWorld) const
	{
		const FComponentVelocityData* VelocityData = ComponentData.Find(PrimitiveComponentId);

		if (VelocityData && VelocityData->ScenePrimitiveId.IsValid())
		{
			check(VelocityData->bPreviousLocalToWorldValid);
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

		if (VelocityData && VelocityData->ScenePrimitiveId.IsValid())
		{
			check(VelocityData->bPreviousLocalToWorldValid);
			return &VelocityData->PreviousLocalToWorld;
		}

		return nullptr;
	}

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
			VelocityData->LastFrameUpdated = InternalFrameIndex;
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
	friend class FVelocitySceneExtensionUpdater;

	using FRegisteredWriteView = FScenePrimitiveData::TWriteViewDirect<bool>;

	/**
	 * Updates a primitives current LocalToWorld state and registers the primitive with the velocity
	 * tracking. Callers gate on ShouldPrimitiveOutputVelocity. A lingering previous transform is
	 * inherited, giving velocity that spans render-state recreates.
	 */
	void UpdateTransform(FRegisteredWriteView& RegisteredRW, SceneData::FPrimitiveId ScenePrimitiveId, FPrimitiveComponentId PrimitiveComponentId, const FMatrix& LocalToWorld, const FMatrix& PreviousLocalToWorld);

	/**
	 * Unregisters a primitive if it was registered (no-op otherwise). bImmediate drops the tracked
	 * transform entry outright; otherwise the entry lingers for trailing velocity until trimmed.
	 */
	void RemovePrimitive(FRegisteredWriteView& RegisteredRW, SceneData::FPrimitiveId ScenePrimitiveId, FPrimitiveComponentId PrimitiveComponentId, bool bImmediate);

	uint64 InternalFrameIndex = 0;
	TMap<FPrimitiveComponentId, FComponentVelocityData> ComponentData;
	TSet<FPrimitiveComponentId> PendingTeleportIds;
	/** True while the primitive has velocity tracking registered & the primitive is live in the scene. */
	FScenePrimitiveData::TDataArrayDirect<bool> RegisteredPrimitives;
};

/**
 * Drives the velocity-data primitive lifecycle from the scene change sets:
 * PreSceneUpdate handles removes; PostSceneUpdate registers added primitives and applies the
 * previous transform overrides and teleports from the primitive state stream.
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
