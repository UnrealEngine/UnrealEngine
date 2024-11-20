// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimationAsset.h"
#include "TraitCore/ITraitInterface.h"
#include "TraitCore/TraitBinding.h"
#include "TraitInterfaces/ITimeline.h"

class FMarkerTickContext;

namespace UE::AnimNext
{
	// Encapsulates the parameters that control sync group behavior
	struct FSyncGroupParameters
	{
		// The group name to belong to (if None, syncing is disabled)
		FName GroupName;

		// The role within the group
		TEnumAsByte<EAnimGroupRole::Type> GroupRole = EAnimGroupRole::CanBeLeader;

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
