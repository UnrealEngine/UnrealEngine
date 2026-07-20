// Copyright Epic Games, Inc. All Rights Reserved.

#include "LightingAttachmentGroupSceneExtension.h"

#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "ScenePrimitiveUpdates.h"
#include "ScenePrivate.h"

IMPLEMENT_SCENE_EXTENSION(FLightingAttachmentGroupSceneExtension);

FLightingAttachmentGroupSceneExtension::FLightingAttachmentGroupSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, Attachments(InScene.PrimitiveData)
	, Groups(InScene.PrimitiveData)
{
}

FLightingAttachmentGroupSceneExtension::FLightingAttachment FLightingAttachmentGroupSceneExtension::GetLightingAttachment(FPersistentPrimitiveIndex InPersistentIndex) const
{
	if (InPersistentIndex.IsValid() && Attachments.Contains(InPersistentIndex))
	{
		return Attachments[InPersistentIndex];
	}

	return FLightingAttachment();
}

void FLightingAttachmentGroupSceneExtension::GatherLightingAttachmentGroupPrimitives(FPersistentPrimitiveIndex InPersistentIndex, TArray<FPersistentPrimitiveIndex, SceneRenderingAllocator>& OutPrimitiveIds) const
{
	OutPrimitiveIds.Add(InPersistentIndex);

	if (Groups.Contains(InPersistentIndex))
	{
		for (FPersistentPrimitiveIndex MemberId : Groups[InPersistentIndex].Members)
		{
			checkSlow(!OutPrimitiveIds.Contains(MemberId));
			OutPrimitiveIds.Add(MemberId);
		}
	}
}

FBoxSphereBounds FLightingAttachmentGroupSceneExtension::GetAttachmentGroupBounds(FPersistentPrimitiveIndex InPersistentIndex) const
{
	const FPrimitiveSceneInfo* SceneInfo = Scene.GetPrimitiveSceneInfo(InPersistentIndex);

	FBoxSphereBounds Bounds = Scene.PrimitiveBounds[SceneInfo->GetIndex()].BoxSphereBounds;

	if (Groups.Contains(InPersistentIndex))
	{
		for (FPersistentPrimitiveIndex MemberId : Groups[InPersistentIndex].Members)
		{
			Bounds = Bounds + Scene.PrimitiveBounds[Scene.GetPrimitiveSceneInfo(MemberId)->GetIndex()].BoxSphereBounds;
		}
	}

	return Bounds;
}

void FLightingAttachmentGroupSceneExtension::LinkPrimitive(FAttachmentsWriteView& AttachmentsRW, FGroupsWriteView& GroupsRW, const FPrimitiveSceneInfo& SceneInfo, FPrimitiveComponentId InAttachmentRootId)
{
	const FPersistentPrimitiveIndex PersistentIndex = SceneInfo.GetPersistentIndex();

	if (InAttachmentRootId.IsValid())
	{
		FLightingAttachment& Attachment = AttachmentsRW[PersistentIndex];
		Attachment.RootId = InAttachmentRootId;
		Attachment.ParentId = FPersistentPrimitiveIndex();

		// Attach to the group parent if one is currently registered for the root.
		const FPersistentPrimitiveIndex ParentId = Scene.GetPersistentPrimitiveIndex(InAttachmentRootId);
		if (ParentId.IsValid() && GroupsRW.Contains(ParentId) && GroupsRW[ParentId].bIsGroupParent)
		{
			Attachment.ParentId = ParentId;
			GroupsRW[ParentId].Members.Add(PersistentIndex);
		}
	}
	else if (SceneInfo.Proxy->LightAttachmentsAsGroup())
	{
		FLightingAttachmentGroup& Group = GroupsRW[PersistentIndex];
		Group.bIsGroupParent = true;

		// Claim any already-registered children waiting on this root.
		for (SceneData::FChunkBitMask::FSetBitIterator It(AttachmentsRW.GetValidMask()); It; ++It)
		{
			const FPersistentPrimitiveIndex ChildId { It.GetIndex() };
			FLightingAttachment& Attachment = AttachmentsRW[ChildId];
			if (Attachment.RootId == SceneInfo.PrimitiveComponentId)
			{
				Attachment.ParentId = PersistentIndex;
				Group.Members.Add(ChildId);
			}
		}
	}
}

