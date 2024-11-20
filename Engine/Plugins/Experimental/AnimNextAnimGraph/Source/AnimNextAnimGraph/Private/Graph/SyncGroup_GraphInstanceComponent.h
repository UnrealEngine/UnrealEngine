// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/TraitPtr.h"
#include "TraitInterfaces/IUpdate.h"
#include "Graph/GraphInstanceComponent.h"

namespace UE::AnimNext
{
	namespace Private
	{
		struct FSyncGroupState;
	}

	struct FSyncGroupParameters;

	/**
	 * FSyncGroupGraphInstanceComponent
	 *
	 * This component maintains the necessary state to support group based synchronization.
	 */
	struct FSyncGroupGraphInstanceComponent : public FGraphInstanceComponent
	{
		DECLARE_ANIM_GRAPH_INSTANCE_COMPONENT(FSyncGroupGraphInstanceComponent)

		explicit FSyncGroupGraphInstanceComponent(FAnimNextGraphInstance& InOwnerInstance);
		~FSyncGroupGraphInstanceComponent();

		void RegisterWithGroup(const FSyncGroupParameters& GroupParameters, const FWeakTraitPtr& TraitPtr, const FTraitUpdateState& TraitState);

		// FGraphInstanceComponent impl
		virtual void PreUpdate(FExecutionContext& Context) override;
		virtual void PostUpdate(FExecutionContext& Context) override;

	private:
		// A map of sync group name -> group index
		TMap<FName, int32> SyncGroupMap;

		// A list of groups and their data
		TArray<Private::FSyncGroupState> SyncGroups;

		// The number of members in the largest group
		uint32 MaxNumMembers = 0;
	};
}
