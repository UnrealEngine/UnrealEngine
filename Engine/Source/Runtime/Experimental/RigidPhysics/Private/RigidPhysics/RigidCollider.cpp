// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidCollider.h"
#include "Chaos/CollisionFilterData.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Physics/Experimental/ChaosInterfaceUtils.h"
#include "Physics/PhysicsInterfaceTypes.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "RigidPhysics/RigidLog.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	FRigidShapeInstance::FRigidShapeInstance()
		: PerShapeData(nullptr)
	{
	}

	FRigidShapeInstance::FRigidShapeInstance(Chaos::FPerShapeData* InPerShapeData)
		: PerShapeData(InPerShapeData)
	{
	}

	FRigidShapeInstance::~FRigidShapeInstance()
	{
	}

	Chaos::FPerShapeData* FRigidShapeInstance::GetPerShapeData() const
	{
		return PerShapeData;
	}

	Chaos::FConstImplicitObjectPtr FRigidShapeInstance::GetImplicitObject() const
	{
		if (PerShapeData != nullptr)
		{
			return PerShapeData->GetGeometry();
		}
		return Chaos::FConstImplicitObjectPtr();
	}

}


namespace UE::Physics
{
	FVector3f MakeSolidBoxInertia(float InMass, const FVector3f& InSize)
	{
		FVector3f SizeSq = InSize * InSize;
		return (InMass / 12.0f) * FVector3f(
			SizeSq.Y + SizeSq.Z,
			SizeSq.X + SizeSq.Z,
			SizeSq.X + SizeSq.Y);
	}

	FRigidShapeInstancePtr MakeShapeInstanceFromAddParams(const FGeometryAddParams& InParams)
	{
		TArray<Chaos::FImplicitObjectPtr> Geoms;
		Chaos::FShapesArray Shapes;
		ChaosInterface::CreateGeometry(InParams, Geoms, Shapes);

		if (Shapes.Num() != 1)
		{
			UE_LOGFMT(LogRigidPhysics, Warning, "MakeShapeInstanceFromAddParams is intended to be used for single shapes only. Have {0} shapes.", Shapes.Num());
		}

		if (Shapes.Num() > 0)
		{
			return FRigidShapeInstancePtr(Shapes[0].Release());
		}

		return FRigidShapeInstancePtr();
	}

	FRigidShapeInstancePtr MakeColliderFromAggGeom(
		FKAggregateGeom& InAggGeom, 
		const FVector3d& InScale,
		ECollisionTraceFlag CollisionTraceFlag,
		UPhysicalMaterial* InSimpleMaterial,
		const TArrayView<UPhysicalMaterial*>& InComplexMaterials,
		const TArrayView<FPhysicalMaterialMaskParams>& InComplexMaterialMasks,
		const FTransform& InRelativeTransform)
	{
		// Not used - filters are set up after
		FBodyCollisionData BodyCollisionData;

		FGeometryAddParams AddParams;
		AddParams.bDoubleSided = false;
		AddParams.CollisionData = BodyCollisionData;
		AddParams.CollisionTraceType = CollisionTraceFlag;
		AddParams.Scale = InScale;
		AddParams.SimpleMaterial = InSimpleMaterial;
		AddParams.ComplexMaterials = InComplexMaterials;
		AddParams.ComplexMaterialMasks = InComplexMaterialMasks;
		AddParams.LocalTransform = InRelativeTransform;
		AddParams.WorldTransform = FTransform::Identity;
		AddParams.Geometry = &InAggGeom;
		//AddParams.TriMeshGeometries = MakeArrayView(TriMeshGeometries);

		return MakeShapeInstanceFromAddParams(AddParams);
	}

	FRigidShapeInstancePtr MakeBoxShape(const FVector3f& InSize, const FVector3f& InCenter, UPhysicalMaterial* InMaterial)
	{
		using namespace Chaos;

		// Single Box
		FKBoxElem BoxElem = FKBoxElem(InSize.X, InSize.Y, InSize.Z);
		BoxElem.Center = FVector(InCenter);

		FKAggregateGeom AggGeom;
		AggGeom.AddElement(BoxElem);

		FRigidShapeInstancePtr Collider = MakeColliderFromAggGeom(
			AggGeom, 
			FVector3d::One(),
			ECollisionTraceFlag::CTF_UseSimpleAsComplex,
			InMaterial,
			{},
			{},
			FTransform3d::Identity);

		if (Collider.IsValid())
		{
			const EFilterFlags FilterFlags = EFilterFlags::SimpleCollision | EFilterFlags::ContactNotify | EFilterFlags::ModifyContacts;
			const Filter::FShapeFilterData ShapeFilter = Filter::FShapeFilterBuilder::BuildBlockAll(FilterFlags);
			Collider->GetPerShapeData()->SetQueryEnabled(true);
			Collider->GetPerShapeData()->SetSimEnabled(true);
			Collider->GetPerShapeData()->SetShapeFilterData(ShapeFilter);
		}

		return Collider;
	}
}


#endif // UE_RIGIDPHYSICS_API_ENABLED