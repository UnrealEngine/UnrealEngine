// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimationAsset.h"
#include "TraitCore/Trait.h"
#include "TraitInterfaces/IGroupSynchronization.h"
#include "TraitInterfaces/IUpdate.h"
#include "TraitInterfaces/ITimeline.h"

#include "SynchronizeUsingGroups.generated.h"

USTRUCT(meta = (DisplayName = "Synchronize Using Groups"))
struct FAnimNextSynchronizeUsingGroupsTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	// The group name
	// If no name is provided, this trait is inactive
	UPROPERTY(EditAnywhere, Category = "Default", meta = (Inline))
	FName GroupName;

	// The role this player can assume within the group
	UPROPERTY(EditAnywhere, Category = "Default", meta = (Inline))
	TEnumAsByte<EAnimGroupRole::Type> GroupRole = EAnimGroupRole::CanBeLeader;

	// Whether or not to match the group sync point when joining as leader
	// When disabled, the leader will snap the position of the group to its current position
	UPROPERTY(EditAnywhere, Category = "Default", meta = (Inline))
	bool bMatchSyncPoint = true;
};

namespace UE::AnimNext
{
	/**
	 * FSynchronizeUsingGroupsTrait
	 * 
	 * A trait that synchronizes animation sequence playback using named groups.
	 */
	struct FSynchronizeUsingGroupsTrait : FAdditiveTrait, IUpdate, IGroupSynchronization, ITimeline
	{
		DECLARE_ANIM_TRAIT(FSynchronizeUsingGroupsTrait, 0x6d318931, FAdditiveTrait)

		using FSharedData = FAnimNextSynchronizeUsingGroupsTraitSharedData;

		struct FInstanceData : FTraitInstanceData
		{
			bool bFreezeTimeline = false;
			bool bHasReachedFullWeight = false;
		};

		// IUpdate impl
		virtual void OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;
		virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;

		// IGroupSynchronization impl
		virtual FSyncGroupParameters GetGroupParameters(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding) const override;
		virtual void AdvanceBy(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding, float DeltaTime) const override;

		// ITimeline impl
		virtual void AdvanceBy(FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, float DeltaTime) const override;
	};
}
