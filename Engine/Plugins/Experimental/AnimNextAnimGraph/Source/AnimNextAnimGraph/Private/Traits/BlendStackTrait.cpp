// Copyright Epic Games, Inc. All Rights Reserved.

#include "Traits/BlendStackTrait.h"
#include "DataInterface/DataInterfaceStructAdapter.h"
#include "TraitCore/NodeInstance.h"
#include "TraitCore/ExecutionContext.h"

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FBlendStackCoreTrait)
	AUTO_REGISTER_ANIM_TRAIT(FBlendStackTrait)
	AUTO_REGISTER_ANIM_TRAIT(FBlendStackRequesterTrait)

	// Trait required interfaces implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IDiscreteBlend) \
		GeneratorMacro(IGarbageCollection) \
		GeneratorMacro(IHierarchy) \
		GeneratorMacro(ISmoothBlend) \
		GeneratorMacro(ITimeline) \
		GeneratorMacro(IUpdateTraversal) \
		GeneratorMacro(IBlendStack) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FBlendStackCoreTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	// Trait required interfaces implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FBlendStackTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)

		// Trait required interfaces implementation boilerplate
#define TRAIT_REQUIRED_INTERFACE_ENUMERATOR(GeneratorMacroRequired) \
		GeneratorMacroRequired(IBlendStack) \

		GENERATE_ANIM_TRAIT_IMPLEMENTATION(FBlendStackRequesterTrait, TRAIT_INTERFACE_ENUMERATOR, TRAIT_REQUIRED_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
#undef TRAIT_INTERFACE_ENUMERATOR
#undef TRAIT_REQUIRED_INTERFACE_ENUMERATOR



	void FBlendStackCoreTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);
		IGarbageCollection::RegisterWithGC(Context, Binding);
	}

	void FBlendStackCoreTrait::FInstanceData::Destruct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Destruct(Context, Binding);
		IGarbageCollection::UnregisterWithGC(Context, Binding);
	}

	void FBlendStackCoreTrait::FGraphState::Initialize(IBlendStack::FGraphRequest&& GraphRequest)
	{
		Request = MoveTemp(GraphRequest);
		State = FBlendStackCoreTrait::EGraphState::Active;
		bNewlyCreated = true;
	}

	void FBlendStackCoreTrait::FGraphState::Terminate()
	{
		Instance.Reset();
		ChildPtr.Reset();
		bNewlyCreated = false;
		State = FBlendStackCoreTrait::EGraphState::Inactive;
	}

	int32 FBlendStackCoreTrait::FindFreeGraphIndexOrAdd(FInstanceData& InstanceData)
	{
		// Find an empty graph we can use
		const int32 NumGraphs = InstanceData.ChildGraphs.Num();
		for (int32 ChildIndex = 0; ChildIndex < NumGraphs; ++ChildIndex)
		{
			if (InstanceData.ChildGraphs[ChildIndex].State == FBlendStackCoreTrait::EGraphState::Inactive)
			{
				// This graph is inactive, we can re-use it
				return ChildIndex;
			}
		}

		// All graphs are in use, add a new one
		return InstanceData.ChildGraphs.AddDefaulted();
	}

	uint32 FBlendStackCoreTrait::GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		return InstanceData->ChildGraphs.Num();
	}

	void FBlendStackCoreTrait::GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		for (const FBlendStackTrait::FGraphState& ChildGraph : InstanceData->ChildGraphs)
		{
			// Even if the request is inactive, we queue an empty handle
			Children.Add(ChildGraph.ChildPtr);
		}
	}

	void FBlendStackCoreTrait::QueueChildrenForTraversal(FUpdateTraversalContext& Context, const TTraitBinding<IUpdateTraversal>& Binding, const FTraitUpdateState& TraitState, FUpdateTraversalQueue& TraversalQueue) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const int32 NumGraphs = InstanceData->ChildGraphs.Num();

		TTraitBinding<IDiscreteBlend> DiscreteBlendTrait;
		Binding.GetStackInterface(DiscreteBlendTrait);

		for (int32 ChildIndex = 0; ChildIndex < NumGraphs; ++ChildIndex)
		{
			FGraphState& Graph = InstanceData->ChildGraphs[ChildIndex];
			const float BlendWeight = DiscreteBlendTrait.GetBlendWeight(Context, ChildIndex);

			FTraitUpdateState ChildGraphTraitState = TraitState
				.WithWeight(BlendWeight)
				.AsBlendingOut(ChildIndex != InstanceData->CurrentlyActiveGraphIndex)
				.AsNewlyRelevant(Graph.bNewlyCreated);
			Graph.bNewlyCreated = false;

			TraversalQueue.Push(InstanceData->ChildGraphs[ChildIndex].ChildPtr, ChildGraphTraitState);
		}
	}

	int32 FBlendStackCoreTrait::GetBlendDestinationChildIndex(FExecutionContext& Context, const TTraitBinding<IDiscreteBlend>& Binding) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		return InstanceData->CurrentlyActiveGraphIndex;
	}

	void FBlendStackCoreTrait::OnBlendTransition(FExecutionContext& Context, const TTraitBinding<IDiscreteBlend>& Binding, int32 OldChildIndex, int32 NewChildIndex) const
	{
		TTraitBinding<IDiscreteBlend> DiscreteBlendTrait;
		Binding.GetStackInterface(DiscreteBlendTrait);

		// We initiate immediately when we transition
		DiscreteBlendTrait.OnBlendInitiated(Context, NewChildIndex);

		// We terminate immediately when we transition
		DiscreteBlendTrait.OnBlendTerminated(Context, OldChildIndex);
	}

	void FBlendStackCoreTrait::OnBlendInitiated(FExecutionContext& Context, const TTraitBinding<IDiscreteBlend>& Binding, int32 ChildIndex) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->ChildGraphs.IsValidIndex(ChildIndex))
		{
			FGraphState& Graph = InstanceData->ChildGraphs[ChildIndex];

			//@TODO: Remove or implement entry points once we decide if we still need them.
			static const FName EntryPoint = NAME_None;
			Graph.Instance = Graph.Request.AnimationGraph->AllocateInstance(nullptr, &Binding.GetTraitPtr().GetNodeInstance()->GetOwner(), EntryPoint);
			Graph.ChildPtr = Graph.Instance->GetGraphRootPtr();
		}
	}

	void FBlendStackCoreTrait::OnBlendTerminated(FExecutionContext& Context, const TTraitBinding<IDiscreteBlend>& Binding, int32 ChildIndex) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->ChildGraphs.IsValidIndex(ChildIndex))
		{
			FGraphState& Graph = InstanceData->ChildGraphs[ChildIndex];

			// Deallocate our graph
			Graph.Terminate();
		}
	}

	float FBlendStackCoreTrait::GetBlendTime(FExecutionContext& Context, const TTraitBinding<ISmoothBlend>& Binding, int32 ChildIndex) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->ChildGraphs.IsValidIndex(ChildIndex))
		{
			const FGraphState& Graph = InstanceData->ChildGraphs[ChildIndex];
			return Graph.Request.BlendArgs.BlendTime;
		}
		else
		{
			// Unknown child
			return 0.0f;
		}
	}

	EAlphaBlendOption FBlendStackCoreTrait::GetBlendType(FExecutionContext& Context, const TTraitBinding<ISmoothBlend>& Binding, int32 ChildIndex) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->ChildGraphs.IsValidIndex(ChildIndex))
		{
			const FGraphState& Graph = InstanceData->ChildGraphs[ChildIndex];
			return Graph.Request.BlendArgs.BlendOption;
		}
		else
		{
			// Unknown child
			return EAlphaBlendOption::Linear;
		}
	}

	UCurveFloat* FBlendStackCoreTrait::GetCustomBlendCurve(FExecutionContext& Context, const TTraitBinding<ISmoothBlend>& Binding, int32 ChildIndex) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->ChildGraphs.IsValidIndex(ChildIndex))
		{
			const FGraphState& Graph = InstanceData->ChildGraphs[ChildIndex];
			return Graph.Request.BlendArgs.CustomCurve;
		}
		else
		{
			// Unknown child
			return nullptr;
		}
	}

	float FBlendStackCoreTrait::GetPlayRate(FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const int32 CurrentlyActiveGraphIndex = InstanceData->CurrentlyActiveGraphIndex;
		if (CurrentlyActiveGraphIndex != INDEX_NONE)
		{
			FBlendStackCoreTrait::FGraphState& ActiveGraph = InstanceData->ChildGraphs[CurrentlyActiveGraphIndex];

			FTraitStackBinding ChildTraitStack;
			ensure(Context.GetStack(ActiveGraph.ChildPtr, ChildTraitStack));

			UE::AnimNext::TTraitBinding<UE::AnimNext::ITimeline> Timeline;
			if (ChildTraitStack.GetInterface<UE::AnimNext::ITimeline>(Timeline))
			{
				return Timeline.GetPlayRate(Context);
			}
		}

		return 1.0f;
	}

	FTimelineProgress FBlendStackCoreTrait::GetProgress(FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const int32 CurrentlyActiveGraphIndex = InstanceData->CurrentlyActiveGraphIndex;
		if (CurrentlyActiveGraphIndex != INDEX_NONE)
		{
			FBlendStackCoreTrait::FGraphState& ActiveGraph = InstanceData->ChildGraphs[CurrentlyActiveGraphIndex];

			FTraitStackBinding ChildTraitStack;
			ensure(Context.GetStack(ActiveGraph.ChildPtr, ChildTraitStack));

			UE::AnimNext::TTraitBinding<UE::AnimNext::ITimeline> Timeline;
			if (ChildTraitStack.GetInterface<UE::AnimNext::ITimeline>(Timeline))
			{
				return Timeline.GetProgress(Context);
			}
		}

		return FTimelineProgress();
	}

	void FBlendStackCoreTrait::AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const
	{
		IGarbageCollection::AddReferencedObjects(Context, Binding, Collector);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		for (FBlendStackCoreTrait::FGraphState& Graph : InstanceData->ChildGraphs)
		{
			Collector.AddReferencedObject(Graph.Request.AnimationGraph);
			FAnimNextGraphInstance* ImplPtr = Graph.Instance.Get();
			Collector.AddPropertyReferencesWithStructARO(FAnimNextGraphInstance::StaticStruct(), ImplPtr);
		}
	}

	void FBlendStackCoreTrait::PushGraph(FExecutionContext& Context, const TTraitBinding<IBlendStack>& Binding, IBlendStack::FGraphRequest&& GraphRequest) const
	{
		if (GraphRequest.AnimationGraph == nullptr)
		{
			return;
		}

		//@TODO: Add depth limit and saturation policies
		
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		const int32 OldChildIndex = InstanceData->CurrentlyActiveGraphIndex;
		const int32 NewChildIndex = FBlendStackCoreTrait::FindFreeGraphIndexOrAdd(*InstanceData);
		FBlendStackCoreTrait::FGraphState& Graph = InstanceData->ChildGraphs[NewChildIndex];
		Graph.Initialize(MoveTemp(GraphRequest));

		TTraitBinding<IDiscreteBlend> DiscreteBlendTrait;
		Binding.GetStackInterface(DiscreteBlendTrait);
		DiscreteBlendTrait.OnBlendTransition(Context, OldChildIndex, NewChildIndex);
		
		InstanceData->CurrentlyActiveGraphIndex = NewChildIndex;

		const int32 NumPayloads = Graph.Request.Payloads.Num();
		if (NumPayloads > 0)
		{
			// stack allocating uninitialized arrays to contain FDataInterfaceStructAdapter(s)
			TArrayView<FDataInterfaceStructAdapter> Adapters((FDataInterfaceStructAdapter*)FMemory_Alloca(NumPayloads * sizeof(FDataInterfaceStructAdapter)), NumPayloads);
			TArrayView<IDataInterfaceHost*> PayloadVariableBindings((IDataInterfaceHost**)FMemory_Alloca(NumPayloads * sizeof(IDataInterfaceHost*)), NumPayloads);

			// initializing the FDataInterfaceStructAdapter(s) with their respective Graph.Request.Payloads
			for (int32 PayloadIndex = 0; PayloadIndex < NumPayloads; ++PayloadIndex)
			{
				FInstancedStruct& Payload = Graph.Request.Payloads[PayloadIndex];
				PayloadVariableBindings[PayloadIndex] = new (&Adapters[PayloadIndex]) FDataInterfaceStructAdapter(Graph.Request.AnimationGraph, Payload);
			}
			
			// binding 
			Graph.Instance->BindPublicVariables(PayloadVariableBindings);
			
			// uninitializing the FDataInterfaceStructAdapter(s)
			for (int32 PayloadIndex = 0; PayloadIndex < NumPayloads; ++PayloadIndex)
			{
				Adapters[PayloadIndex].~FDataInterfaceStructAdapter();
			}

			// abandoning no longer initialized stack allocated arrays to their demise
		}
	}

	void FBlendStackCoreTrait::GetActiveGraph(FExecutionContext& Context, const TTraitBinding<IBlendStack>& Binding, IBlendStack::FGraphRequestPtr& OutGraphRequest) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const int32 CurrentlyActiveGraphIndex = InstanceData->CurrentlyActiveGraphIndex;
		if (CurrentlyActiveGraphIndex != INDEX_NONE)
		{
			FGraphState& GraphState = InstanceData->ChildGraphs[CurrentlyActiveGraphIndex];
			OutGraphRequest = &GraphState.Request;
			return;
		}

		return IBlendStack::GetActiveGraph(Context, Binding, OutGraphRequest);
	}

	void FBlendStackTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
 
		const UAnimNextAnimationGraph* DesiredAnimationGraph = SharedData->GetAnimationGraph(Binding);
		const int32 CurrentlyActiveGraphIndex = InstanceData->CurrentlyActiveGraphIndex;

		const bool bForceBlend = SharedData->GetbForceBlend(Binding);
		const bool bIsEmpty = InstanceData->CurrentlyActiveGraphIndex == INDEX_NONE;
		if (DesiredAnimationGraph && (bForceBlend || bIsEmpty || (DesiredAnimationGraph != InstanceData->ChildGraphs[CurrentlyActiveGraphIndex].Request.AnimationGraph)))
		{
			TTraitBinding<IBlendStack> BlendStackTrait;
			Binding.GetStackInterface(BlendStackTrait);

			IBlendStack::FGraphRequest GraphRequest;
			GraphRequest.AnimationGraph = DesiredAnimationGraph;
			GraphRequest.BlendArgs.BlendTime = SharedData->GetBlendTime(Binding);

			BlendStackTrait.PushGraph(Context, MoveTemp(GraphRequest));
		}
	}

	void FBlendStackRequesterTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();

		const UAnimNextAnimationGraph* DesiredAnimationGraph = SharedData->GetAnimationGraph(Binding);
		if (DesiredAnimationGraph != nullptr)
		{
			TTraitBinding<IBlendStack> BlendStackTrait;
			Binding.GetStackInterface(BlendStackTrait);

			IBlendStack::FGraphRequestPtr ActiveGraphRequest;
			BlendStackTrait.GetActiveGraph(Context, ActiveGraphRequest);
			const bool bForceBlend = SharedData->GetbForceBlend(Binding);
			if (bForceBlend || !ActiveGraphRequest || (DesiredAnimationGraph != ActiveGraphRequest->AnimationGraph))
			{
				IBlendStack::FGraphRequest GraphRequest;
				GraphRequest.AnimationGraph = DesiredAnimationGraph;
				GraphRequest.BlendArgs.BlendTime = SharedData->GetBlendTime(Binding);

				BlendStackTrait.PushGraph(Context, MoveTemp(GraphRequest));
			}
		}
	}

	void FBlendStackRequesterTrait::OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();

		TTraitBinding<IBlendStack> BlendStackTrait;
		Binding.GetStackInterface(BlendStackTrait);

		const UAnimNextAnimationGraph* DesiredAnimationGraph = SharedData->GetAnimationGraph(Binding);
		if (DesiredAnimationGraph != nullptr)
		{
			IBlendStack::FGraphRequest GraphRequest;
			GraphRequest.AnimationGraph = DesiredAnimationGraph;
			GraphRequest.BlendArgs.BlendTime = SharedData->GetBlendTime(Binding);

			BlendStackTrait.PushGraph(Context, MoveTemp(GraphRequest));
		}
	}
}
