// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowSubGraph.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowSubGraphNodes.h"

namespace UE::Dataflow::DataflowSubGraph::Private
{
	template<typename T>
	T* GetNodeByType(const UEdGraph& EdGraph)
	{
		for (UEdGraphNode* EdNode : EdGraph.Nodes)
		{
			if (UDataflowEdNode* DataflowEdNode = Cast<UDataflowEdNode>(EdNode))
			{
				if (TSharedPtr<FDataflowNode> DataflowNode = DataflowEdNode->GetDataflowNode())
				{
					if (T* TypedDataflowNode = DataflowNode->AsType<T>())
					{
						return TypedDataflowNode;
					}
				}
			}
		}
		return nullptr;
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////

UDataflowSubGraph::UDataflowSubGraph(class FObjectInitializer const& ObjectInitializer)
	: UEdGraph(ObjectInitializer)
	, SubGraphGuid(FGuid::NewGuid())
	, bIsLoaded(false)
{}

FDataflowSubGraphInputNode* UDataflowSubGraph::GetInputNode() const
{
	// TODO : we should probably cache the node Guid or even a weakPtr on the EdNode upon loading for better perf in the future
	return UE::Dataflow::DataflowSubGraph::Private::GetNodeByType<FDataflowSubGraphInputNode>(*this);
}

FDataflowSubGraphOutputNode* UDataflowSubGraph::GetOutputNode() const
{
	// TODO : we should probably cache the node Guid or even a weakPtr on the EdNode upon loading for better perf in the future
	return UE::Dataflow::DataflowSubGraph::Private::GetNodeByType<FDataflowSubGraphOutputNode>(*this);
}

void UDataflowSubGraph::PostLoad()
{
	Super::PostLoad();
	
	bIsLoaded = true;
	if (OnSubGraphLoaded.IsBound())
	{
		OnSubGraphLoaded.Broadcast(*this);
	}
}

FDelegateHandle UDataflowSubGraph::AddOnSubGraphLoadedHandler(const FOnDataflowSubGraphLoaded::FDelegate& InHandler)
{
	return OnSubGraphLoaded.Add(InHandler);
}

void UDataflowSubGraph::RemoveOnSubGraphLoadedHandler(FDelegateHandle Handle)
{
	OnSubGraphLoaded.Remove(Handle);
}