// Copyright Epic Games, Inc. All Rights Reserved.

#include "EasingModifierTrait.h"

#include "Animation/AnimTypes.h"
#include "TraitCore/ExecutionContext.h"
#include "EvaluationVM/Tasks/BlendKeyframes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EasingModifierTrait)

namespace UE::UAF
{
	AUTO_REGISTER_ANIM_TRAIT(FEasingModifierTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \
		GeneratorMacro(IEvaluate) \
		GeneratorMacro(IHierarchy) \
		GeneratorMacro(IUpdateTraversal) \
		GeneratorMacro(ITimeline) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FEasingModifierTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FEasingModifierTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();

		// We always have our children preallocated
		Source = Context.AllocateNodeInstance(Binding, SharedData->GetSource(Binding));
		Target = Context.AllocateNodeInstance(Binding, SharedData->GetTarget(Binding));

		// Flag as newly relevant when constructed
		bNewlyRelevantTarget = true;
	}

	void FEasingModifierTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		if (InstanceData->bRelevantSource && InstanceData->bRelevantTarget)
		{
			// We have two children, interpolate them
			const float BlendWeightB = InstanceData->BlendWeight;

			// TODO: Support additive blend
			Context.AppendTask(FAnimNextBlendTwoKeyframesTask::Make(BlendWeightB));
		}
		else
		{
			// We have only one child that is active, do nothing
		}
	}

	void FEasingModifierTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::PreUpdate(Context, Binding, TraitState);

		// Precalc weight relevancy
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();

		InstanceData->BlendWeight = SharedData->GetBlendWeight(Binding);
		const float BlendWeightTarget = InstanceData->BlendWeight;
		const float BlendWeightSource = 1.0f - BlendWeightTarget;

		InstanceData->bRelevantSource = FAnimWeight::IsRelevant(BlendWeightSource);
		InstanceData->bRelevantTarget = FAnimWeight::IsRelevant(BlendWeightTarget);
	}

	void FEasingModifierTrait::QueueChildrenForTraversal(FUpdateTraversalContext& Context, const TTraitBinding<IUpdateTraversal>& Binding, const FTraitUpdateState& TraitState, FUpdateTraversalQueue& TraversalQueue) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// We always traverse our children to ensure that timelines get ticked regardless of relevancy
		// TODO: Will we mask out notifies in this case with zero weight?
		const float BlendWeightSource = 1.0f - InstanceData->BlendWeight;
		TraversalQueue.Push(InstanceData->Source, TraitState.WithWeight(BlendWeightSource));

		const float BlendWeightTarget = InstanceData->BlendWeight;
		TraversalQueue.Push(InstanceData->Target, TraitState.WithWeight(BlendWeightTarget).AsNewlyRelevant(InstanceData->bNewlyRelevantTarget));

		// Make sure we only forward as newly-relevant once - our branches are always relevant
		// Note we also dont forward to sources as they may have already been existing prior to a stack reordering
		InstanceData->bNewlyRelevantTarget = false;
	}

	uint32 FEasingModifierTrait::GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const
	{
		return 2;
	}

	void FEasingModifierTrait::GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->bRelevantSource)
		{
			Children.Add(InstanceData->Source);
		}
		else
		{
			Children.Add(FTraitPtr());
		}

		if (InstanceData->bRelevantTarget)
		{
			Children.Add(InstanceData->Target);
		}
		else
		{
			Children.Add(FTraitPtr());
		}
	}

	void FEasingModifierTrait::GetSyncMarkers(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineSyncMarkerArray& OutSyncMarkers) const 
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// Forward to target
		FTraitStackBinding GraphStackBinding;
		Context.GetStack(InstanceData->Target, GraphStackBinding);

		TTraitBinding<ITimeline> Timeline;
		FTraitStackBinding StackBinding;
		if (IHierarchy::GetForwardedStackInterface<ITimeline>(Context, GraphStackBinding, StackBinding, Timeline))
		{
			Timeline.GetSyncMarkers(Context, OutSyncMarkers);
		}
	}

	bool FEasingModifierTrait::GetState(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineState& OutTimelineState) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// Forward to target
		FTraitStackBinding GraphStackBinding;
		Context.GetStack(InstanceData->Target, GraphStackBinding);

		TTraitBinding<ITimeline> Timeline;
		FTraitStackBinding StackBinding;
		if (IHierarchy::GetForwardedStackInterface<ITimeline>(Context, GraphStackBinding, StackBinding, Timeline))
		{
			return Timeline.GetState(Context, OutTimelineState);
		}

		return false;
	}

	bool FEasingModifierTrait::GetDelta(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineDelta& OutTimelineDelta) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// Forward to target
		FTraitStackBinding GraphStackBinding;
		Context.GetStack(InstanceData->Target, GraphStackBinding);

		TTraitBinding<ITimeline> Timeline;
		FTraitStackBinding StackBinding;
		if (IHierarchy::GetForwardedStackInterface<ITimeline>(Context, GraphStackBinding, StackBinding, Timeline))
		{
			return Timeline.GetDelta(Context, OutTimelineDelta);
		}

		return false;
	}
}
