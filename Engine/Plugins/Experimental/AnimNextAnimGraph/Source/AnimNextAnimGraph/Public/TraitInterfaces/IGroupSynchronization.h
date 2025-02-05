// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"
#include "TraitInterfaces/ITimeline.h"

#include "IGroupSynchronization.generated.h"

class FMarkerTickContext;

UENUM(BlueprintType)
enum class EAnimGroupSynchronizationRole : uint8
{
	/** This node can be the leader, as long as it has a higher blend weight than the previous best leader. */
	CanBeLeader,
		
	/** This node will always be a follower (unless there are only followers, in which case the first one ticked wins). */
	AlwaysFollower,

	/** This node will always be a leader (if more than one node is AlwaysLeader, the last one ticked wins). */
	AlwaysLeader,

	/** This node will be excluded from the sync group while blending in. Once blended in it will be the sync group leader until blended out*/
	TransitionLeader,

	/** This node will be excluded from the sync group while blending in. Once blended in it will be a follower until blended out*/
	TransitionFollower,

	/** This node will always be a leader. If it fails to be ticked as a leader it will be run as ungrouped asset player (EAnimSyncMethod::DoNotSync) .*/
	ExclusiveAlwaysLeader,
};

namespace UE::AnimNext
{
	// Encapsulates the parameters that control sync group behavior
	struct FSyncGroupParameters
	{
		// The group name to belong to (if None, syncing is disabled)
		FName GroupName;

		// The role within the group
		EAnimGroupSynchronizationRole GroupRole = EAnimGroupSynchronizationRole::CanBeLeader;

		// Whether or not to match the group sync point when joining as leader
		// When disabled, the leader will snap the position of the group to its current position
		bool bMatchSyncPoint = true;
	};

	/**
	 * IGroupSynchronization
	 *
	 * This interface exposes group synchronization related information and behavior.
	 */
	struct ANIMNEXTANIMGRAPH_API IGroupSynchronization : ITraitInterface
	{
		DECLARE_ANIM_TRAIT_INTERFACE(IGroupSynchronization, 0xf607d0fd)

		// Returns the group parameters used for synchronization
		virtual FSyncGroupParameters GetGroupParameters(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding) const;

		// Called by the sync group graph instance component to advance time
		virtual void AdvanceBy(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding, float DeltaTime) const;

#if WITH_EDITOR
		virtual const FText& GetDisplayName() const override;
		virtual const FText& GetDisplayShortName() const override;
#endif // WITH_EDITOR
	};

	/**
	 * Specialization for trait binding.
	 */
	template<>
	struct TTraitBinding<IGroupSynchronization> : FTraitBinding
	{
		// @see IGroupSynchronization::GetGroupParameters
		FSyncGroupParameters GetGroupParameters(FExecutionContext& Context) const
		{
			return GetInterface()->GetGroupParameters(Context, *this);
		}

		// @see IGroupSynchronization::AdvanceBy
		void AdvanceBy(FExecutionContext& Context, float DeltaTime) const
		{
			GetInterface()->AdvanceBy(Context, *this, DeltaTime);
		}

	protected:
		const IGroupSynchronization* GetInterface() const { return GetInterfaceTyped<IGroupSynchronization>(); }
	};
}
