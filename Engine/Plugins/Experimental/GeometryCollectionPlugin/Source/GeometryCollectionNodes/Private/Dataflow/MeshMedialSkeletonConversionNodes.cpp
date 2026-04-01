// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/MeshMedialSkeletonConversionNodes.h"

#include "DynamicMesh/DynamicBoneAttribute.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "Operations/SkinWeightBinding.h"
#include "UDynamicMesh.h"

#include "SkeletalMeshAttributes.h" // for FSkeletalMeshAttributes::DefaultSkinWeightProfileName


#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshMedialSkeletonConversionNodes)

#define LOCTEXT_NAMESPACE "MeshMedialSkeletonConversionNodes"

namespace UE::Dataflow
{

	void RegisterMeshMedialSkeletonConversionNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FConvertMedialSkeletonToAnimationSkeletonDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FBindSkeletonToMeshDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FSkinMeshViaMedialSkeleton);
	}

}



namespace MeshMedialSkeletonConversionLocals
{


	void SetSkeletonConversionOptions(UE::Geometry::MedialAxis::FMedialSkeletonToTreeSkeletonOptions& OutOptions,
		EDataflowMedialSkeletonConversionEdgeWeightMethod EdgeWeightMethod,
		EDataflowMedialSkeletonConversionMergeDisconnectedMethod MergeDisconnectedMethod,
		EDataflowMedialSkeletonConversionSelectRootMethod SelectRootMethod,
		const FVector& RootSelectionPoint,
		const FVector& RootSelectionDirection)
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
		switch (SelectRootMethod)
		{
		case EDataflowMedialSkeletonConversionSelectRootMethod::ClosestToPoint:
			OutOptions.SelectRootMethod = FMedialSkeletonToTreeSkeletonOptions::ESelectRootMethod::ClosestToPoint;
			break;
		case EDataflowMedialSkeletonConversionSelectRootMethod::FarthestInDirection:
			OutOptions.SelectRootMethod = FMedialSkeletonToTreeSkeletonOptions::ESelectRootMethod::FarthestInDirection;
			break;
		case EDataflowMedialSkeletonConversionSelectRootMethod::ClosestToBoundsCenter:
			OutOptions.SelectRootMethod = FMedialSkeletonToTreeSkeletonOptions::ESelectRootMethod::ClosestToBoundsCenter;
			break;
		case EDataflowMedialSkeletonConversionSelectRootMethod::LargestSphere:
			OutOptions.SelectRootMethod = FMedialSkeletonToTreeSkeletonOptions::ESelectRootMethod::LargestSphere;
			break;
		case EDataflowMedialSkeletonConversionSelectRootMethod::ArrayOrder:
			OutOptions.SelectRootMethod = FMedialSkeletonToTreeSkeletonOptions::ESelectRootMethod::ArrayOrder;
			break;
		}
		OutOptions.RootSelectionPoint = FVector3d(RootSelectionPoint);
		OutOptions.RootSelectionDirection = FVector3d(RootSelectionDirection);
	}

	void SetSkinBindSettings(UE::Geometry::SkinBinding::FBindSettings& OutSettings, EDataflowBindSkeletonMethod BindMethod, float Stiffness, int32 MaxInfluences, int32 VoxelRes)
	{
		using namespace UE::Geometry;
		switch (BindMethod)
		{
		case EDataflowBindSkeletonMethod::DirectDistance:
			OutSettings.BindType = ESkinBindingType::DirectDistance;
			break;
		case EDataflowBindSkeletonMethod::GeodesicVoxel:
			OutSettings.BindType = ESkinBindingType::GeodesicVoxel;
			break;
		}
		OutSettings.MaxInfluences = MaxInfluences;
		OutSettings.Stiffness = Stiffness;
		OutSettings.VoxelResolution = VoxelRes;
	}

	TArray<UE::Geometry::SkinBinding::FBonePoseInfo> GetBindingBoneInfoFromReferenceSkeleton(const FReferenceSkeleton& InRefSkeleton)
	{
		// Only use non-virtual bones, since virtual bones cannot be bound to the skin.
		const TArray<FMeshBoneInfo>& BoneInfo = InRefSkeleton.GetRawRefBoneInfo();
		const TArray<FTransform>& BonePose = InRefSkeleton.GetRawRefBonePose();

		TArray<UE::Geometry::SkinBinding::FBonePoseInfo> Bones;
		Bones.Reserve(BoneInfo.Num());

		for (int32 Index = 0; Index < BoneInfo.Num(); Index++)
		{
			UE::Geometry::SkinBinding::FBonePoseInfo Info{ .LocalTransform = BonePose[Index], .Name = BoneInfo[Index].Name, .ParentIndex = BoneInfo[Index].ParentIndex };
			Bones.Add(Info);
		}
		return Bones;
	}

}

// ---------------------------------------------------------------------------------------------------------------------------------------
 
FConvertMedialSkeletonToAnimationSkeletonDataflowNode::FConvertMedialSkeletonToAnimationSkeletonDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&MedialSkeleton);
	RegisterInputConnection(&AvoidIntersectingMesh);
	RegisterInputConnection(&RootClusterIndex).SetCanHidePin(true).SetPinIsHidden(true);

	RegisterOutputConnection(&Skeleton);
}

