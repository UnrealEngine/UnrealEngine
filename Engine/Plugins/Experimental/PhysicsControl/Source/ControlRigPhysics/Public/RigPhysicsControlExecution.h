// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsControlComponent.h"
#include "PhysicsControlData.h"

#include "Units/Execution/RigUnit_DynamicHierarchy.h"

#include "RigPhysicsControlExecution.generated.h"

/**
 * Base struct for all other mutable physics control nodes
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "0.8 0.8 0.3", Keywords = "Physics, Control"))
struct CONTROLRIGPHYSICS_API FRigUnit_PhysicsControlBaseMutable : public FRigUnitMutable
{
	GENERATED_BODY()
};

/**
 * Adds a new physics control as a component on the owner element.
 * Note: This node only runs as part of the construction event.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Add Physics Control Component", Keywords = "Construction,Create,New,Joint,Control,Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_AddPhysicsControl : public FRigUnit_PhysicsControlBaseMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	/**
	 * The owner of the newly created component (must be set/valid)
	 */
	UPROPERTY(meta = (Input, BoneName))
	FRigElementKey Owner;

	UPROPERTY(meta = (Output))
	FRigComponentKey ControlComponentKey;

	// The optional body that "does" the controlling - though if it is dynamic then it can move too
	UPROPERTY(meta = (Input))
	FRigComponentKey ParentBodyComponentKey;

	// The body that is controlled
	UPROPERTY(meta = (Input))
	FRigComponentKey ChildBodyComponentKey;

	/** Describes the initial strength etc of the new control */
	UPROPERTY(meta = (Input))
	FPhysicsControlData ControlData;

	/** Fine control over the control strengths etc */
	UPROPERTY(meta = (Input))
	FPhysicsControlMultiplier ControlMultiplier;

	/** Describes the initial target for the new control */
	UPROPERTY(meta = (Input))
	FPhysicsControlTarget ControlTarget;

	/** Which set to include the control in (optional). Note that it automatically gets added to the set "All" */
	//UPROPERTY(meta = (Input))
	//FName Set;

	/** NamePrefix Name of the control component. */
	UPROPERTY(meta = (Input))
	FName Name = TEXT("Physics Control");
};

// Sets the control data for a physics control
USTRUCT(meta = (DisplayName = "Set Physics Control Data", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetControlData : public FRigUnit_PhysicsControlBaseMutable
{
	GENERATED_BODY()

	FRigUnit_HierarchySetControlData()
	{
		PhysicsControlComponentKey.ElementKey.Type = ERigElementType::Bone;
		PhysicsControlComponentKey.Name = FRigPhysicsControlComponent::GetDefaultName();
	}

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsControlComponentKey;

	UPROPERTY(meta = (Input))
	FPhysicsControlData ControlData;
};

// Sets the target for a physics control
USTRUCT(meta = (DisplayName = "Set Physics Control Target", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetControlTarget : public FRigUnit_PhysicsControlBaseMutable
{
	GENERATED_BODY()

	FRigUnit_HierarchySetControlTarget()
	{
		PhysicsControlComponentKey.ElementKey.Type = ERigElementType::Bone;
		PhysicsControlComponentKey.Name = FRigPhysicsControlComponent::GetDefaultName();
	}

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsControlComponentKey;

	UPROPERTY(meta = (Input))
	FPhysicsControlTarget ControlTarget;
};

// Sets the multipliers for a physics control
USTRUCT(meta = (DisplayName = "Set Physics Control Multiplier", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_HierarchySetControlMultiplier : public FRigUnit_PhysicsControlBaseMutable
{
	GENERATED_BODY()

	FRigUnit_HierarchySetControlMultiplier()
	{
		PhysicsControlComponentKey.ElementKey.Type = ERigElementType::Bone;
		PhysicsControlComponentKey.Name = FRigPhysicsControlComponent::GetDefaultName();
	}

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input))
	FRigComponentKey PhysicsControlComponentKey;

	UPROPERTY(meta = (Input))
	FPhysicsControlMultiplier ControlMultiplier;
};
