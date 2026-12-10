// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsAssetCollisionNodes.h"

#include "Chaos/Box.h"
#include "Chaos/Capsule.h"
#include "Chaos/Convex.h"
#include "Chaos/GJK.h"
#include "Chaos/ImplicitObject.h"
#include "Chaos/Sphere.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Engine/EngineTypes.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ReferenceSkeleton.h"

#define LOCTEXT_NAMESPACE "PhysicsAssetCollisionNodes"

namespace UE::Dataflow
{
	void RegisterPhysicsAssetCollisionNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowDisableOverlappingBodiesCollision);
	}
}

namespace UE::Chaos::RigidAsset::Private
{
	/** One convex shape of a body, in component space */
	struct FOverlapShape
	{
		::Chaos::FImplicitObjectPtr Geometry;
		FTransform Transform;
		::Chaos::FAABB3 Bounds;
	};

	struct FOverlapBody
	{
		FName BoneName;
		int32 BoneIndex = INDEX_NONE;
		TArray<FOverlapShape> Shapes;
		::Chaos::FAABB3 Bounds = ::Chaos::FAABB3::EmptyAABB();
	};

	void AddShape(FOverlapBody& Body, ::Chaos::FImplicitObjectPtr&& Geometry, const FTransform& ElemTransform, const FTransform& BoneTransform)
	{
		FOverlapShape& Shape = Body.Shapes.AddDefaulted_GetRef();
		Shape.Geometry = MoveTemp(Geometry);
		Shape.Transform = ElemTransform * BoneTransform;
		Shape.Transform.RemoveScaling();
		Shape.Bounds = Shape.Geometry->CalculateTransformedBounds(Shape.Transform);
		Body.Bounds.GrowToInclude(Shape.Bounds);
	}