void FLightingAttachmentGroupSceneExtension::UnlinkPrimitive(FAttachmentsWriteView& AttachmentsRW, FGroupsWriteView& GroupsRW, const FPrimitiveSceneInfo& SceneInfo)
{
	const FPersistentPrimitiveIndex PersistentIndex = SceneInfo.GetPersistentIndex();

	if (AttachmentsRW.Contains(PersistentIndex) && AttachmentsRW[PersistentIndex].RootId.IsValid())
	{
		FLightingAttachment& Attachment = AttachmentsRW[PersistentIndex];

		// The parent may have unlinked (and cleared its members) earlier in the same update.
		if (Attachment.ParentId.IsValid() && GroupsRW.Contains(Attachment.ParentId))
		{
			GroupsRW[Attachment.ParentId].Members.RemoveSwap(PersistentIndex);
		}

		Attachment = FLightingAttachment();
	}
	else if (GroupsRW.Contains(PersistentIndex) && GroupsRW[PersistentIndex].bIsGroupParent)
	{
		FLightingAttachmentGroup& Group = GroupsRW[PersistentIndex];

		for (FPersistentPrimitiveIndex MemberId : Group.Members)
		{
			AttachmentsRW[MemberId].ParentId = FPersistentPrimitiveIndex();
		}

		Group = FLightingAttachmentGroup();
	}
}

/**
 * Drives the group lifecycle from the scene change sets: PreSceneUpdate unlinks removed primitives;
 * PostSceneUpdate links added primitives and drains the FUpdateAttachmentRootData command queue.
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

		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.AddedPrimitiveSceneInfos)
		{
			Extension.LinkPrimitive(AttachmentsRW, GroupsRW, *PrimitiveSceneInfo, PrimitiveSceneInfo->LightingAttachmentRoot);

			if (PrimitiveSceneInfo->LightingAttachmentRoot.IsValid())
			{
				// AddToScene computed the occlusion flags before the attachment root was registered.
				// Must stay synchronous: the flags are consumed by the visibility tasks launched at the end of the scene update.
				Extension.Scene.PrimitiveOcclusionFlags[PrimitiveSceneInfo->GetIndex()] |= EOcclusionFlags::AllowApproximateOcclusion;
			}
		}

		// Drain the attachment-root update queue after the add loop, preserving unlink -> set -> relink semantics.
		for (const auto& Item : ChangeSet.PrimitiveUpdates.GetRangeView<FUpdateAttachmentRootData>())
		{
			Extension.UnlinkPrimitive(AttachmentsRW, GroupsRW, *Item.SceneInfo);
			Extension.LinkPrimitive(AttachmentsRW, GroupsRW, *Item.SceneInfo, Item.Payload.Value);

			uint8& OcclusionFlags = Extension.Scene.PrimitiveOcclusionFlags[Item.SceneInfo->GetIndex()];
			if (Item.Payload.Value.IsValid())
			{
				OcclusionFlags |= EOcclusionFlags::AllowApproximateOcclusion;
			}
			else if (!Item.SceneInfo->Proxy->AllowApproximateOcclusion())
			{
				OcclusionFlags &= ~EOcclusionFlags::AllowApproximateOcclusion;
			}
		}
	}

private:
	FLightingAttachmentGroupSceneExtension& Extension;
};

ISceneExtensionUpdater* FLightingAttachmentGroupSceneExtension::CreateUpdater()
{
	return new FLightingAttachmentGroupSceneExtensionUpdater(*this);
}
