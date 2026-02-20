// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowVertexAttributeEditableNode.h"

#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowTools.h"
#include "InteractiveToolChange.h"
#include "Misc/LazySingleton.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowVertexAttributeEditableNode)

FDataflowVertexAttributeEditableNode::FDataflowVertexAttributeEditableNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{}

const TArray<float>& FDataflowVertexAttributeEditableNode::GetStoredAttributeValues() const 
{ 
	static const TArray<float> ConstEmptyArray;
	ensure(false);
	return ConstEmptyArray;
}

void FDataflowVertexAttributeEditableNode::GetExtraVertexMapping(UE::Dataflow::FContext& Context, FName SelectedViewMode, TArray<int32>& OutMappingToWeight, TArray<TArray<int32>>& OutMappingFromWeight) const
{
	OutMappingToWeight.Reset();
	OutMappingFromWeight.Reset();
}

