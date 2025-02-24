// Copyright Epic Games, Inc. All Rights Reserved.

#include "TraceAnimNextGraphInstances.h"
#include "Graph/AnimNextGraphInstance.h"
#include "Module/AnimNextModuleInstance.h"
#include "TraitCore/ExecutionContext.h"
#include "TraitCore/NodeInstance.h"
#include "TraitInterfaces/IHierarchy.h"

#if ANIMNEXT_TRACE_ENABLED
namespace UE::AnimNext
{
	void TraceGraphInstances(const FAnimNextGraphInstance& RootGraph)
	{
		bool bChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AnimNextChannel);
    	if (!bChannelEnabled)
    	{
    		return;
    	}

		UObject* OuterObject = RootGraph.GetModuleInstance() ? RootGraph.GetModuleInstance()->GetObject() : nullptr;

		FExecutionContext ExecutionContext;
		TArray<FWeakTraitPtr, TInlineAllocator<8, TMemStackAllocator<>>> Traits;
		TSet<uint64> TracedInstances;
		
		FMemStack& MemStack = FMemStack::Get();
		FMemMark Mark(MemStack);
		
		ExecutionContext.BindTo(RootGraph.GetGraphRootPtr());

		Traits.Push(RootGraph.GetGraphRootPtr());

		TTraitBinding<IHierarchy> HierarchyTrait;

		while (!Traits.IsEmpty())
		{
			FWeakTraitPtr Trait = Traits.Pop();
			if (Trait.IsValid())
			{
				FAnimNextGraphInstance& Graph = Trait.GetNodeInstance()->GetOwner();
				if (!TracedInstances.Contains(Graph.GetUniqueId()))
				{
					TRACE_ANIMNEXT_VARIABLES(&Graph, Graph.GetModuleInstance() ? Graph.GetModuleInstance()->GetObject() : nullptr);
				}

				FTraitStackBinding TraitStack;
				ExecutionContext.GetStack(Trait, TraitStack);
				
				if (TraitStack.GetInterface(HierarchyTrait))
				{
					IHierarchy::GetStackChildren(ExecutionContext, TraitStack, Traits);
				}
			}
		}
	}
}
#endif
