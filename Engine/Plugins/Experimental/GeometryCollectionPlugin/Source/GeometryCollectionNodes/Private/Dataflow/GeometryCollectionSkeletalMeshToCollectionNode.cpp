// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/GeometryCollectionSkeletalMeshToCollectionNode.h"

#include "Animation/Skeleton.h"
#include "Dataflow/DataflowElement.h"
#include "Engine/SkeletalMesh.h"
#include "GeometryCollection/Facades/CollectionHierarchyFacade.h"
#include "GeometryCollection/GeometryCollectionEngineConversion.h"
#include "Materials/MaterialInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GeometryCollectionSkeletalMeshToCollectionNode)

void FSkeletalMeshToCollectionDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<DataType>(&Collection))
	{
		FGeometryCollection OutCollection;
		TObjectPtr<const USkeletalMesh> InSkeletalMesh = GetValue<TObjectPtr<const USkeletalMesh>>(Context, &SkeletalMesh);
		if (InSkeletalMesh)
		{
			FGeometryCollectionEngineConversion::AppendSkeletalMesh(InSkeletalMesh, 0, FTransform::Identity, &OutCollection, /*bReindexMaterials = */ true, bImportTransformOnly);
		}
		SetValue(Context, FManagedArrayCollection(OutCollection), &Collection);
	}
}

////////////////////////////////////////////////////////////////////////////

FCollectionToSkeletalMeshDataflowNode::FCollectionToSkeletalMeshDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Materials);

	RegisterOutputConnection(&SkeletalMesh);
	RegisterOutputConnection(&Skeleton);
}

void FCollectionToSkeletalMeshDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&SkeletalMesh) || Out->IsA(&Skeleton))
	{
		USkeletalMesh* OutSkeletalMesh = NewObject<USkeletalMesh>();
		USkeleton* OutSkeleton = NewObject<USkeleton>();
		
		if (OutSkeletalMesh && OutSkeleton)
		{
			// make a copy so that we can ensure the level array is created
			FManagedArrayCollection InCollection = GetValue(Context, &Collection);
			const TArray<TObjectPtr<UMaterialInterface>>& InMaterials = GetValue(Context, &Materials);

			Chaos::Facades::FCollectionHierarchyFacade HierarchyFacade(InCollection);
			if (HierarchyFacade.IsValid())
			{
				HierarchyFacade.GenerateLevelAttribute();
			}

			FGeometryCollectionEngineConversion::ConvertCollectionToSkeletalMesh(InCollection, InMaterials, *OutSkeletalMesh, *OutSkeleton);
		}
		
		SetValue(Context, TObjectPtr<const USkeletalMesh>(OutSkeletalMesh), &SkeletalMesh);
		SetValue(Context, TObjectPtr<const USkeleton>(OutSkeleton), &Skeleton);
	}
}

