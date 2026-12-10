// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsAssetTransferNodes.h"

#include "Chaos/Convex.h"
#include "Containers/Set.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsAssetTransferUtils.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"

namespace UE::Dataflow
{
	void RegisterPhysicsAssetTransferNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowMakeRigidAssetBoneMapping);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowTransferRigidAssetBodies);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowTransferRigidAssetConstraints);
	}
}

namespace UE::Chaos::RigidAsset::Private
{
	using Transfer::FBoneFrameTransfer;
	using Transfer::FBoneScale;
	using Transfer::FSkeletonPose;

	USkeletalMesh* GetSourceMesh(UPhysicsAsset* SourcePhysicsAsset, USkeletalMesh* SourceMeshOverride)
	{
		if(SourceMeshOverride)
		{
			return SourceMeshOverride;
		}
		return SourcePhysicsAsset ? SourcePhysicsAsset->GetPreviewMesh() : nullptr;
	}

	// use the connected mapping, or build one with the node settings
	template<typename NodeType>
	FRigidAssetBoneMapping ResolveMapping(const NodeType& Node, UE::Dataflow::FContext& Context, const FRigidAssetBoneMapping* MappingInput, const TObjectPtr<UPhysicsAsset>* SourceInput, const FRigidAssetBoneMatchSettings& Settings, USkeletalMesh* TargetMesh)
	{
		if(Node.IsConnected(MappingInput))
		{
			return Node.GetValue(Context, MappingInput);
		}
		UPhysicsAsset* SourcePhysicsAsset = Node.GetValue(Context, SourceInput);
		return BuildBoneMapping(Settings, SourcePhysicsAsset, GetSourceMesh(SourcePhysicsAsset, nullptr), TargetMesh);
	}

	USkeletalBodySetup* FindBody(const UPhysicsAsset& PhysicsAsset, FName BoneName)
	{
		const int32 BodyIndex = PhysicsAsset.FindBodyIndex(BoneName);
		return (BodyIndex != INDEX_NONE) ? PhysicsAsset.SkeletalBodySetups[BodyIndex].Get() : nullptr;
	}

	UPhysicsConstraintTemplate* FindChildConstraint(const UPhysicsAsset& PhysicsAsset, FName ChildBoneName)
	{
		if(ChildBoneName == NAME_None)
		{
			return nullptr;
		}
		for(UPhysicsConstraintTemplate* Constraint : PhysicsAsset.ConstraintSetup)
		{
			if(Constraint && Constraint->DefaultInstance.ConstraintBone1 == ChildBoneName)
			{
				return Constraint;
			}
		}
		return nullptr;
	}

	// rigid transform of all the supported shapes, used to merge bodies together
	void AppendTransformed(FKAggregateGeom& Dest, const FKAggregateGeom& Source, const FTransform& Transform)
	{
		auto AppendElems = [&Transform]<typename ElemType>(TArray<ElemType>& DestElems, const TArray<ElemType>& SourceElems)
			{
				for(const ElemType& SourceElem : SourceElems)
				{
					ElemType& Elem = DestElems.Add_GetRef(SourceElem);
					Elem.SetTransform(SourceElem.GetTransform() * Transform);
				}
			};
		AppendElems(Dest.SphereElems, Source.SphereElems);
		AppendElems(Dest.BoxElems, Source.BoxElems);
		AppendElems(Dest.SphylElems, Source.SphylElems);
		AppendElems(Dest.TaperedCapsuleElems, Source.TaperedCapsuleElems);
		AppendElems(Dest.ConvexElems, Source.ConvexElems);
	}

	int32 CountUnsupportedElems(const FKAggregateGeom& Geometry)
	{
		return Geometry.LevelSetElems.Num() + Geometry.SkinnedLevelSetElems.Num() + Geometry.MLLevelSetElems.Num() + Geometry.SkinnedTriangleMeshElems.Num();
	}