	FOverlapBody MakeOverlapBody(const USkeletalBodySetup& BodySetup, int32 BoneIndex, const FTransform& BoneTransform)
	{
		using namespace ::Chaos;

		FOverlapBody Body;
		Body.BoneName = BodySetup.BoneName;
		Body.BoneIndex = BoneIndex;

		const FKAggregateGeom& Geometry = BodySetup.AggGeom;
		for(const FKSphereElem& Elem : Geometry.SphereElems)
		{
			if(CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
			{
				AddShape(Body, FImplicitObjectPtr(new ::Chaos::FSphere(FVec3::ZeroVector, Elem.Radius)), Elem.GetTransform(), BoneTransform);
			}
		}
		for(const FKBoxElem& Elem : Geometry.BoxElems)
		{
			if(CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
			{
				const FVec3 HalfExtents(Elem.X * 0.5f, Elem.Y * 0.5f, Elem.Z * 0.5f);
				AddShape(Body, FImplicitObjectPtr(new FImplicitBox3(-HalfExtents, HalfExtents)), Elem.GetTransform(), BoneTransform);
			}
		}
		for(const FKSphylElem& Elem : Geometry.SphylElems)
		{
			if(CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
			{
				const FVec3 HalfSegment(0.0, 0.0, Elem.Length * 0.5f);
				AddShape(Body, FImplicitObjectPtr(new FCapsule(-HalfSegment, HalfSegment, Elem.Radius)), Elem.GetTransform(), BoneTransform);
			}
		}
		for(const FKTaperedCapsuleElem& Elem : Geometry.TaperedCapsuleElems)
		{
			if(CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
			{
				// use the largest radius, a slightly larger shape is fine for an overlap test
				const FVec3 HalfSegment(0.0, 0.0, Elem.Length * 0.5f);
				AddShape(Body, FImplicitObjectPtr(new FCapsule(-HalfSegment, HalfSegment, FMath::Max(Elem.Radius0, Elem.Radius1))), Elem.GetTransform(), BoneTransform);
			}
		}
		for(const FKConvexElem& Elem : Geometry.ConvexElems)
		{
			if(CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()) && Elem.VertexData.Num() >= 4)
			{
				// the shape transform cannot carry a scale, so bake it into the vertices
				const FTransform ElemTransform = Elem.GetTransform();
				TArray<FConvex::FVec3Type> Vertices;
				Vertices.Reserve(Elem.VertexData.Num());
				for(const FVector& Vertex : Elem.VertexData)
				{
					Vertices.Add(FConvex::FVec3Type(Vertex * ElemTransform.GetScale3D()));
				}
				AddShape(Body, FImplicitObjectPtr(new FConvex(Vertices, 0.0)), ElemTransform, BoneTransform);
			}
		}

		return Body;
	}

	template<typename FuncType>
	bool VisitConvexGeometry(const ::Chaos::FImplicitObject& Geometry, FuncType&& Func)
	{
		using namespace ::Chaos;

		switch(Geometry.GetType())
		{
		case ImplicitObjectType::Sphere:
			return Func(Geometry.GetObjectChecked<::Chaos::FSphere>());
		case ImplicitObjectType::Box:
			return Func(Geometry.GetObjectChecked<FImplicitBox3>());
		case ImplicitObjectType::Capsule:
			return Func(Geometry.GetObjectChecked<FCapsule>());
		case ImplicitObjectType::Convex:
			return Func(Geometry.GetObjectChecked<FConvex>());
		default:
			return false;
		}
	}

	bool ShapesOverlap(const FOverlapShape& ShapeA, const FOverlapShape& ShapeB, ::Chaos::FReal Margin)
	{
		const ::Chaos::FRigidTransform3 BToA = ShapeB.Transform.GetRelativeTransform(ShapeA.Transform);

		return VisitConvexGeometry(*ShapeA.Geometry, [&ShapeB, &BToA, Margin]<typename GeometryTypeA>(const GeometryTypeA& GeometryA)
			{
				return VisitConvexGeometry(*ShapeB.Geometry, [&GeometryA, &BToA, Margin]<typename GeometryTypeB>(const GeometryTypeB& GeometryB)
					{
						return ::Chaos::GJKIntersection<::Chaos::FReal>(GeometryA, GeometryB, BToA, Margin);
					});
			});
	}

	bool BodiesOverlap(const FOverlapBody& BodyA, const FOverlapBody& BodyB, ::Chaos::FReal Margin)
	{
		::Chaos::FAABB3 InflatedBounds = BodyA.Bounds;
		InflatedBounds.Thicken(Margin);
		if(!InflatedBounds.Intersects(BodyB.Bounds))
		{
			return false;
		}

		for(const FOverlapShape& ShapeA : BodyA.Shapes)
		{
			::Chaos::FAABB3 InflatedShapeBounds = ShapeA.Bounds;
			InflatedShapeBounds.Thicken(Margin);

			for(const FOverlapShape& ShapeB : BodyB.Shapes)
			{
				if(InflatedShapeBounds.Intersects(ShapeB.Bounds) && ShapesOverlap(ShapeA, ShapeB, Margin))
				{
					return true;
				}
			}
		}

		return false;
	}

	/** Number of bones between two bones going through their closest common ancestor, INDEX_NONE if they are not connected */
	int32 GetBoneDistance(const FReferenceSkeleton& RefSkeleton, int32 BoneA, int32 BoneB)
	{
		TMap<int32, int32> AncestorDistancesA;
		int32 Distance = 0;
		for(int32 Bone = BoneA; Bone != INDEX_NONE; Bone = RefSkeleton.GetRawParentIndex(Bone))
		{
			AncestorDistancesA.Add(Bone, Distance++);
		}

		Distance = 0;
		for(int32 Bone = BoneB; Bone != INDEX_NONE; Bone = RefSkeleton.GetRawParentIndex(Bone))
		{
			if(const int32* DistanceA = AncestorDistancesA.Find(Bone))
			{
				return *DistanceA + Distance;
			}
			++Distance;
		}

		return INDEX_NONE;
	}
}

FDataflowDisableOverlappingBodiesCollision::FDataflowDisableOverlappingBodiesCollision(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FRigidDataflowNode(InParam, InGuid)
{
	AddInputs(State, Selection);
	AddPassthroughs(State);
}

void FDataflowDisableOverlappingBodiesCollision::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::RigidAsset::Private;

	if(!Out->IsA(&State))
	{
		return;
	}

	FPhysicsAssetDataflowState InState = GetValue(Context, &State);

	if(!InState.HasData())
	{
		SafeForwardInput(Context, &State, &State);
		return;
	}

	const FRigidAssetBoneSelection& InSelection = GetValue(Context, &Selection);
	const bool bHasSelection = IsConnected(&Selection);

	// bodies are placed with the mesh reference pose, the same one used to author them
	const FReferenceSkeleton& RefSkeleton = InState.GetMesh()->GetRefSkeleton();
	const TArray<FTransform>& LocalPose = RefSkeleton.GetRawRefBonePose();
	TArray<FTransform> ComponentPose;
	ComponentPose.SetNum(LocalPose.Num());
	for(int32 Bone = 0; Bone < LocalPose.Num(); ++Bone)
	{
		const int32 Parent = RefSkeleton.GetRawParentIndex(Bone);
		ComponentPose[Bone] = (Parent == INDEX_NONE) ? LocalPose[Bone] : LocalPose[Bone] * ComponentPose[Parent];
	}

	TArray<FOverlapBody> Bodies;
	for(const USkeletalBodySetup* BodySetup : InState.GetBodies())
	{
		const int32 Bone = BodySetup ? RefSkeleton.FindRawBoneIndex(BodySetup->BoneName) : INDEX_NONE;
		if(Bone != INDEX_NONE)
		{
			FOverlapBody Body = MakeOverlapBody(*BodySetup, Bone, ComponentPose[Bone]);
			if(!Body.Shapes.IsEmpty())
			{
				Bodies.Add(MoveTemp(Body));
			}
		}
	}

	for(int32 IndexA = 0; IndexA < Bodies.Num(); ++IndexA)
	{
		const FOverlapBody& BodyA = Bodies[IndexA];
		for(int32 IndexB = IndexA + 1; IndexB < Bodies.Num(); ++IndexB)
		{
			const FOverlapBody& BodyB = Bodies[IndexB];

			if(bHasSelection && !InSelection.Contains(BodyA.BoneName) && !InSelection.Contains(BodyB.BoneName))
			{
				continue;
			}
			if(MaxBoneDistance > 0)
			{
				const int32 Distance = GetBoneDistance(RefSkeleton, BodyA.BoneIndex, BodyB.BoneIndex);
				if(Distance == INDEX_NONE || Distance > MaxBoneDistance)
				{
					continue;
				}
			}
			if(InState.IsCollisionDisabled(BodyA.BoneName, BodyB.BoneName))
			{
				continue;
			}

			if(BodiesOverlap(BodyA, BodyB, Margin))
			{
				InState.DisableCollision(BodyA.BoneName, BodyB.BoneName);
			}
		}
	}

	SetValue(Context, MoveTemp(InState), &State);
}

#undef LOCTEXT_NAMESPACE
