// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigDynamicsExecution.h"
#include "RigDynamicsColliderComponent.h"
#include "RigDynamicsSolverComponent.h"

#include "RigDynamicsColliderExecution.generated.h"

#define UE_API CONTROLRIGDYNAMICS_API

//======================================================================================================================
// Spawns a new dynamics collider as a component on the owner element. These colliders track the
// input pose, but do not track the simulated pose - so don't expect good results if you enable
// collisions between particles and colliders that are attached to bones that are themselves simulated.
// Note: This node only runs as part of the construction event.
USTRUCT(meta = (DisplayName = "Spawn Dynamics Collider", Keywords = "Add,Construction,Create,New,Shape,Collision", Varying))
struct FRigUnit_SpawnDynamicsCollider : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The owner of the newly created component (must be set/valid)
	UPROPERTY(meta = (Input, BoneName))
	FRigElementKey Owner = FRigElementKey(TEXT(""), ERigElementType::Bone);

	// Optional solver - if set (and valid), it will be added to this solver component
	UPROPERTY(meta = (Input, DisplayName = "Solver Component Key"))
	FRigComponentKey DynamicsSolverComponentKey = FRigComponentKey(
		FRigElementKey(TEXT("Root"), ERigElementType::Bone), FRigDynamicsSolverComponent::GetDefaultName());

	// The name to give the new collider component. Only used as a starting point - if another
	// component with this name already exists on the owner element, the hierarchy will append a
	// unique suffix. Read DynamicsColliderComponentKey to find the name that was actually assigned.
	UPROPERTY(meta = (Input))
	FName ColliderComponentName = FRigDynamicsColliderComponent::GetDefaultName();

	// The collider shapes
	UPROPERTY(meta = (Input))
	FRigDynamicsShapeCollection Shapes;

	// The Dynamics Collider component key that was created
	UPROPERTY(meta = (Output, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey;
};

//======================================================================================================================
// Sets the properties of a named box shape on a Dynamics collider. Name is used to find the shape.
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Box", Varying))
struct FRigUnit_HierarchySetDynamicsColliderBox : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The box shape data (Name is used to find the shape to update)
	UPROPERTY(meta = (Input))
	FRigDynamicsShapeBox Box;
};

//======================================================================================================================
// Sets the properties of a named capsule shape on a Dynamics collider. Name is used to find the shape.
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Capsule", Varying))
struct FRigUnit_HierarchySetDynamicsColliderCapsule : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The capsule shape data (Name is used to find the shape to update)
	UPROPERTY(meta = (Input))
	FRigDynamicsShapeCapsule Capsule;
};

//======================================================================================================================
// Sets the properties of a named plane shape on a Dynamics collider. Name is used to find the shape.
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Plane", Varying))
struct FRigUnit_HierarchySetDynamicsColliderPlane : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The plane shape data (Name is used to find the shape to update)
	UPROPERTY(meta = (Input))
	FRigDynamicsShapePlane Plane;
};

//======================================================================================================================
// Sets the transform of a named box shape on a Dynamics collider
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Box TM", Varying))
struct FRigUnit_HierarchySetDynamicsColliderBoxTM : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The name of the box shape to update
	UPROPERTY(meta = (Input))
	FName Name;

	// Position and orientation (scale is ignored)
	UPROPERTY(meta = (Input))
	FTransform TM;
};

//======================================================================================================================
// Sets the extents of a named box shape on a Dynamics collider
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Box Extents", Varying))
struct FRigUnit_HierarchySetDynamicsColliderBoxExtents : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The name of the box shape to update
	UPROPERTY(meta = (Input))
	FName Name;

	// Full extents of the box in each axis
	UPROPERTY(meta = (Input))
	FVector Extents = FVector::OneVector * RigDynamicsDefaultShapeSize;
};

//======================================================================================================================
// Sets the transform of a named capsule shape on a Dynamics collider
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Capsule TM", Varying))
struct FRigUnit_HierarchySetDynamicsColliderCapsuleTM : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The name of the capsule shape to update
	UPROPERTY(meta = (Input))
	FName Name;

	// Position and orientation (scale is ignored), main axis along +Z
	UPROPERTY(meta = (Input))
	FTransform TM;
};

//======================================================================================================================
// Sets the radius of a named capsule shape on a Dynamics collider
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Capsule Radius", Varying))
struct FRigUnit_HierarchySetDynamicsColliderCapsuleRadius : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The name of the capsule shape to update
	UPROPERTY(meta = (Input))
	FName Name;

	// Capsule radius
	UPROPERTY(meta = (Input, ClampMin = "0.0", Units = "Centimeters"))
	float Radius = RigDynamicsDefaultShapeSize;
};

//======================================================================================================================
// Sets the length of a named capsule shape on a Dynamics collider
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Capsule Length", Varying))
struct FRigUnit_HierarchySetDynamicsColliderCapsuleLength : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The name of the capsule shape to update
	UPROPERTY(meta = (Input))
	FName Name;

	// Core length of the capsule (total length is Length + 2 * Radius)
	UPROPERTY(meta = (Input, ClampMin = "0.0", Units = "Centimeters"))
	float Length = RigDynamicsDefaultShapeSize;
};

//======================================================================================================================
// Sets the transform of a named plane shape on a Dynamics collider
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Plane TM", Varying))
struct FRigUnit_HierarchySetDynamicsColliderPlaneTM : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The name of the plane shape to update
	UPROPERTY(meta = (Input))
	FName Name;

	// Position defines a point on the plane, plane faces +Z
	UPROPERTY(meta = (Input))
	FTransform TM;
};

//======================================================================================================================
// Sets the extents of a named plane shape on a Dynamics collider
USTRUCT(meta = (DisplayName = "Set Dynamics Collider Plane Extents", Varying))
struct FRigUnit_HierarchySetDynamicsColliderPlaneExtents : public FRigUnit_DynamicsBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// The Dynamics Collider to be updated
	UPROPERTY(meta = (Input, DisplayName = "Collider Component Key"))
	FRigComponentKey DynamicsColliderComponentKey = FRigComponentKey(
		FRigElementKey(TEXT(""), ERigElementType::Bone), FRigDynamicsColliderComponent::GetDefaultName());

	// The name of the plane shape to update
	UPROPERTY(meta = (Input))
	FName Name;

	// Extents of the plane
	UPROPERTY(meta = (Input, ClampMin = "0.0"))
	FVector2D Extents = FVector2D(RigDynamicsDefaultShapeSize * 10.0f);
};

#undef UE_API
