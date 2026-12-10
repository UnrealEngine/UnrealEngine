// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScenePrimitiveId.h"
#include "PrimitiveComponentId.h"
#include "SceneExtensions.h"
#include "ScenePrimitiveDataRenderer.h"

class FPrimitiveSceneInfo;

/**
 * Tracks the lighting attachment groups in the scene: components with bLightAttachmentsAsGroup (group parents)
 * and their attach children (primitives with a LightingAttachmentRoot). The group is treated as a single unit by
 * per-object shadow setup, capsule shadows and the indirect lighting cache.
 * Group lifecycle is driven entirely by the extension updater from the scene change sets; component ids are only
 * translated at registration time, all runtime queries are keyed by persistent primitive index.
 */
class FLightingAttachmentGroupSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FLightingAttachmentGroupSceneExtension);

public:
	FLightingAttachmentGroupSceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene) { return true; }
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	/** Per-primitive attachment state. */
	struct FLightingAttachment
	{
		/** The attachment root component id. Invalid for primitives that are not lighting-attached. */
		FPrimitiveComponentId RootId;

		/** The group parent primitive. Valid iff a bLightAttachmentsAsGroup parent for RootId is currently registered. */
		SceneData::FPrimitiveId ParentId;
	};

	/** The attachment state of a primitive. Returns defaults for primitives that are not lighting-attached. */
	FLightingAttachment GetLightingAttachment(SceneData::FPrimitiveId InScenePrimitiveId) const;

	/**
	 * Builds an array of all primitives in the given primitive's attachment group, the primitive itself first.
	 * Group members are only appended for registered group parents.
	 */
	void GatherLightingAttachmentGroupPrimitives(SceneData::FPrimitiveId InScenePrimitiveId, TArray<SceneData::FPrimitiveId, SceneRenderingAllocator>& OutPrimitiveIds) const;

	/**
	 * Cumulative bounds of the given primitive and all primitives in its attachment group.
	 * For anything but registered group parents this is just the primitive's own bounds.
	 */
	FBoxSphereBounds GetAttachmentGroupBounds(SceneData::FPrimitiveId InScenePrimitiveId) const;

	/** Declares the read access a declared task needs to call the attachment queries above. */
	SceneData::FParameters& DeclareReadAccess(SceneData::FParameters& Params) const
	{
		return Params.Read(Attachments).Read(Groups);
	}

private:
	friend class FLightingAttachmentGroupSceneExtensionUpdater;

	/** Per-parent group state. */
	struct FLightingAttachmentGroup
	{
		/** The primitives in the attachment group. Expected to be small. */
		TArray<SceneData::FPrimitiveId> Members;

		/** True while the primitive is registered as a group parent. Sparse entries linger until the primitive leaves the scene. */
		bool bIsGroupParent = false;
	};

	/** Attachment state for lighting-attached primitives, keyed by the child primitive. */
	FScenePrimitiveData::TDataArraySparse<FLightingAttachment> Attachments;

	/** Group state, keyed by the group parent primitive. */
	FScenePrimitiveData::TDataArraySparse<FLightingAttachmentGroup> Groups;

	using FAttachmentsWriteView = decltype(Attachments.GetWriteView());
	using FGroupsWriteView = decltype(Groups.GetWriteView());

	void LinkPrimitive(FAttachmentsWriteView& AttachmentsRW, FGroupsWriteView& GroupsRW, const FPrimitiveSceneInfo& SceneInfo, FPrimitiveComponentId InAttachmentRootId);
	void UnlinkPrimitive(FAttachmentsWriteView& AttachmentsRW, FGroupsWriteView& GroupsRW, const FPrimitiveSceneInfo& SceneInfo);
};
