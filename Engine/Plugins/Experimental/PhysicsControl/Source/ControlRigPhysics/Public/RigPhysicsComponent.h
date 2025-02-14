// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsData.h"

#include "PhysicsControlData.h"

#include "Rigs/RigPhysics.h"
#include "Rigs/RigHierarchyDefines.h"

#include "RigPhysicsComponent.generated.h"

/**
 * A component that can be added to a joint/element that defines how a physical body can be "attached" to it.
 * The body supports dynamic movement, collision, and a physics joint with this body's parent in the hierarchy.
 */
USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsComponent : public FRigBaseComponent
{
public:

	GENERATED_BODY()
	DECLARE_RIG_COMPONENT_METHODS(FRigPhysicsComponent)

	//==================================================================================================================
	// Initial data
	//==================================================================================================================
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsBodySolverSettings BodySolverSettings;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsDynamics Dynamics;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsCollision Collision;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsJoint Joint;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics)
	FPhysicsControlModifierData BodyData;

	//==================================================================================================================
	// Current data
	//==================================================================================================================

	// The target for when this body is kinematic
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = CurrentPhysics)
	FTransform CurrentKinematicTarget;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = CurrentPhysics)
	ERigPhysicsKinematicTargetSpace CurrentKinematicTargetSpace = ERigPhysicsKinematicTargetSpace::OffsetInBoneSpace;

	// Desired state of the physics body - this will be written to the simulation during UpdatePrePhysics
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = CurrentPhysics)
	FPhysicsControlModifierData CurrentBodyData;

	virtual void Save(FArchive& Ar) override;
	virtual void Load(FArchive& Ar) override;

#if WITH_EDITOR
	virtual const FSlateIcon& GetIconForUI() const override;
#endif

	virtual bool CanBeAddedTo(const FRigElementKey& InElementKey, const URigHierarchy* InHierarchy, FString* OutFailureReason) const override;

	virtual void OnAddedToHierarchy(URigHierarchy* InHierarchy, URigHierarchyController* InController) override;
};