	FKAggregateGeom TransferGeometry(const FKAggregateGeom& Source, const FBoneFrameTransfer& Frame)
	{
		FKAggregateGeom Result;

		for(const FKSphereElem& SourceElem : Source.SphereElems)
		{
			FKSphereElem& Elem = Result.SphereElems.Add_GetRef(SourceElem);
			Elem.SetTransform(Frame.TransferTransform(SourceElem.GetTransform()));
			Elem.Radius = SourceElem.Radius * static_cast<float>(Frame.GetUniformScale());
		}

		for(const FKBoxElem& SourceElem : Source.BoxElems)
		{
			const FTransform Local = SourceElem.GetTransform();
			FKBoxElem& Elem = Result.BoxElems.Add_GetRef(SourceElem);
			Elem.SetTransform(Frame.TransferTransform(Local));
			Elem.X = SourceElem.X * static_cast<float>(Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::X)));
			Elem.Y = SourceElem.Y * static_cast<float>(Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::Y)));
			Elem.Z = SourceElem.Z * static_cast<float>(Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::Z)));
		}

		// capsules are aligned on their Z axis
		for(const FKSphylElem& SourceElem : Source.SphylElems)
		{
			const FTransform Local = SourceElem.GetTransform();
			const float RadialScale = static_cast<float>(0.5 * (Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::X)) + Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::Y))));
			FKSphylElem& Elem = Result.SphylElems.Add_GetRef(SourceElem);
			Elem.SetTransform(Frame.TransferTransform(Local));
			Elem.Length = SourceElem.Length * static_cast<float>(Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::Z)));
			Elem.Radius = SourceElem.Radius * RadialScale;
		}

		for(const FKTaperedCapsuleElem& SourceElem : Source.TaperedCapsuleElems)
		{
			const FTransform Local = SourceElem.GetTransform();
			const float RadialScale = static_cast<float>(0.5 * (Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::X)) + Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::Y))));
			FKTaperedCapsuleElem& Elem = Result.TaperedCapsuleElems.Add_GetRef(SourceElem);
			Elem.SetTransform(Frame.TransferTransform(Local));
			Elem.Length = SourceElem.Length * static_cast<float>(Frame.GetScaleAlong(Local.GetUnitAxis(EAxis::Z)));
			Elem.Radius0 = SourceElem.Radius0 * RadialScale;
			Elem.Radius1 = SourceElem.Radius1 * RadialScale;
		}

		// the scale is not uniform so we bake everything in the vertices, the hull topology is unchanged
		for(const FKConvexElem& SourceElem : Source.ConvexElems)
		{
			const FTransform Local = SourceElem.GetTransform();
			FKConvexElem& Elem = Result.ConvexElems.Add_GetRef(SourceElem);
			Elem.SetTransform(FTransform::Identity);
			for(FVector& Vertex : Elem.VertexData)
			{
				Vertex = Frame.TransferPoint(Local.TransformPosition(Vertex));
			}
			Elem.ResetChaosConvexMesh();
			Elem.UpdateElemBox();
		}

		return Result;
	}

	// FKConvexElem only knows its volume once its chaos mesh is built, which is not the case for copied or transferred shapes
	double GetGeometryVolume(const FKAggregateGeom& Geometry)
	{
		double Volume = Geometry.GetScaledVolume(FVector::OneVector);
		for(const FKConvexElem& Elem : Geometry.ConvexElems)
		{
			if(!Elem.GetChaosConvexMesh() && Elem.VertexData.Num() >= 4)
			{
				TArray<::Chaos::FConvex::FVec3Type> Vertices;
				Vertices.Reserve(Elem.VertexData.Num());
				for(const FVector& Vertex : Elem.VertexData)
				{
					Vertices.Add(::Chaos::FConvex::FVec3Type(Vertex * Elem.GetTransform().GetScale3D()));
				}
				Volume += ::Chaos::FConvex(Vertices, 0.0).GetVolume();
			}
		}
		return Volume;
	}

	template<typename ElemType, typename LerpSizeType>
	void LerpElems(TArray<ElemType>& Result, const TArray<ElemType>& A, const TArray<ElemType>& B, float Alpha, LerpSizeType&& LerpSize)
	{
		for(int32 Index = 0; Index < A.Num(); ++Index)
		{
			const FTransform TransformA = A[Index].GetTransform();
			const FTransform TransformB = B[Index].GetTransform();
			// collision and mass settings come from the closest shape
			ElemType& Elem = Result.Add_GetRef((Alpha > 0.5f) ? B[Index] : A[Index]);
			Elem.SetTransform(FTransform(
				FQuat::Slerp(TransformA.GetRotation(), TransformB.GetRotation(), Alpha),
				FMath::Lerp(TransformA.GetTranslation(), TransformB.GetTranslation(), static_cast<double>(Alpha))));
			LerpSize(Elem, A[Index], B[Index]);
		}
	}

	/**
	* Blend two transferred geometries element by element
	* only works when both have the same number of each primitive type, convex hulls are not blended and come from the closest geometry
	*/
	bool LerpGeometry(const FKAggregateGeom& A, const FKAggregateGeom& B, float Alpha, FKAggregateGeom& OutResult)
	{
		const bool bCompatible = A.SphereElems.Num() == B.SphereElems.Num()
			&& A.BoxElems.Num() == B.BoxElems.Num()
			&& A.SphylElems.Num() == B.SphylElems.Num()
			&& A.TaperedCapsuleElems.Num() == B.TaperedCapsuleElems.Num();
		if(!bCompatible)
		{
			return false;
		}

		OutResult = FKAggregateGeom();
		LerpElems(OutResult.SphereElems, A.SphereElems, B.SphereElems, Alpha, [Alpha](FKSphereElem& Elem, const FKSphereElem& ElemA, const FKSphereElem& ElemB)
			{
				Elem.Radius = FMath::Lerp(ElemA.Radius, ElemB.Radius, Alpha);
			});
		LerpElems(OutResult.BoxElems, A.BoxElems, B.BoxElems, Alpha, [Alpha](FKBoxElem& Elem, const FKBoxElem& ElemA, const FKBoxElem& ElemB)
			{
				Elem.X = FMath::Lerp(ElemA.X, ElemB.X, Alpha);
				Elem.Y = FMath::Lerp(ElemA.Y, ElemB.Y, Alpha);
				Elem.Z = FMath::Lerp(ElemA.Z, ElemB.Z, Alpha);
			});
		LerpElems(OutResult.SphylElems, A.SphylElems, B.SphylElems, Alpha, [Alpha](FKSphylElem& Elem, const FKSphylElem& ElemA, const FKSphylElem& ElemB)
			{
				Elem.Radius = FMath::Lerp(ElemA.Radius, ElemB.Radius, Alpha);
				Elem.Length = FMath::Lerp(ElemA.Length, ElemB.Length, Alpha);
			});
		LerpElems(OutResult.TaperedCapsuleElems, A.TaperedCapsuleElems, B.TaperedCapsuleElems, Alpha, [Alpha](FKTaperedCapsuleElem& Elem, const FKTaperedCapsuleElem& ElemA, const FKTaperedCapsuleElem& ElemB)
			{
				Elem.Radius0 = FMath::Lerp(ElemA.Radius0, ElemB.Radius0, Alpha);
				Elem.Radius1 = FMath::Lerp(ElemA.Radius1, ElemB.Radius1, Alpha);
				Elem.Length = FMath::Lerp(ElemA.Length, ElemB.Length, Alpha);
			});
		OutResult.ConvexElems = (Alpha > 0.5f) ? B.ConvexElems : A.ConvexElems;
		return true;
	}

	FBoneScale GetBoneLengthScale(const FSkeletonPose& SourcePose, int32 SourceBone, const FSkeletonPose& TargetPose, int32 TargetBone, bool bUniformRadialScale)
	{
		const double SizeRatio = TargetPose.GetSize() / SourcePose.GetSize();
		const double SourceLength = SourcePose.GetBoneLength(SourceBone);
		const double TargetLength = TargetPose.GetBoneLength(TargetBone);

		FBoneScale Scale;
		// leaf bones have no length, fallback to the overall skeleton ratio
		Scale.Axial = (SourceLength > UE_KINDA_SMALL_NUMBER && TargetLength > UE_KINDA_SMALL_NUMBER) ? TargetLength / SourceLength : SizeRatio;
		Scale.Radial = bUniformRadialScale ? SizeRatio : Scale.Axial;
		return Scale;
	}

	struct FVertexExtents
	{
		double Axial = 0.0;
		double Radial = 0.0;
	};

	// extent along the bone direction and average distance to the bone axis going through the vertices center
	bool MeasureVertices(const FBoneVertData& Vertices, const FVector& LocalDirection, FVertexExtents& OutExtents)
	{
		constexpr int32 MinNumVertices = 4;

		// the vertex data holds whole triangles, so let's only keep each vertex once
		// and drop the corners that mostly follow a neighbor bone, unless that leaves too few vertices
		TSet<FVector3f> DrivenPositions;
		TSet<FVector3f> AllPositions;
		for(int32 Index = 0; Index < Vertices.Positions.Num(); ++Index)
		{
			AllPositions.Add(Vertices.Positions[Index]);
			if(Vertices.Weights.IsValidIndex(Index) && Vertices.Weights[Index] >= 0.5f)
			{
				DrivenPositions.Add(Vertices.Positions[Index]);
			}
		}
		const TSet<FVector3f>& Positions = (DrivenPositions.Num() >= MinNumVertices) ? DrivenPositions : AllPositions;
		if(Positions.Num() < MinNumVertices)
		{
			return false;
		}

		FVector Center = FVector::ZeroVector;
		for(const FVector3f& Position : Positions)
		{
			Center += FVector(Position);
		}
		Center /= Positions.Num();

		double MinAlong = TNumericLimits<double>::Max();
		double MaxAlong = TNumericLimits<double>::Lowest();
		double SumAcross = 0.0;
		for(const FVector3f& Position : Positions)
		{
			const FVector Offset = FVector(Position) - Center;
			const double Along = FVector::DotProduct(Offset, LocalDirection);
			MinAlong = FMath::Min(MinAlong, Along);
			MaxAlong = FMath::Max(MaxAlong, Along);
			SumAcross += (Offset - LocalDirection * Along).Size();
		}

		OutExtents.Axial = MaxAlong - MinAlong;
		OutExtents.Radial = SumAcross / Positions.Num();
		return OutExtents.Axial > UE_KINDA_SMALL_NUMBER && OutExtents.Radial > UE_KINDA_SMALL_NUMBER;
	}

	FBoneScale GetSkinnedVerticesScale(USkeletalMesh* SourceMesh, const FSkeletonPose& SourcePose, int32 SourceBone, int32 SourceLod, USkeletalMesh* TargetMesh, const FSkeletonPose& TargetPose, int32 TargetBone, int32 TargetLod, bool& bOutValid)
	{
		const FBoneVertData SourceVertices = GetBoneVertexData(SourcePose.GetBoneName(SourceBone), SourceMesh, SourceLod, EVertexSelectMode::DominantOnly);
		const FBoneVertData TargetVertices = GetBoneVertexData(TargetPose.GetBoneName(TargetBone), TargetMesh, TargetLod, EVertexSelectMode::DominantOnly);

		const FVector SourceDirection = SourcePose.GetComponentTransform(SourceBone).InverseTransformVectorNoScale(SourcePose.GetBoneDirection(SourceBone));
		const FVector TargetDirection = TargetPose.GetComponentTransform(TargetBone).InverseTransformVectorNoScale(TargetPose.GetBoneDirection(TargetBone));

		FVertexExtents SourceExtents;
		FVertexExtents TargetExtents;
		bOutValid = MeasureVertices(SourceVertices, SourceDirection, SourceExtents) && MeasureVertices(TargetVertices, TargetDirection, TargetExtents);
		if(!bOutValid)
		{
			return FBoneScale();
		}
		return FBoneScale{ TargetExtents.Axial / SourceExtents.Axial, TargetExtents.Radial / SourceExtents.Radial };
	}

	void LerpAngularLimits(FConstraintProfileProperties& OutProfile, const FConstraintProfileProperties& A, const FConstraintProfileProperties& B, float Alpha)
	{
		OutProfile.ConeLimit.Swing1LimitDegrees = FMath::Lerp(A.ConeLimit.Swing1LimitDegrees, B.ConeLimit.Swing1LimitDegrees, Alpha);
		OutProfile.ConeLimit.Swing2LimitDegrees = FMath::Lerp(A.ConeLimit.Swing2LimitDegrees, B.ConeLimit.Swing2LimitDegrees, Alpha);
		OutProfile.TwistLimit.TwistLimitDegrees = FMath::Lerp(A.TwistLimit.TwistLimitDegrees, B.TwistLimit.TwistLimitDegrees, Alpha);
	}

	void ScaleAngularLimits(FConstraintProfileProperties& Profile, float Ratio)
	{
		auto ScaleLimit = [Ratio](float& LimitDegrees, EAngularConstraintMotion Motion)
			{
				// locked and free joints stay as they are
				if(Motion == ACM_Limited)
				{
					LimitDegrees = FMath::Clamp(LimitDegrees * Ratio, 0.0f, 180.0f);
				}
			};
		ScaleLimit(Profile.ConeLimit.Swing1LimitDegrees, Profile.ConeLimit.Swing1Motion);
		ScaleLimit(Profile.ConeLimit.Swing2LimitDegrees, Profile.ConeLimit.Swing2Motion);
		ScaleLimit(Profile.TwistLimit.TwistLimitDegrees, Profile.TwistLimit.TwistMotion);
	}

	const FConstraintProfileProperties* FindProfile(const UPhysicsConstraintTemplate& Constraint, FName ProfileName)
	{
		const FPhysicsConstraintProfileHandle* Handle = Constraint.ProfileHandles.FindByPredicate([ProfileName](const FPhysicsConstraintProfileHandle& Item)
			{
				return Item.ProfileName == ProfileName;
			});
		return Handle ? &Handle->ProfileProperties : nullptr;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowMakeRigidAssetBoneMapping::FDataflowMakeRigidAssetBoneMapping(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FRigidDataflowNode(InParam, InGuid)
	, FreezeToOverrides(FDataflowFunctionProperty::FDelegate::CreateRaw(this, &FDataflowMakeRigidAssetBoneMapping::OnFreezeToOverrides))
{
	AddInputs(State, SourcePhysicsAsset, SourceMesh);
	AddOutputs(Mapping, Report);
}

FRigidAssetBoneMapping FDataflowMakeRigidAssetBoneMapping::ComputeMapping(UE::Dataflow::FContext& Context) const
{
	using namespace UE::Chaos::RigidAsset;

	const FPhysicsAssetDataflowState& InState = GetValue(Context, &State);
	UPhysicsAsset* InSourcePhysicsAsset = GetValue(Context, &SourcePhysicsAsset);
	USkeletalMesh* InSourceMesh = UE::Chaos::RigidAsset::Private::GetSourceMesh(InSourcePhysicsAsset, GetValue(Context, &SourceMesh));

	return BuildBoneMapping(MatchSettings, InSourcePhysicsAsset, InSourceMesh, InState.GetMesh());
}

void FDataflowMakeRigidAssetBoneMapping::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if(Out->IsA(&Mapping) || Out->IsA(&Report))
	{
		FRigidAssetBoneMapping OutMapping = ComputeMapping(Context);
		if(!OutMapping.IsValid())
		{
			Context.Error(TEXT("Bone mapping needs a source physics asset with a mesh and a valid target state"), this);
		}

		SetValue(Context, OutMapping.GetReport(), &Report);
		SetValue(Context, MoveTemp(OutMapping), &Mapping);
	}
}

void FDataflowMakeRigidAssetBoneMapping::OnFreezeToOverrides(UE::Dataflow::FContext& Context)
{
	const FRigidAssetBoneMapping CurrentMapping = ComputeMapping(Context);
	for(const FRigidAssetBoneMatch& Match : CurrentMapping.Matches)
	{
		// resampled chains are left to the chain matching as an override cannot express the blend
		if(Match.Stage != ERigidAssetBoneMatchStage::Chain)
		{
			MatchSettings.Overrides.Add(Match.Target, Match.Source);
		}
	}
	Invalidate();
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowTransferRigidAssetBodies::FDataflowTransferRigidAssetBodies(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FRigidDataflowNode(InParam, InGuid)
{
	AddInputs(State, Mapping, SourcePhysicsAsset, Selection, Generator);
	AddPassthroughs(State);
}

void FDataflowTransferRigidAssetBodies::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::RigidAsset;
	using namespace UE::Chaos::RigidAsset::Private;

	if(!Out->IsA(&State))
	{
		return;
	}

	FPhysicsAssetDataflowState InState = GetValue(Context, &State);
	if(!InState.HasData())
	{
		Context.Error(TEXT("Attempted to transfer bodies without a valid asset state"), this);
		SafeForwardInput(Context, &State, &State);
		return;
	}

	const FRigidAssetBoneMapping InMapping = ResolveMapping(*this, Context, &Mapping, &SourcePhysicsAsset, MatchSettings, InState.GetMesh());
	if(!InMapping.IsValid())
	{
		Context.Error(TEXT("Attempted to transfer bodies without a source physics asset and mesh"), this);
		SafeForwardInput(Context, &State, &State);
		return;
	}

	UBoneGeometryGenerator* InGenerator = GetValue(Context, &Generator);
	if(ShapeTransfer == ERigidAssetShapeTransfer::Regenerate && !InGenerator)
	{
		Context.Error(TEXT("Regenerate shape transfer needs a geometry generator"), this);
		SafeForwardInput(Context, &State, &State);
		return;
	}

	const bool bHasSelection = IsConnected(&Selection);
	const FRigidAssetBoneSelection& InSelection = GetValue(Context, &Selection);

	const UPhysicsAsset& SourceAsset = *InMapping.SourcePhysicsAsset;
	USkeletalMesh* SourceMesh = InMapping.SourceMesh;
	USkeletalMesh* TargetMesh = InState.GetMesh();
	const FSkeletonPose SourcePose(SourceMesh->GetRefSkeleton());
	const FSkeletonPose TargetPose(TargetMesh->GetRefSkeleton());

	if(SizeAdaptation == ERigidAssetSizeAdaptation::SkinnedVertices)
	{
		// make sure we have the inverse ref matrices to get the vertex data
		SourceMesh->CalculateInvRefMatrices();
		TargetMesh->CalculateInvRefMatrices();
	}

	// source shapes per bone in their bone space, optionally with the shapes of unmatched bodies merged in
	TMap<FName, FKAggregateGeom> SourceGeometry;
	for(const USkeletalBodySetup* Body : SourceAsset.SkeletalBodySetups)
	{
		if(Body)
		{
			SourceGeometry.Add(Body->BoneName, Body->AggGeom);
		}
	}
	// unmatched source bone -> source bone its shapes were merged into
	TMap<FName, FName> MergedSourceBones;
	if(UnmatchedSourceBodies == ERigidAssetUnmatchedBody::MergeIntoAncestor)
	{
		for(const FName UnmatchedBone : InMapping.UnmatchedSourceBones)
		{
			const int32 Bone = SourcePose.FindBone(UnmatchedBone);
			const FKAggregateGeom* UnmatchedGeometry = SourceGeometry.Find(UnmatchedBone);
			if(Bone == INDEX_NONE || !UnmatchedGeometry)
			{
				continue;
			}
			const FKAggregateGeom GeometryToMerge = *UnmatchedGeometry;

			for(int32 Parent = SourcePose.GetParent(Bone); Parent != INDEX_NONE; Parent = SourcePose.GetParent(Parent))
			{
				const FName ParentName = SourcePose.GetBoneName(Parent);
				FKAggregateGeom* ParentGeometry = SourceGeometry.Find(ParentName);
				if(ParentGeometry && InMapping.IsSourceMatched(ParentName))
				{
					const FTransform ToParent = SourcePose.GetComponentTransform(Bone).GetRelativeTransform(SourcePose.GetComponentTransform(Parent));
					AppendTransformed(*ParentGeometry, GeometryToMerge, ToParent);
					MergedSourceBones.Add(UnmatchedBone, ParentName);
					break;
				}
			}
		}
	}

	auto TransferFromSource = [this, &SourceGeometry, &SourcePose, &TargetPose, SourceMesh, TargetMesh](FName SourceBoneName, int32 TargetBone, FKAggregateGeom& OutGeometry)
		{
			const FKAggregateGeom* Geometry = SourceGeometry.Find(SourceBoneName);
			const int32 SourceBone = SourcePose.FindBone(SourceBoneName);
			if(!Geometry || SourceBone == INDEX_NONE)
			{
				return false;
			}

			FBoneScale Scale;
			if(SizeAdaptation == ERigidAssetSizeAdaptation::BoneLength)
			{
				Scale = GetBoneLengthScale(SourcePose, SourceBone, TargetPose, TargetBone, bUniformRadialScale);
			}
			else if(SizeAdaptation == ERigidAssetSizeAdaptation::SkinnedVertices)
			{
				bool bValid = false;
				Scale = GetSkinnedVerticesScale(SourceMesh, SourcePose, SourceBone, SourceLod, TargetMesh, TargetPose, TargetBone, TargetLod, bValid);
				if(!bValid)
				{
					// not enough skinned vertices to measure, let's use the bones instead
					Scale = GetBoneLengthScale(SourcePose, SourceBone, TargetPose, TargetBone, true);
				}
			}

			const FBoneFrameTransfer Frame(SourcePose, SourceBone, TargetPose, TargetBone, Scale, Alignment == ERigidAssetShapeAlignment::BoneSpace);
			OutGeometry = TransferGeometry(*Geometry, Frame);
			return true;
		};

	// collect the target bones to process, sorted parent first for the generator
	TArray<const FRigidAssetBoneMatch*> MatchesToProcess;
	for(const FRigidAssetBoneMatch& Match : InMapping.Matches)
	{
		if(bHasSelection && !InSelection.Contains(Match.Target))
		{
			continue;
		}
		if(!bReplaceExistingBodies && InState.GetBody(Match.Target))
		{
			continue;
		}
		const bool bSourceHasBody = SourceGeometry.Contains(Match.Source) || SourceGeometry.Contains(Match.BlendSource);
		if(bSourceHasBody && TargetPose.FindBone(Match.Target) != INDEX_NONE)
		{
			MatchesToProcess.Add(&Match);
		}
	}

	TMap<FName, FKAggregateGeom> TargetGeometry;
	// source bones the replicated shapes were made from, per target bone
	TMap<FName, TArray<FName>> TargetGeometrySources;
	if(ShapeTransfer == ERigidAssetShapeTransfer::Regenerate)
	{
		FRigidAssetBoneSelection GeneratorSelection;
		GeneratorSelection.Skeleton = InState.GetSkeleton();
		GeneratorSelection.Mesh = TargetMesh;
		for(const FRigidAssetBoneMatch* Match : MatchesToProcess)
		{
			const int32 TargetBone = TargetPose.FindBone(Match->Target);
			int32 Depth = 0;
			for(int32 Parent = TargetPose.GetParent(TargetBone); Parent != INDEX_NONE; Parent = TargetPose.GetParent(Parent))
			{
				++Depth;
			}
			GeneratorSelection.SelectedBones.Emplace(Match->Target, TargetBone, Depth);
		}
		GeneratorSelection.SortBones();

		for(const FRigidAssetBoneGeometry& Generated : InGenerator->Build(GeneratorSelection))
		{
			if(Generated.Geometry.GeometryElement)
			{
				FKAggregateGeom& Geometry = TargetGeometry.FindOrAdd(Generated.Bone.Name);
				Geometry.VisitShapeAndContainer(*Generated.Geometry.GeometryElement.Get(), []<typename ElemType>(const ElemType& Elem, TArray<ElemType>& Container)
					{
						Container.Add(Elem);
					});
			}
		}
	}
	else
	{
		for(const FRigidAssetBoneMatch* Match : MatchesToProcess)
		{
			const int32 TargetBone = TargetPose.FindBone(Match->Target);

			FKAggregateGeom GeometryA;
			FKAggregateGeom GeometryB;
			const bool bHasA = TransferFromSource(Match->Source, TargetBone, GeometryA);
			const bool bHasB = Match->BlendSource != NAME_None && TransferFromSource(Match->BlendSource, TargetBone, GeometryB);

			FKAggregateGeom Result;
			TArray<FName>& UsedSources = TargetGeometrySources.Add(Match->Target);
			const bool bBlended = bBlendChainShapes && bHasA && bHasB && LerpGeometry(GeometryA, GeometryB, Match->BlendAlpha, Result);
			if(bBlended)
			{
				UsedSources = { Match->Source, Match->BlendSource };
			}
			else
			{
				const bool bUseB = bHasB && (!bHasA || Match->BlendAlpha > 0.5f);
				Result = bUseB ? MoveTemp(GeometryB) : MoveTemp(GeometryA);
				UsedSources = { bUseB ? Match->BlendSource : Match->Source };
			}
			TargetGeometry.Add(Match->Target, MoveTemp(Result));
		}
	}

	// source bone -> target bones that got a body made from it
	TMultiMap<FName, FName> SourceToTargetBodies;
	int32 NumUnsupportedElems = 0;
	for(const FRigidAssetBoneMatch* Match : MatchesToProcess)
	{
		// body properties come from the source that has the most influence
		const FName DominantSource = Match->GetDominantSource();
		USkeletalBodySetup* SourceBody = FindBody(SourceAsset, DominantSource);
		if(!SourceBody)
		{
			SourceBody = FindBody(SourceAsset, (DominantSource == Match->Source) ? Match->BlendSource : Match->Source);
		}
		if(!SourceBody)
		{
			continue;
		}

		// count before skipping so that a body made only of unsupported shapes still gets reported
		NumUnsupportedElems += CountUnsupportedElems(SourceBody->AggGeom);

		FKAggregateGeom* Geometry = TargetGeometry.Find(Match->Target);
		if(!Geometry || Geometry->GetElementCount() == 0)
		{
			continue;
		}

		USkeletalBodySetup* NewBody = CastChecked<USkeletalBodySetup>(StaticDuplicateObject(SourceBody, GetTransientPackage()));
		NewBody->BoneName = Match->Target;

		const double SourceVolume = GetGeometryVolume(SourceGeometry.FindChecked(SourceBody->BoneName));
		NewBody->AggGeom = MoveTemp(*Geometry);
		NewBody->InvalidatePhysicsData();

		if(Mass == ERigidAssetMassTransfer::FromDensity)
		{
			NewBody->DefaultInstance.SetMassOverride(NewBody->DefaultInstance.GetMassOverride(), false);
		}
		else if(Mass == ERigidAssetMassTransfer::ScaleWithVolume && NewBody->DefaultInstance.bOverrideMass && SourceVolume > UE_KINDA_SMALL_NUMBER)
		{
			const double VolumeRatio = GetGeometryVolume(NewBody->AggGeom) / SourceVolume;
			NewBody->DefaultInstance.SetMassOverride(NewBody->DefaultInstance.GetMassOverride() * static_cast<float>(VolumeRatio));
		}

		InState.SetBody(Match->Target, NewBody);

		// only the sources the shapes were actually made from bring their collision pairs
		if(const TArray<FName>* UsedSources = TargetGeometrySources.Find(Match->Target))
		{
			for(const FName UsedSource : *UsedSources)
			{
				SourceToTargetBodies.AddUnique(UsedSource, Match->Target);
			}
		}
		else
		{
			SourceToTargetBodies.AddUnique(SourceBody->BoneName, Match->Target);
		}
	}

	if(bTransferDisabledCollisions)
	{
		auto GetTargetBodies = [&SourceAsset, &MergedSourceBones, &SourceToTargetBodies](int32 SourceBodyIndex, TArray<FName>& OutTargets)
			{
				OutTargets.Reset();
				if(!SourceAsset.SkeletalBodySetups.IsValidIndex(SourceBodyIndex) || !SourceAsset.SkeletalBodySetups[SourceBodyIndex])
				{
					return;
				}
				const FName SourceBone = SourceAsset.SkeletalBodySetups[SourceBodyIndex]->BoneName;
				const FName* MergedInto = MergedSourceBones.Find(SourceBone);
				SourceToTargetBodies.MultiFind(MergedInto ? *MergedInto : SourceBone, OutTargets);
			};

		TArray<FName> TargetsA;
		TArray<FName> TargetsB;
		for(const TPair<FRigidBodyIndexPair, bool>& DisabledPair : SourceAsset.CollisionDisableTable)
		{
			GetTargetBodies(DisabledPair.Key.Indices[0], TargetsA);
			GetTargetBodies(DisabledPair.Key.Indices[1], TargetsB);
			for(const FName TargetA : TargetsA)
			{
				for(const FName TargetB : TargetsB)
				{
					InState.DisableCollision(TargetA, TargetB);
				}
			}
		}
	}

	if(NumUnsupportedElems > 0)
	{
		Context.Warning(FString::Printf(TEXT("%d level set or triangle mesh shapes are not supported and have been skipped"), NumUnsupportedElems), this);
	}

	SetValue(Context, MoveTemp(InState), &State);
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowTransferRigidAssetConstraints::FDataflowTransferRigidAssetConstraints(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FRigidDataflowNode(InParam, InGuid)
{
	AddInputs(State, Mapping, SourcePhysicsAsset);
	AddPassthroughs(State);
}

void FDataflowTransferRigidAssetConstraints::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::RigidAsset;
	using namespace UE::Chaos::RigidAsset::Private;

	if(!Out->IsA(&State))
	{
		return;
	}

	FPhysicsAssetDataflowState InState = GetValue(Context, &State);
	if(!InState.HasData())
	{
		Context.Error(TEXT("Attempted to transfer constraints without a valid asset state"), this);
		SafeForwardInput(Context, &State, &State);
		return;
	}

	const FRigidAssetBoneMapping InMapping = ResolveMapping(*this, Context, &Mapping, &SourcePhysicsAsset, MatchSettings, InState.GetMesh());
	if(!InMapping.IsValid())
	{
		Context.Error(TEXT("Attempted to transfer constraints without a source physics asset and mesh"), this);
		SafeForwardInput(Context, &State, &State);
		return;
	}

	const UPhysicsAsset& SourceAsset = *InMapping.SourcePhysicsAsset;
	const FSkeletonPose SourcePose(InMapping.SourceMesh->GetRefSkeleton());
	const FSkeletonPose TargetPose(InState.GetMesh()->GetRefSkeleton());
	const double SizeRatio = TargetPose.GetSize() / SourcePose.GetSize();

	TSet<FName> ExistingChildBones;
	for(const UPhysicsConstraintTemplate* Constraint : InState.Constraints)
	{
		if(Constraint)
		{
			ExistingChildBones.Add(Constraint->DefaultInstance.ConstraintBone1);
		}
	}

	TArray<TObjectPtr<UPhysicsConstraintTemplate>> NewConstraints;
	TSet<FName> NewChildBones;

	for(const USkeletalBodySetup* Body : InState.GetBodies())
	{
		const FName TargetName = Body ? Body->BoneName : NAME_None;
		const FRigidAssetBoneMatch* Match = InMapping.FindByTarget(TargetName);
		const int32 TargetBone = TargetPose.FindBone(TargetName);
		if(!Match || TargetBone == INDEX_NONE)
		{
			continue;
		}
		if(!bReplaceExistingConstraints && ExistingChildBones.Contains(TargetName))
		{
			continue;
		}

		// connect to the closest ancestor that has a body
		int32 ParentBone = TargetPose.GetParent(TargetBone);
		while(ParentBone != INDEX_NONE && !InState.GetBody(TargetPose.GetBoneName(ParentBone)))
		{
			ParentBone = TargetPose.GetParent(ParentBone);
		}
		if(ParentBone == INDEX_NONE)
		{
			continue;
		}

		const UPhysicsConstraintTemplate* ConstraintA = FindChildConstraint(SourceAsset, Match->Source);
		const UPhysicsConstraintTemplate* ConstraintB = FindChildConstraint(SourceAsset, Match->BlendSource);
		const bool bPreferB = ConstraintB && (!ConstraintA || Match->BlendAlpha > 0.5f);
		const UPhysicsConstraintTemplate* TemplateConstraint = bPreferB ? ConstraintB : ConstraintA;
		if(!TemplateConstraint)
		{
			continue;
		}

		const int32 SourceBone = SourcePose.FindBone(TemplateConstraint->DefaultInstance.ConstraintBone1);
		if(SourceBone == INDEX_NONE)
		{
			continue;
		}

		UPhysicsConstraintTemplate* NewConstraint = CastChecked<UPhysicsConstraintTemplate>(StaticDuplicateObject(TemplateConstraint, GetTransientPackage()));
		FConstraintInstance& Instance = NewConstraint->DefaultInstance;
		Instance.JointName = TargetName;
		Instance.ConstraintBone1 = TargetName;
		Instance.ConstraintBone2 = TargetPose.GetBoneName(ParentBone);

		// the source frames may not line up in the ref pose: rotating the parent frame is how limits are made asymmetric
		// (like a hip that bends forward much more than backward), so we keep that rotation relative to the child frame
		FQuat SourceFrameOffset = FQuat::Identity;
		const int32 SourceParentBone = SourcePose.FindBone(TemplateConstraint->DefaultInstance.ConstraintBone2);
		if(SourceParentBone != INDEX_NONE)
		{
			const FQuat SourceChildFrame = SourcePose.GetComponentTransform(SourceBone).GetRotation() * TemplateConstraint->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1).GetRotation();
			const FQuat SourceParentFrame = SourcePose.GetComponentTransform(SourceParentBone).GetRotation() * TemplateConstraint->DefaultInstance.GetRefFrame(EConstraintFrame::Frame2).GetRotation();
			SourceFrameOffset = SourceChildFrame.Inverse() * SourceParentFrame;
		}

		FTransform ChildFrame = TemplateConstraint->DefaultInstance.GetRefFrame(EConstraintFrame::Frame1);
		if(Frames == ERigidAssetConstraintFrames::Align)
		{
			const FBoneFrameTransfer Frame(SourcePose, SourceBone, TargetPose, TargetBone, FBoneScale{ SizeRatio, SizeRatio }, false);
			ChildFrame = Frame.TransferTransform(ChildFrame);
		}
		FTransform ChildBoneTransform = TargetPose.GetComponentTransform(TargetBone);
		FTransform ParentBoneTransform = TargetPose.GetComponentTransform(ParentBone);
		ChildBoneTransform.SetScale3D(FVector::OneVector);
		ParentBoneTransform.SetScale3D(FVector::OneVector);
		const FTransform ParentFrame = (FTransform(SourceFrameOffset) * ChildFrame * ChildBoneTransform).GetRelativeTransform(ParentBoneTransform);

		Instance.SetRefFrame(EConstraintFrame::Frame1, ChildFrame);
		Instance.SetRefFrame(EConstraintFrame::Frame2, ParentFrame);

		if(bBlendChainLimits && ConstraintA && ConstraintB && ConstraintA != ConstraintB)
		{
			LerpAngularLimits(Instance.ProfileInstance, ConstraintA->DefaultInstance.ProfileInstance, ConstraintB->DefaultInstance.ProfileInstance, Match->BlendAlpha);
			for(FPhysicsConstraintProfileHandle& Handle : NewConstraint->ProfileHandles)
			{
				const FConstraintProfileProperties* ProfileA = FindProfile(*ConstraintA, Handle.ProfileName);
				const FConstraintProfileProperties* ProfileB = FindProfile(*ConstraintB, Handle.ProfileName);
				if(ProfileA && ProfileB)
				{
					LerpAngularLimits(Handle.ProfileProperties, *ProfileA, *ProfileB, Match->BlendAlpha);
				}
			}
		}

		if(ChainLimits == ERigidAssetChainLimits::PreserveChainTotal && !FMath::IsNearlyEqual(Match->ChainRatio, 1.0f))
		{
			ScaleAngularLimits(Instance.ProfileInstance, Match->ChainRatio);
			for(FPhysicsConstraintProfileHandle& Handle : NewConstraint->ProfileHandles)
			{
				ScaleAngularLimits(Handle.ProfileProperties, Match->ChainRatio);
			}
		}

#if WITH_EDITOR
		NewConstraint->SetDefaultProfile(Instance);
#endif

		NewConstraints.Add(NewConstraint);
		NewChildBones.Add(TargetName);
	}

	TCopyOnWriteArray<TObjectPtr<UPhysicsConstraintTemplate>> OutConstraints;
	for(const TObjectPtr<UPhysicsConstraintTemplate>& Constraint : InState.Constraints)
	{
		if(Constraint && !NewChildBones.Contains(Constraint->DefaultInstance.ConstraintBone1))
		{
			OutConstraints.Add(Constraint);
		}
	}
	OutConstraints.Append(NewConstraints);
	InState.Constraints = MoveTemp(OutConstraints);

	SetValue(Context, MoveTemp(InState), &State);
}
