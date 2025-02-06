// Copyright Epic Games, Inc. All Rights Reserved.

#include "Traits/SynchronizeUsingGroups.h"

#include "AnimNextDataInterfacePayload.h"
#include "Graph/SyncGroup_GraphInstanceComponent.h"
#include "GraphInterfaces/AnimNextNativeDataInterface_SynchronizeUsingGroups.h"

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FSynchronizeUsingGroupsTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IGraphFactory) \
		GeneratorMacro(IGroupSynchronization) \
		GeneratorMacro(ITimeline) \
		GeneratorMacro(IUpdate) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FSynchronizeUsingGroupsTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FSynchronizeUsingGroupsTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		TTraitBinding<ITimeline> TimelineTrait;
		bHasTimeline = Binding.GetStackInterface(TimelineTrait);
	}

	void FSynchronizeUsingGroupsTrait::OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::OnBecomeRelevant(Context, Binding, TraitState);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		InstanceData->bHasReachedFullWeight = false;
	}

	void FSynchronizeUsingGroupsTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		if (!InstanceData->bHasTimeline)
		{
			// If we don't have a timeline on the trait stack, there is nothing to synchronize
			IUpdate::PreUpdate(Context, Binding, TraitState);
			return;
		}

		TTraitBinding<IGroupSynchronization> GroupSyncTrait;
		Binding.GetStackInterface(GroupSyncTrait);

		const FSyncGroupParameters GroupParameters = GroupSyncTrait.GetGroupParameters(Context);
		const bool bHasGroupName = !GroupParameters.GroupName.IsNone();

		// If we have a group name, we are active
		// Freeze the timeline, our sync group will control it
		InstanceData->bFreezeTimeline = bHasGroupName;
		InstanceData->bHasReachedFullWeight |= FAnimWeight::IsFullWeight(TraitState.GetTotalWeight());

		// Forward the PreUpdate call, if the timeline attempts to update, we'll do nothing if we are frozen
		IUpdate::PreUpdate(Context, Binding, TraitState);

		if (!bHasGroupName)
		{
			// If no group name is specified, this trait is inactive
			return;
		}

		// Append this trait to our group, we'll need to synchronize it
		FSyncGroupGraphInstanceComponent& Component = Context.GetComponent<FSyncGroupGraphInstanceComponent>();
		Component.RegisterWithGroup(GroupParameters, Binding.GetTraitPtr(), TraitState);
	}

	FSyncGroupParameters FSynchronizeUsingGroupsTrait::GetGroupParameters(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding) const
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();

		FSyncGroupParameters Parameters;
		Parameters.GroupName = SharedData->GetGroupName(Binding);
		Parameters.GroupRole = SharedData->GetGroupRole(Binding);
		Parameters.bMatchSyncPoint = SharedData->GetbMatchSyncPoint(Binding);

		// When the role is set to TransitionLeader or TransitionFollower, we will not be part of a sync group until we are full weight
		// meaning we ignore the sync group while blending in, but not while blending out
		if (Parameters.GroupRole == EAnimGroupSynchronizationRole::TransitionLeader || Parameters.GroupRole == EAnimGroupSynchronizationRole::TransitionFollower)
		{
			const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

			if (InstanceData->bHasReachedFullWeight)
			{
				Parameters.GroupName = NAME_None;
			}
		}

		return Parameters;
	}

	void FSynchronizeUsingGroupsTrait::AdvanceBy(FExecutionContext& Context, const TTraitBinding<IGroupSynchronization>& Binding, float DeltaTime) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		if (!InstanceData->bHasTimeline)
		{
			return;	//  No timeline on the trait stack, nothing to synchronize
		}

		// When the group advances the timeline, we thaw it to advance
		InstanceData->bFreezeTimeline = false;

		TTraitBinding<ITimeline> TimelineTrait;
		Binding.GetStackInterface(TimelineTrait);

		TimelineTrait.AdvanceBy(Context, DeltaTime);

		InstanceData->bFreezeTimeline = true;
	}

	void FSynchronizeUsingGroupsTrait::AdvanceBy(FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, float DeltaTime) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->bFreezeTimeline)
		{
			return;	// If the timeline is frozen, we don't advance
		}

		ITimeline::AdvanceBy(Context, Binding, DeltaTime);
	}

	void FSynchronizeUsingGroupsTrait::CreatePayloadForObject(FExecutionContext& Context, const TTraitBinding<IGraphFactory>& Binding, const UObject* InObject, FAnimNextDataInterfacePayload& InOutPayload) const
	{
		IGraphFactory::CreatePayloadForObject(Context, Binding, InObject, InOutPayload);

		TTraitBinding<IGroupSynchronization> GroupSyncTrait;
		Binding.GetStackInterface(GroupSyncTrait);

		const FSyncGroupParameters GroupParameters = GroupSyncTrait.GetGroupParameters(Context);

		FInstancedStruct SyncGroupPayload;
		auto& NativeInterface = SyncGroupPayload.InitializeAs<FAnimNextNativeDataInterface_SynchronizeUsingGroups>();
		NativeInterface.GroupName = GroupParameters.GroupName;
		NativeInterface.GroupRole = GroupParameters.GroupRole;
		NativeInterface.MatchSyncPoint = GroupParameters.bMatchSyncPoint;

		InOutPayload.AddNative(MoveTemp(SyncGroupPayload));
	}
}
