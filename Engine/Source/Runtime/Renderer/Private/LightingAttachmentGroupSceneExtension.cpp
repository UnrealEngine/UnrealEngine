// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LightingAttachmentGroupSceneExtension.h"

#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneExtension.h"
#include "ScenePrimitiveUpdates.h"
#include "ScenePrivate.h"
#include "StateStream/StateStreamRenderInterface.h"

IMPLEMENT_SCENE_EXTENSION(FLightingAttachmentGroupSceneExtension);

FLightingAttachmentGroupSceneExtension::FLightingAttachmentGroupSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, Attachments(InScene.PrimitiveData)
	, Groups(InScene.PrimitiveData)
{
}

FLightingAttachmentGroupSceneExtension::FLightingAttachment FLightingAttachmentGroupSceneExtension::GetLightingAttachment(SceneData::FPrimitiveId InScenePrimitiveId) const
{
	if (InScenePrimitiveId.IsValid() && Attachments.Contains(InScenePrimitiveId))
	{
		return Attachments[InScenePrimitiveId];
	}

	return FLightingAttachment();
}

void FLightingAttachmentGroupSceneExtension::GatherLightingAttachmentGroupPrimitives(SceneData::FPrimitiveId InScenePrimitiveId, TArray<SceneData::FPrimitiveId, SceneRenderingAllocator>& OutPrimitiveIds) const
{
	OutPrimitiveIds.Add(InScenePrimitiveId);

	if (Groups.Contains(InScenePrimitiveId))
	{
		for (SceneData::FPrimitiveId MemberId : Groups[InScenePrimitiveId].Members)
		{
			checkSlow(!OutPrimitiveIds.Contains(MemberId));
			OutPrimitiveIds.Add(MemberId);
		}
	}
}

FBoxSphereBounds FLightingAttachmentGroupSceneExtension::GetAttachmentGroupBounds(SceneData::FPrimitiveId InScenePrimitiveId) const
{
	const auto PrimitiveBounds = Scene.PrimitiveData.PrimitiveBounds.GetReadView();

	FBoxSphereBounds Bounds = PrimitiveBounds[InScenePrimitiveId].BoxSphereBounds;

	if (Groups.Contains(InScenePrimitiveId))
	{
		for (SceneData::FPrimitiveId MemberId : Groups[InScenePrimitiveId].Members)
		{
			Bounds = Bounds + PrimitiveBounds[MemberId].BoxSphereBounds;
		}
	}

	return Bounds;
}

void FLightingAttachmentGroupSceneExtension::LinkPrimitive(FAttachmentsWriteView& AttachmentsRW, FGroupsWriteView& GroupsRW, const FPrimitiveSceneInfo& SceneInfo, FPrimitiveComponentId InAttachmentRootId)
{
	const SceneData::FPrimitiveId ScenePrimitiveId = SceneInfo.GetSceneDataId();

	if (InAttachmentRootId.IsValid())
	{
		FLightingAttachment& Attachment = AttachmentsRW[ScenePrimitiveId];
		Attachment.RootId = InAttachmentRootId;
		Attachment.ParentId = SceneData::FPrimitiveId();

		// Attach to the group parent if one is currently registered for the root.
		const SceneData::FPrimitiveId ParentScenePrimitiveId = Scene.GetPersistentPrimitiveIndex(InAttachmentRootId);
		if (ParentScenePrimitiveId.IsValid() && GroupsRW.Contains(ParentScenePrimitiveId) && GroupsRW[ParentScenePrimitiveId].bIsGroupParent)
		{
			Attachment.ParentId = ParentScenePrimitiveId;
			GroupsRW[ParentScenePrimitiveId].Members.Add(ScenePrimitiveId);
		}
	}
	else if (SceneInfo.Proxy->LightAttachmentsAsGroup())
	{
		FLightingAttachmentGroup& Group = GroupsRW[ScenePrimitiveId];
		Group.bIsGroupParent = true;

		// Claim any already-registered children waiting on this root.
		for (SceneData::FChunkBitMask::FSetBitIterator It(AttachmentsRW.GetValidMask()); It; ++It)
		{
			const SceneData::FPrimitiveId ChildId { It.GetIndex() };
			FLightingAttachment& Attachment = AttachmentsRW[ChildId];
			if (Attachment.RootId == SceneInfo.PrimitiveComponentId)
			{
				Attachment.ParentId = ScenePrimitiveId;
				Group.Members.Add(ChildId);
			}
		}
	}
}