void FConvertMedialSkeletonToAnimationSkeletonDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Geometry;

	if (Out->IsA(&Skeleton))
	{
		const FDataflowMedialSkeleton& InMedialSkeleton = GetValue(Context, &MedialSkeleton);
		FDataflowSkeleton OutSkeleton;

		TObjectPtr<const UDynamicMesh> InMesh = GetValue(Context, &AvoidIntersectingMesh);
		
		TMeshAABBTree3<FDynamicMesh3> MeshBVHLocal;
		const TMeshAABBTree3<FDynamicMesh3>* AvoidIntersectingMeshBVH = nullptr;
		if (InMesh && InMesh->GetMeshRef().TriangleCount() > 0)
		{
			MeshBVHLocal.SetMesh(InMesh->GetMeshPtr());
			AvoidIntersectingMeshBVH = &MeshBVHLocal;
		}

		TArray<int32> Parents;
		TArray<FTransform> Poses;

		UE::Geometry::MedialAxis::FMedialSkeletonToTreeSkeletonOptions Options;
		MeshMedialSkeletonConversionLocals::SetSkeletonConversionOptions(Options, EdgeWeightMethod, MergeDisconnectedMethod, SelectRootMethod, RootSelectionPoint, RootSelectionDirection);
		const int32 UseRootIndex = GetValue(Context, &RootClusterIndex);
		Options.ToHierarchy(InMedialSkeleton.Skeleton, AvoidIntersectingMeshBVH, Parents, Poses, Options, UseRootIndex);

		const int32 NumBones = Parents.Num();
		if (NumBones > 0)
		{
			FReferenceSkeletonModifier Modifier = OutSkeleton.ModifySkeleton();
			for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
			{
				FName BoneName("Bone", BoneIdx);
				Modifier.Add(FMeshBoneInfo(BoneName, BoneName.ToString(), Parents[BoneIdx]), Poses[BoneIdx], true);
			}
		}

		SetValue(Context, MoveTemp(OutSkeleton), &Skeleton);
	}
}



// ---------------------------------------------------------------------------------------------------------------------------------------
 
FBindSkeletonToMeshDataflowNode::FBindSkeletonToMeshDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Mesh);
	RegisterInputConnection(&Skeleton);
	RegisterInputConnection(&Stiffness).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&MaxInfluences).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&VoxelResolution).SetCanHidePin(true).SetPinIsHidden(true);

	RegisterOutputConnection(&Mesh, &Mesh);
}

void FBindSkeletonToMeshDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Geometry;
	using namespace MeshMedialSkeletonConversionLocals;

	if (Out->IsA(&Mesh))
	{
		TObjectPtr<UDynamicMesh> InMesh = GetValue(Context, &Mesh);
		const FDataflowSkeleton& InSkeleton = GetValue(Context, &Skeleton);
		TObjectPtr<UDynamicMesh> OutMesh = NewObject<UDynamicMesh>();

		if (InMesh)
		{
			// Create a new mesh copy and bind skeleton
			OutMesh->SetMesh(InMesh->GetMeshRef());
			FDynamicMesh3& DynMesh = OutMesh->GetMeshRef();

			SkinBinding::FBindSettings Settings;
			SetSkinBindSettings(Settings, BindMethod,
				GetValue(Context, &Stiffness),
				GetValue(Context, &MaxInfluences),
				GetValue(Context, &VoxelResolution));

			TArray<SkinBinding::FBonePoseInfo> Bones = GetBindingBoneInfoFromReferenceSkeleton(InSkeleton.GetRefSkeleton());
			if (Bones.IsEmpty())
			{
				Context.Warning(LOCTEXT("BindSkeletonEmptySkelError", "BindSkeletonToMesh: Attempted to bind empty skeleton to mesh; creating a single-bone skeleton instead."), this);
				Bones.Add(SkinBinding::FBonePoseInfo{ .LocalTransform = FTransform::Identity, .Name = FName("Root"), .ParentIndex = INDEX_NONE });
			}
			SkinBinding::CreateSkinWeights(DynMesh, Bones, FSkeletalMeshAttributes::DefaultSkinWeightProfileName, Settings);
		}
		else
		{
			Context.Error(LOCTEXT("BindSkeletonNullMeshError", "BindSkeletonToMesh: Cannot bind skeleton to null input mesh"), this);
		}
		SetValue(Context, OutMesh, &Mesh);
	}
}



// ---------------------------------------------------------------------------------------------------------------------------------------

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
			MeshMedialSkeletonConversionLocals::SetSkeletonConversionOptions(Options, EdgeWeightMethod, MergeDisconnectedMethod, SelectRootMethod, RootSelectionPoint, RootSelectionDirection);
			const int32 UseRootIndex = GetValue(Context, &RootClusterIndex);
			Options.ToDynamicMeshSkeleton(InMedialSkeleton.Skeleton, DynMesh, FSkeletalMeshAttributes::DefaultSkinWeightProfileName, Options, UseRootIndex);
	
		}
		else
		{
			Context.Error(LOCTEXT("SkinMeshViaMedialSkeletonNullMeshError", "SkinMeshViaMedialSkeleton: Cannot bind skeleton to null input mesh"), this);
		}
		SetValue(Context, OutMesh, &Mesh);
	}
}

#undef LOCTEXT_NAMESPACE
