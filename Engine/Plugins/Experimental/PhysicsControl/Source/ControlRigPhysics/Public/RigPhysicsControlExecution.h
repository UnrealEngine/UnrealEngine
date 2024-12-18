// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigPhysicsComponent.h"
#include "RigPhysicsSolver.h"
#include "PhysicsControlData.h"
#include "RigPhysicsExecution.h"

#include "Units/Execution/RigUnit_DynamicHierarchy.h"

#include "RigPhysicsControlExecution.generated.h"

/**
 * Adds a new physics control as a component on the owner element.
 * Note: This node only runs as part of the construction event.
 */
USTRUCT(meta = (Category = "RigPhysics", NodeColor = "1.0 0.6 0.3", DisplayName = "Add Physics Control Component", Keywords = "Construction,Create,New,Joint,Control,Physics", Varying))
struct CONTROLRIGPHYSICS_API FRigUnit_AddPhysicsControl : public FRigUnitMutable
{
	GENERATED_BODY()

	FRigUnit_AddPhysicsControl()
	{
		Owner = FRigElementKey();
		Result = FRigComponentKey();
	}

	RIGVM_METHOD()
	virtual void Execute() override;

	/**
	 * The owner of the newly created component (must be set/valid)
	 */
	UPROPERTY(meta = (Input, BoneName))
	FRigElementKey Owner;

	UPROPERTY(meta = (Output))
	FRigComponentKey Result;

	/*
	 * The solver to relate this new physics element to
	 */
	UPROPERTY(meta = (Input))
	FRigPhysicsSolverID SolverID;

	UPROPERTY(meta = (Input))
	FRigComponentKey ParentBody;

	/** Describes the initial strength etc of the new control */
	UPROPERTY(meta = (Input))
	FPhysicsControlData ControlData;

	/** Describes the initial target for the new control */
	UPROPERTY(meta = (Input))
	FPhysicsControlTarget ControlTarget;

	/** Which set to include the control in (optional). Note that it automatically gets added to the set "All" */
	UPROPERTY(meta = (Input))
	FName Set;

	/** NamePrefix Name of the control component. */
	UPROPERTY(meta = (Input))
	FName Name = TEXT("Physics Control");
};

