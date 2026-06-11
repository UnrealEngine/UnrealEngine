// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayerStackTrait.h"

#include "EntityModifierStackAsset.h"
#include "Module/AnimNextModuleInstance.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"
#include "Factory/AnimGraphFactory.h"
#include "Module/ModuleEvents.h"
#include "TraitCore/NodeInstance.h"
#include "TraitInterfaces/IGraphFactory.h"
#include "TraitInterfaces/ITimeline.h"
#include "Graph/VirtualValueBundle_ExternalGraph.h"

void FUAFLayerStackElementDesc::AddStructReferencedObjects(FReferenceCollector& Collector) const
{
	WeakGraphReference.AddReferencedObjects(Collector);
}

void FUAFLayerStackElementProxy::AddStructReferencedObjects(FReferenceCollector& Collector) const
{
	if (GraphInstance.IsValid())
	{
		Collector.AddPropertyReferencesWithStructARO(FAnimNextGraphInstance::StaticStruct(), GraphInstance.Get());
	}
}

namespace UE::UAF
{

AUTO_REGISTER_ANIM_TRAIT(FLayerStackTrait)

// Trait implementation boilerplate
#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(IUpdate) \
	GeneratorMacro(IEvaluate) \
	GeneratorMacro(IHierarchy) \
	GeneratorMacro(IUpdateTraversal) \
	GeneratorMacro(IGarbageCollection) \

#define TRAIT_EVENT_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(FLayerStackTrait::OnRefreshEvent) \

GENERATE_ANIM_TRAIT_IMPLEMENTATION(FLayerStackTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, TRAIT_EVENT_ENUMERATOR)
#undef TRAIT_INTERFACE_ENUMERATOR
#undef TRAIT_EVENT_ENUMERATOR


ETraitStackPropagation FLayerStackTrait::OnRefreshEvent(const FExecutionContext& Context, FTraitBinding& Binding, FLayerStack_RefreshEvent& Event) const
{
	// TODO: differentiate this stack via identifier

	FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

	// Map old entries to new:
	// Stash old entries, using the skeletal_animation as a key to preserve continuity across updates
	TMap<FUAFLayerStackElementDesc, FUAFLayerStackElementProxy, TInlineSetAllocator<8>> OldEntriesMap;
	OldEntriesMap.Reserve(Event.Elements.Num());
	for (const FUAFLayerStackElement& OldElement : InstanceData->Elements)
	{
		OldEntriesMap.Add(OldElement.ElementDesc, OldElement.Proxy);
	}

	// Copy over new entries
	InstanceData->Elements = MoveTemp(Event.Elements);

	// Relink existing graph instances for continuity
	for (FUAFLayerStackElement& Element : InstanceData->Elements)
	{
		Element.Proxy = OldEntriesMap.FindRef(Element.ElementDesc);
	}

	InstanceData->bRefreshRequested = true;

	return ETraitStackPropagation::Stop;
}

void FLayerStackTrait::RefreshElements(FExecutionContext& Context, const FTraitBinding& Binding) const
{
	FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

	for (int32 ElementIndex = 0; ElementIndex < InstanceData->Elements.Num(); ++ElementIndex)
	{
		FUAFLayerStackElement& Element = InstanceData->Elements[ElementIndex];
		
		if (!Element.Proxy.IsInitialized())
		{
			

			FAnimNextGraphInstance& Owner = Binding.GetTraitPtr().GetNodeInstance()->GetOwner();

			if (Element.ElementDesc.WeakGraphReference.IsValid())
			{
				// Use user-specified instance if it is requested
				Element.Proxy.GraphInstance = Element.ElementDesc.WeakGraphReference.GetOrAllocate(Context, Binding);

				if (Element.Proxy.GraphInstance.IsValid())
				{
					// Cache child ptr
					Element.Proxy.GraphChildPtr = Element.Proxy.GraphInstance->GetGraphRootPtr();
				}
			}
			else
			{
				// Create requested user graph if we are to own it
				FAnimNextFactoryParams Params;
				const UUAFAnimGraph* AnimationGraph = IGraphFactory::GetOrBuildGraph(Context, Binding, Element.ElementDesc.Asset, Params);
				if (AnimationGraph != nullptr)
				{
					Element.Proxy.GraphInstance = AnimationGraph->AllocateInstance(
					{
						.SystemReference = Context.GetRootGraphInstance().GetModuleInstance()->GetReference(),
						.ParentGraphInstance = Owner.AsShared(),
					},
					MoveTemp(Params));
					
					if (Element.Proxy.GraphInstance.IsValid())
					{
#if WITH_EDITOR
						Element.Proxy.GraphInstance->SetDebugName(FName(Element.ElementDesc.Asset.Get().GetName()));
#endif

						// Cache child ptr
						Element.Proxy.GraphChildPtr = Element.Proxy.GraphInstance->GetGraphRootPtr();
					}
				}
			}
			
			// TODO: ensure that layer graph implements FUAFLayerIncomingValue?
			
			if (Element.Proxy.GraphChildPtr.IsValid())
			{
				FTraitStackBinding GraphStackBinding;
				Context.GetStack(Element.Proxy.GraphChildPtr, GraphStackBinding);

				TTraitBinding<ITimeline> Timeline;
				FTraitStackBinding StackBinding;
				if (IHierarchy::GetForwardedStackInterface<ITimeline>(Context, GraphStackBinding, StackBinding, Timeline))
				{
					Element.Proxy.Flags |= FUAFLayerStackElementProxy::EFlags::HasTimeline;
				}
			}
			
			Element.Proxy.Flags |= FUAFLayerStackElementProxy::EFlags::IsInitialized;

			// If we have newly created this root, we need to tell it to be relevant
			if (ElementIndex == InstanceData->Elements.Num() - 1)
			{
				InstanceData->bNewRoot = true;
			}
		}
	}

	// We may have a new root
	if (InstanceData->Elements.Num() && InstanceData->Elements.Last().Proxy.GraphInstance.IsValid())
	{
		InstanceData->RootGraphInstance = InstanceData->Elements.Last().Proxy.GraphInstance;
	}
	else
	{
		InstanceData->RootGraphInstance.Reset();
	}

	for (int32 ElementIndex = 0; ElementIndex < InstanceData->Elements.Num(); ++ElementIndex)
	{
		const FUAFLayerStackElement& Element = InstanceData->Elements[ElementIndex];

		if (!ensure(Element.Proxy.GraphInstance.IsValid()))
		{
			continue;
		}

		if (ElementIndex == 0)
		{
			// Hook first layer input to refpose
			// TODO: Should be hooked to the same thing as the stack's input, so we can nest stacks, but are modifier_stacks also modifiers?
			Element.Proxy.GraphInstance->AccessVariablesStruct<FUAFLayerIncomingValue>([](FUAFLayerIncomingValue& InIncomingValue)
			{
				InIncomingValue.Input.SetAsRefPose();
			});
		}
		else
		{
			// Hook to previous layer's output
			const int32 PrevIndex = ElementIndex - 1;
			const FUAFLayerStackElement& PrevElement = InstanceData->Elements[PrevIndex];
			Element.Proxy.GraphInstance->AccessVariablesStruct<FUAFLayerIncomingValue>([&PrevElement](FUAFLayerIncomingValue& InIncomingValue)
			{
				InIncomingValue.Input.SetAs<FVirtualValueBundle_ExternalGraph>(FWeakAnimGraphReference(PrevElement.Proxy.GraphInstance.ToSharedRef()));
			});
		}
	}
}

void FLayerStackTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
{
	IUpdate::PreUpdate(Context, Binding, TraitState);

	FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

	if (InstanceData->bRefreshRequested)
	{
		RefreshElements(Context, Binding);
		InstanceData->bRefreshRequested = false;
	}
}

void FLayerStackTrait::PostUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
{
	IUpdate::PostUpdate(Context, Binding, TraitState);

	FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
	FAnimNextModuleInstance* ModuleInstance = Context.GetRootGraphInstance().GetModuleInstance();

	for (FUAFLayerStackElement& Entry : InstanceData->Elements)
	{
		// Query timeline status to see if it is finite
		// This must be done after the first PreUpdate pass to ensure latent properties have been read for relevant graphs
		if(!Entry.Proxy.IsTimelineQueried() && Entry.Proxy.GraphChildPtr.IsValid())
		{
			FTraitStackBinding GraphStackBinding;
			Context.GetStack(Entry.Proxy.GraphChildPtr, GraphStackBinding);

			TTraitBinding<ITimeline> Timeline;
			FTraitStackBinding StackBinding;
			if (IHierarchy::GetForwardedStackInterface<ITimeline>(Context, GraphStackBinding, StackBinding, Timeline))
			{
				FTimelineState TimelineState;
				if (Timeline.GetState(Context, TimelineState) && TimelineState.IsFinite() && !TimelineState.IsLooping())
				{
					Entry.Proxy.Flags |= FUAFLayerStackElementProxy::EFlags::HasFiniteTimeline;
				}
			}

			Entry.Proxy.Flags |= FUAFLayerStackElementProxy::EFlags::IsTimelineQueried;
		}

		// Check finite timelines for expiry & notify with event
		if (Entry.Proxy.HasFiniteTimeline() && !Entry.Proxy.HasTimelineCompleted() && Entry.Proxy.GraphChildPtr.IsValid())
		{
			FTraitStackBinding GraphStackBinding;
			Context.GetStack(Entry.Proxy.GraphChildPtr, GraphStackBinding);

			TTraitBinding<ITimeline> Timeline;
			FTraitStackBinding StackBinding;
			if (IHierarchy::GetForwardedStackInterface<ITimeline>(Context, GraphStackBinding, StackBinding, Timeline))
			{
				FTimelineState TimelineState;
				if (Timeline.GetState(Context, TimelineState) && TimelineState.GetTimeLeft() == 0.0f)
				{
					if (Entry.ElementDesc.OnLayerTimelineComplete.IsBound())
					{
						Context.RaiseOutputTraitEvent(MakeTraitEvent<FAnimNextModule_ActionEvent>([ElementDesc = Entry.ElementDesc]()
						{
							ElementDesc.OnLayerTimelineComplete.ExecuteIfBound(ElementDesc.Asset);
						}));
					}

					Entry.Proxy.Flags |= FUAFLayerStackElementProxy::EFlags::HasTimelineCompleted;
				}
			}
		}

		// Track internal time
		Entry.Proxy.CurrentPosition += TraitState.GetDeltaTime();
	}
}

void FLayerStackTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
{
	IEvaluate::PostEvaluate(Context, Binding);

	const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
	if (InstanceData->Elements.IsEmpty())
	{
		// Push refpose if we have no children
		Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
	}
}

uint32 FLayerStackTrait::GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const
{
	const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
	return InstanceData->Elements.IsEmpty() && InstanceData->RootGraphInstance.IsValid() ? 0 : 1;
}

void FLayerStackTrait::GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const
{
	const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
	if (!InstanceData->Elements.IsEmpty() && InstanceData->RootGraphInstance.IsValid())
	{
		// Our single child, if any, is the root blend/additive node of our tree
		Children.Add(InstanceData->RootGraphInstance->GetGraphRootPtr());
	}
}

void FLayerStackTrait::QueueChildrenForTraversal(FUpdateTraversalContext& Context, const TTraitBinding<IUpdateTraversal>& Binding, const FTraitUpdateState& TraitState, FUpdateTraversalQueue& TraversalQueue) const
{
	FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
	if (!InstanceData->Elements.IsEmpty() && InstanceData->RootGraphInstance.IsValid())
	{
		TraversalQueue.Push(InstanceData->RootGraphInstance->GetGraphRootPtr(), TraitState.AsNewlyRelevant(InstanceData->bNewRoot));
		InstanceData->RootGraphInstance->MarkAsUpdated();
	}
	InstanceData->bNewRoot = false;
}

void FLayerStackTrait::AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const
{
	FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
	for (FUAFLayerStackElement& Element : InstanceData->Elements)
	{
		Collector.AddPropertyReferencesWithStructARO(FUAFLayerStackElement::StaticStruct(), &Element);
	}
}

}