void FLightingAttachmentGroupSceneExtension::UnlinkPrimitive(FAttachmentsWriteView& AttachmentsRW, FGroupsWriteView& GroupsRW, const FPrimitiveSceneInfo& SceneInfo)
{
	const SceneData::FPrimitiveId ScenePrimitiveId = SceneInfo.GetSceneDataId();

	if (AttachmentsRW.Contains(ScenePrimitiveId) && AttachmentsRW[ScenePrimitiveId].RootId.IsValid())
	{
		FLightingAttachment& Attachment = AttachmentsRW[ScenePrimitiveId];

		// The parent may have unlinked (and cleared its members) earlier in the same update.
		if (Attachment.ParentId.IsValid() && GroupsRW.Contains(Attachment.ParentId))
		{
			GroupsRW[Attachment.ParentId].Members.RemoveSwap(ScenePrimitiveId);
		}

		Attachment = FLightingAttachment();
	}
	else if (GroupsRW.Contains(ScenePrimitiveId) && GroupsRW[ScenePrimitiveId].bIsGroupParent)
	{
		FLightingAttachmentGroup& Group = GroupsRW[ScenePrimitiveId];

		for (SceneData::FPrimitiveId MemberId : Group.Members)
		{
			AttachmentsRW[MemberId].ParentId = SceneData::FPrimitiveId();
		}

		Group = FLightingAttachmentGroup();
	}
}

/**
 * Drives the group lifecycle from the scene change sets: PreSceneUpdate unlinks removed primitives;
 * PostSceneUpdate links added primitives and applies the attachment roots the primitive state stream changed.
 */
class FLightingAttachmentGroupSceneExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FLightingAttachmentGroupSceneExtensionUpdater, FLightingAttachmentGroupSceneExtension);

public:
	FLightingAttachmentGroupSceneExtensionUpdater(FLightingAttachmentGroupSceneExtension& InExtension)
		: Extension(InExtension)
	{
	}

	virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override
	{
		auto AttachmentsRW = Extension.Attachments.GetWriteView();
		auto GroupsRW = Extension.Groups.GetWriteView();

		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.RemovedPrimitiveSceneInfos)
		{
			Extension.UnlinkPrimitive(AttachmentsRW, GroupsRW, *PrimitiveSceneInfo);
		}
	}

	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override
	{
		auto AttachmentsRW = Extension.Attachments.GetWriteView();
		auto GroupsRW = Extension.Groups.GetWriteView();
		auto OcclusionFlagsRW = Extension.Scene.PrimitiveData.OcclusionFlags.GetWriteView();

		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.AddedPrimitiveSceneInfos)
		{
			Extension.LinkPrimitive(AttachmentsRW, GroupsRW, *PrimitiveSceneInfo, PrimitiveSceneInfo->LightingAttachmentRoot);

			if (PrimitiveSceneInfo->LightingAttachmentRoot.IsValid())
			{
				// AddToScene computed the occlusion flags before the attachment root was registered.
				// Must stay synchronous: the flags are consumed by the visibility tasks launched at the end of the scene update.
				OcclusionFlagsRW[PrimitiveSceneInfo->GetSceneDataId()] |= EOcclusionFlags::AllowApproximateOcclusion;
			}
		}

		// Applied after the add loop, preserving unlink -> set -> relink semantics. The primitive stream is FPrimitiveSceneExtension's subscription.
		if (UE::StateStream::FRenderStateStreamConsumer* RenderConsumer = UE::StateStream::GetRenderConsumer(&Extension.Scene))
		{
			RenderConsumer->ForeachDirtyComponents(
				[this, &AttachmentsRW, &GroupsRW, &OcclusionFlagsRW](const UE::StateStream::Primitive::FLightingAttachmentComponent& ComponentData,
					const UE::StateStream::TRenderConsumerContext<UE::StateStream::Primitive::FEntity>& ConsumerContext)
			{
				const SceneData::FPrimitiveId ScenePrimitiveId = ConsumerContext.SceneDataId;
				FPrimitiveSceneInfo& PrimitiveSceneInfo = *Extension.Scene.PrimitiveData.SceneInfos[ScenePrimitiveId];
				Extension.UnlinkPrimitive(AttachmentsRW, GroupsRW, PrimitiveSceneInfo);
				Extension.LinkPrimitive(AttachmentsRW, GroupsRW, PrimitiveSceneInfo, ComponentData.LightingAttachmentRoot);

				uint8& OcclusionFlags = OcclusionFlagsRW[ScenePrimitiveId];
				if (ComponentData.LightingAttachmentRoot.IsValid())
				{
					OcclusionFlags |= EOcclusionFlags::AllowApproximateOcclusion;
				}
				else if (!PrimitiveSceneInfo.Proxy->AllowApproximateOcclusion())
				{
					OcclusionFlags &= ~EOcclusionFlags::AllowApproximateOcclusion;
				}
			});
		}
	}

private:
	FLightingAttachmentGroupSceneExtension& Extension;
};

ISceneExtensionUpdater* FLightingAttachmentGroupSceneExtension::CreateUpdater()
{
	return new FLightingAttachmentGroupSceneExtensionUpdater(*this);
}
