// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowGetCollectionBoundsNode.h"

#include "Dataflow/DataflowNodeFactory.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/Facades/CollectionBoundsFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowGetCollectionBoundsNode)

#define LOCTEXT_NAMESPACE "DataflowGetCollectionBoundsNode"

namespace UE::Dataflow
{
	void RegisterGetCollectionBoundsNode()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowGetCollectionBoundsNode);
	}
};



FDataflowGetCollectionBoundsNode::FDataflowGetCollectionBoundsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&Bounds);
}

void FDataflowGetCollectionBoundsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		SafeForwardInput(Context, &Collection, &Collection);
		return;
	}

	if (Out->IsA(&Bounds))
	{
		

		FManagedArrayCollection InCollection = GetValue(Context, &Collection, Collection);

		const FName InVertexGroupName = VertexGroup.Name;
		if (InCollection.HasGroup(InVertexGroupName))
		{
			GeometryCollection::Facades::FBoundsFacade BoundsFacade(InCollection);
			if (BoundsFacade.IsValid())
			{
				const FBox OutBounds = BoundsFacade.GetBoundingBoxInCollectionSpace();
				SetValue(Context, OutBounds, &Bounds);
				return;
			}

			// handling of cloth collection 
			// cannot really include cloth here so we need to directly serach for the vertex position attribute in the render vertices ( eventually we may converge to use only geometry collections )
			const TManagedArray<FVector3f>* VertexAttribute = InCollection.FindAttribute<FVector3f>("RenderPosition", InVertexGroupName);
			if (!VertexAttribute)
			{
				// cannot really include cloth here so we need to directly serach for the vertex position attribute in the render vertices ( eventually we may converge to use only geometry collections )
				VertexAttribute = InCollection.FindAttribute<FVector3f>("SimPosition3D", InVertexGroupName);
			}
			if (VertexAttribute && VertexAttribute->Num() > 0)
			{
				FBox OutBounds;
				for (int32 Index = 0; Index < VertexAttribute->Num(); ++Index)
				{
					OutBounds += FVector((*VertexAttribute)[Index]);
				}
				SetValue(Context, OutBounds, &Bounds);
				return;
			}
		
			Context.Warning(LOCTEXT("NoVertexPosition_Msg", "No valid vertex position attribute could be found in this collection, bounds will be empty"), this, Out);
		}
		else
		{
			Context.Error(LOCTEXT("InvalidVertexGroup_Msg", "Vertex group does not exists, bounds will be empty"), this, Out);
		}

		const FBox OutBounds(EForceInit::ForceInitToZero);
		SetValue(Context, OutBounds, &Bounds);
	}
}

#undef LOCTEXT_NAMESPACE 

