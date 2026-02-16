// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/MeshMedialSkeletonConversionNodes.h"

#include "DynamicMesh/DynamicBoneAttribute.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "UDynamicMesh.h"

#include "SkeletalMeshAttributes.h" // for FSkeletalMeshAttributes::DefaultSkinWeightProfileName


#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshMedialSkeletonConversionNodes)

namespace UE::Dataflow
{

	void RegisterMeshMedialSkeletonConversionNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FSkinMeshViaMedialSkeleton);
	}

}



namespace MeshMedialSkeletonConversionLocals
{


	void SetSkeletonConversionOptions(UE::Geometry::MedialAxis::FMedialSkeletonToTreeSkeletonOptions& OutOptions,
		EDataflowMedialSkeletonConversionEdgeWeightMethod EdgeWeightMethod,
		EDataflowMedialSkeletonConversionMergeDisconnectedMethod MergeDisconnectedMethod)
	{
		using namespace UE::Geometry::MedialAxis;
		switch (EdgeWeightMethod)
		{
		case EDataflowMedialSkeletonConversionEdgeWeightMethod::ArrayOrder:
			OutOptions.EdgeWeightMethod = FMedialSkeletonToTreeSkeletonOptions::EEdgeWeightMethod::ArrayOrder;
			break;
		case EDataflowMedialSkeletonConversionEdgeWeightMethod::AvgRadius:
			OutOptions.EdgeWeightMethod = FMedialSkeletonToTreeSkeletonOptions::EEdgeWeightMethod::AvgRadius;
			break;
		case EDataflowMedialSkeletonConversionEdgeWeightMethod::EdgeLength:
			OutOptions.EdgeWeightMethod = FMedialSkeletonToTreeSkeletonOptions::EEdgeWeightMethod::EdgeLength;
			break;
		}
		switch (MergeDisconnectedMethod)
		{
		case EDataflowMedialSkeletonConversionMergeDisconnectedMethod::AddTopLevelRoot:
			OutOptions.MergeDisconnectedMethod = FMedialSkeletonToTreeSkeletonOptions::EMergeDisconnectedMethod::AddTopLevelRoot;
			break;
		case EDataflowMedialSkeletonConversionMergeDisconnectedMethod::ConnectClosestBones:
			OutOptions.MergeDisconnectedMethod = FMedialSkeletonToTreeSkeletonOptions::EMergeDisconnectedMethod::ConnectClosestBones;
			break;
		}
		
	}
}


FSkinMeshViaMedialSkeleton::FSkinMeshViaMedialSkeleton(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Mesh);
	RegisterInputConnection(&MedialSkeleton);
	RegisterInputConnection(&RootClusterIndex).SetCanHidePin(true).SetPinIsHidden(true);

	RegisterOutputConnection(&Mesh, &Mesh);
}

void FSkinMeshViaMedialSkeleton::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Geometry;

	if (Out->IsA(&Mesh))
	{
		TObjectPtr<UDynamicMesh> InMesh = GetValue(Context, &Mesh);
		const FDataflowMedialSkeleton& InMedialSkeleton = GetValue(Context, &MedialSkeleton);
		TObjectPtr<UDynamicMesh> OutMesh = NewObject<UDynamicMesh>();

		if (InMesh)
		{
			// Create a new mesh copy and add the weights
			OutMesh->SetMesh(InMesh->GetMeshRef());
			FDynamicMesh3& DynMesh = OutMesh->GetMeshRef();

			UE::Geometry::MedialAxis::FMedialSkeletonToTreeSkeletonOptions Options;
			MeshMedialSkeletonConversionLocals::SetSkeletonConversionOptions(Options, EdgeWeightMethod, MergeDisconnectedMethod);
			const int32 UseRootIndex = GetValue(Context, &RootClusterIndex);
			Options.ToDynamicMeshSkeleton(InMedialSkeleton.Skeleton, DynMesh, FSkeletalMeshAttributes::DefaultSkinWeightProfileName, Options, UseRootIndex);
	
		}
		SetValue(Context, OutMesh, &Mesh);
	}
}

