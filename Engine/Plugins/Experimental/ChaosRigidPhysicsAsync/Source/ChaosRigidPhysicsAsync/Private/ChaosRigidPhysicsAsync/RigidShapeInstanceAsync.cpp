// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidShapeInstanceAsync.h"


#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/Convex.h"
#include "Chaos/ShapeInstance.h"
#include "Chaos/TriangleMeshImplicitObject.h"

#include "Physics/Experimental/ChaosInterfaceUtils.h"
#include "PhysicsEngine/AggregateGeom.h"

namespace Chaos::Rigids::Async
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(FRigidShapeInstanceAsync, UE::Physics::IRigidShapeInstance);

	Chaos::FPerShapeData* FRigidShapeInstanceAsync::Create(const UE::Physics::FRigidShapeInstanceSetup& InSetup)
	{
		const UE::Physics::FAnyGeometry& InGeometry = InSetup.Geometry;
		FKAggregateGeom AggGeom;
		InGeometry.Visit([&AggGeom]<typename GeometryType>(const GeometryType& Geometry)
		{
			if constexpr (std::is_same_v<GeometryType, UE::Physics::FBoxGeometry>)
			{
				const FVector3f Extents = Geometry.GetExtents();
				FKBoxElem BoxElem = FKBoxElem(Extents.X, Extents.Y, Extents.Z);
				BoxElem.Center = FVector::Zero();
				AggGeom.AddElement(BoxElem);
			}
			else if constexpr (std::is_same_v<GeometryType, UE::Physics::FSphereGeometry>)
			{
				FKSphereElem SphereElem = FKSphereElem(Geometry.GetRadius());
				SphereElem.Center = FVector::Zero();
				AggGeom.AddElement(SphereElem);
			}
			else if constexpr (std::is_same_v<GeometryType, UE::Physics::FCapsuleGeometry>)
			{
				const float Radius = Geometry.GetRadius();
				const float Length = Geometry.GetSegmentHalfLength() * 2;
				FKSphylElem CapsuleElement = FKSphylElem(Radius, Length);
				CapsuleElement.Center = FVector::Zero();
				AggGeom.AddElement(CapsuleElement);
			}
			else if constexpr (std::is_same_v<GeometryType, UE::Physics::FConvexGeometry>)
			{
				ensureMsgf(false, TEXT("TODO"));
			}
			else if constexpr (std::is_same_v<GeometryType, UE::Physics::FTriangleMeshGeometry>)
			{
				ensureMsgf(false, TEXT("TODO"));
			}
			else
			{
				static_assert(false, "Unsupported shape type");
			}
		});

		// Not used - filters are set up after
		FBodyCollisionData BodyCollisionData;

		FGeometryAddParams AddParams;
		AddParams.bDoubleSided = false;
		AddParams.CollisionData = BodyCollisionData;
		AddParams.CollisionTraceType = ECollisionTraceFlag::CTF_UseSimpleAsComplex;
		AddParams.Scale = FVector3d::One();
		AddParams.SimpleMaterial = nullptr;
		AddParams.ComplexMaterials = {};
		AddParams.ComplexMaterialMasks = {};
		AddParams.LocalTransform = FTransform(InSetup.LocalTransform);
		AddParams.WorldTransform = FTransform::Identity;
		AddParams.Geometry = &AggGeom;

		TArray<Chaos::FImplicitObjectPtr> Geoms;
		Chaos::FShapesArray Shapes;
		ChaosInterface::CreateGeometry(AddParams, Geoms, Shapes);

		if (Shapes.Num() != 1)
		{
			UE_LOGFMT(LogRigidPhysics, Warning, "MakeShapeInstanceFromAddParams is intended to be used for single shapes only. Have {0} shapes.", Shapes.Num());
		}

		Chaos::FPerShapeData* PerShapeData = nullptr;
		if (Shapes.Num() > 0)
		{
			PerShapeData = Shapes[0].Release();
		}

		if (PerShapeData != nullptr)
		{
			const Chaos::EFilterFlags FilterFlags = Chaos::EFilterFlags::SimpleCollision | Chaos::EFilterFlags::ContactNotify | Chaos::EFilterFlags::ModifyContacts;
			const Chaos::Filter::FShapeFilterData ShapeFilter = Chaos::Filter::FShapeFilterBuilder::BuildBlockAll(FilterFlags);
			PerShapeData->SetQueryEnabled(true);
			PerShapeData->SetSimEnabled(true);
			PerShapeData->SetShapeFilterData(ShapeFilter);
		}
		return PerShapeData;
	}

	UE::Physics::FRigidShapeInstanceHandle FRigidShapeInstanceAsync::GetHandle() const
	{
		return Handle;
	}

	UE::Physics::FAnyGeometry FRigidShapeInstanceAsync::GetGeometry() const
	{
		using FImplicitTransformed = TImplicitObjectTransformed<FReal, 3>;
		using FBoxGeometry = UE::Physics::FBoxGeometry;
		using FSphereGeometry = UE::Physics::FSphereGeometry;
		using FCapsuleGeometry = UE::Physics::FCapsuleGeometry;
		using FAnyGeometry = UE::Physics::FAnyGeometry;

		const FImplicitObject* ImplicitGeom = PerShapeData->GetGeometry();
		EImplicitObjectType ImplicitType = ImplicitGeom->GetType();
		// TODO: Looks like there's other "wrapper" types like instanced and scaled that should be handled.
		if (ImplicitType == ImplicitObjectType::Transformed)
		{
			const FImplicitTransformed& Transformed = ImplicitGeom->GetObjectChecked<FImplicitTransformed>();
			ImplicitGeom = Transformed.GetTransformedObject();
			ImplicitType = ImplicitGeom->GetType();
		}

		switch (ImplicitType)
		{
			case ImplicitObjectType::Sphere:
			{
				return FSphereGeometry(ImplicitGeom->GetObjectChecked<FImplicitSphere3>().GetRadiusf());
			}
			case ImplicitObjectType::Box:
			{
				return FBoxGeometry(FVector3f(ImplicitGeom->GetObjectChecked<FImplicitBox3>().Extents()));
			}
			case ImplicitObjectType::Capsule:
			{
				const FImplicitCapsule3& Capsule = ImplicitGeom->GetObjectChecked<FImplicitCapsule3>();
				return FCapsuleGeometry(Capsule.GetRadiusf(), Capsule.GetHeightf() / 2.0f);
			}
			default:
			{
				ensureMsgf(false, TEXT("TODO"));
				break;
			}
		}
		return FAnyGeometry();
	}

	FTransform3f FRigidShapeInstanceAsync::GetLocalTransform() const
	{
		using FImplicitTransformed = TImplicitObjectTransformed<FReal, 3>;

		const FImplicitObjectRef Geom = PerShapeData->GetGeometry();
		switch (Geom->GetType())
		{
			case ImplicitObjectType::Sphere:
			{
				FImplicitSphere3& Sphere = Geom->GetObjectChecked<FImplicitSphere3>();
				return FTransform3f(Sphere.GetCenterf());
			}
			case ImplicitObjectType::Box:
			{
				FImplicitBox3& Box = Geom->GetObjectChecked<FImplicitBox3>();
				return FTransform3f(FVector3f(Box.Center()));
			}
			case ImplicitObjectType::Capsule:
			{
				FImplicitCapsule3& Capsule = Geom->GetObjectChecked<FImplicitCapsule3>();
				FQuat4f Rotation = FQuat4f::FindBetween(FVector3f(0, 0, 1), Capsule.GetAxisf());
				return FTransform3f(Rotation, Capsule.GetCenterf());
			}
			case ImplicitObjectType::Transformed:
			{
				const FImplicitTransformed& Transformed = Geom->GetObjectChecked<FImplicitTransformed>();
				return FTransform3f(Transformed.GetTransform());
			}
			default:
			{
				ensureMsgf(false, TEXT("TODO"));
				break;
			}
		}
		return FTransform3f();
	}

	Chaos::Filter::FShapeFilterData FRigidShapeInstanceAsync::GetShapeFilter() const
	{
		return PerShapeData->GetShapeFilterData();
	}

	void FRigidShapeInstanceAsync::SetShapeFilter(const FShapeFilterData& ShapeFilter)
	{
		PerShapeData->SetShapeFilterData(ShapeFilter);
	}
} // namespace Chaos::Rigids::Async

#endif // UE_RIGIDPHYSICS_API_ENABLED
