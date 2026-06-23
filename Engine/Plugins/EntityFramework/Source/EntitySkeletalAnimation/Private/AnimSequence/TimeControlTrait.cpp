// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimeControlTrait.h"

#include "Animation/AnimTypes.h"
#include "TraitCore/ExecutionContext.h"
#include "TraitInterfaces/ITimelinePlayer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TimeControlTrait)

namespace UE::UAF
{
	AUTO_REGISTER_ANIM_TRAIT(FTimeControlTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(ITimeline) \
		GeneratorMacro(IUpdate) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FTimeControlTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FTimeControlTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		TTraitBinding<IUpdate> Super;
		if (Binding.GetStackInterfaceSuper(Super))
		{
			Super.PreUpdate(Context, TraitState);
		}

		// Handle a stop request by forcing a relevancy-reset
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->ProcessedCurrentTimeRequest != SharedData->GetCurrentTimeRequestCounter(Binding))
		{
			// Reset to initial state
			Binding.OnBecomeRelevant(Context, TraitState);

			// Jump to new time
			TTraitBinding<ITimelinePlayer> TimelinePlayerBinding;
			Binding.GetStackInterface(TimelinePlayerBinding);
			TimelinePlayerBinding.AdvanceBy(Context, SharedData->GetCurrentTimeRequest(Binding), false);

			InstanceData->ProcessedCurrentTimeRequest = SharedData->GetCurrentTimeRequestCounter(Binding);
		}
	}

	bool FTimeControlTrait::GetState(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineState& OutTimelineState) const
	{
		TTraitBinding<ITimeline> Super;
		if (Binding.GetStackInterfaceSuper(Super))
		{
			if (Super.GetState(Context, OutTimelineState))
			{
				const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
				if (!SharedData->GetbPlaying(Binding))
				{
					OutTimelineState = OutTimelineState.WithPlayRate(0.0f);
				}
				else
				{
					OutTimelineState = OutTimelineState.WithPlayRate(1.0f);
				}
			}

			return true;
		}

		return false;
	}
}
