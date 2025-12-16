// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowValueSamplerToAttributeNode.h"

#include "Dataflow/DataflowNodeFactory.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowValueSamplerToAttributeNode)

#define LOCTEXT_NAMESPACE "DataflowValueSamplerToAttributeNode"

namespace UE::Dataflow
{
	void RegisterValueSamplerToAttributeNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowValueSamplerToAttributeNode);
	}
};

FDataflowValueSamplerToAttributeNode::FDataflowValueSamplerToAttributeNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Sampler);
	RegisterInputConnection(&AttributeName);
	RegisterOutputConnection(&Collection, &Collection);
}

void FDataflowValueSamplerToAttributeNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		const FName InAttributeName = FName(GetValue(Context, &AttributeName, AttributeName));
		if (InAttributeName.IsNone())
		{
			Context.Error(LOCTEXT("NoAttributeName_Msg", "Attribute name is empty, data will not be set"));
			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}

		FManagedArrayCollection InCollection = GetValue(Context, &Collection, Collection);

		const FName InVertexGroupName = VertexGroup.Name;
		if (!InCollection.HasGroup(InVertexGroupName))
		{
			Context.Error(LOCTEXT("InvalidVertexGroup_Msg", "Vertex group does not exists, data will not be set"));
			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}

		// Create or get the new attribute 
		TManagedArray<float>& TargetAttribute = InCollection.AddAttribute<float>(InAttributeName, InVertexGroupName);
		TargetAttribute.Fill(0);

		const TManagedArray<FVector3f>* VertexAttribute = InCollection.FindAttribute<FVector3f>(FGeometryCollection::VertexPositionAttribute, InVertexGroupName);
		if (!VertexAttribute)
		{
			// cannot really include cloth here so we need to directly serach for the vertex color attribute in the render vertices ( eventually we may converge to use only geometry collections )
			VertexAttribute = InCollection.FindAttribute<FVector3f>("RenderPosition", InVertexGroupName);
		}
		if (!VertexAttribute)
		{
			// cannot really include cloth here so we need to directly serach for the vertex color attribute in the render vertices ( eventually we may converge to use only geometry collections )
			VertexAttribute = InCollection.FindAttribute<FVector3f>("SimPosition3D", InVertexGroupName);
		}
		if (!VertexAttribute)
		{
			Context.Warning(LOCTEXT("NoVertexPosition_Msg", "No vertex position could be found in this collection, no data will be set and the attribute will be inititialized to zeros"));
		}
		else
		{
			if (const FDataflowValueSampler* InSampler = GetValue(Context, &Sampler).GetConstStructView().GetPtr<FDataflowValueSampler>())
			{
				TArrayView<float> Values = MakeArrayView<float>(TargetAttribute.GetData(), TargetAttribute.Num());
				InSampler->Sample(VertexAttribute->GetConstArray(), Values);
			}
		}
		
		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}

FDataflowNode::FAttributeKey FDataflowValueSamplerToAttributeNode::GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const
{
	return FAttributeKey
	{
		.AttributeName = FName(GetValue(Context, &AttributeName, AttributeName)),
		.GroupName = VertexGroup.Name,
	};
}

#undef LOCTEXT_NAMESPACE 

