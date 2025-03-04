// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PhysicsControlData.h"

#include "Rigs/RigPhysics.h"

#include "RigPhysicsControlComponent.generated.h"

/**
 * A component that can be added to hierarchy elements (joints) to add the data required to control 
 * the simulation of them
 */
USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsControlComponent : public FRigBaseComponent
{
public:

	GENERATED_BODY()
	DECLARE_RIG_COMPONENT_METHODS(FRigPhysicsControlComponent)

	// The body that controls the body being controlled. If this is dynamic, it will be affected
	// too. If unset, then it implies a global control.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Control)
	FRigComponentKey ParentBodyComponentKey;

	// The body being controlled
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Control)
	FRigComponentKey ChildBodyComponentKey;

	/** Describes the initial strength etc of the new control */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Control)
	FPhysicsControlData ControlData;

	// This is the currently active control multiplier. 
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Control)
	FPhysicsControlMultiplier ControlMultiplier;

	/** Describes the initial target for the new control */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Control)
	FPhysicsControlTarget ControlTarget;

	virtual void Save(FArchive& A) override;
	virtual void Load(FArchive& Ar) override;

	virtual bool CanBeAddedTo(
		const FRigElementKey& InElementKey, const URigHierarchy* InHierarchy, FString* OutFailureReason) const override;

	virtual void OnRigHierarchyKeyChanged(const FRigHierarchyKey& InOldKey, const FRigHierarchyKey& InNewKey) override;

	virtual FName GetDefaultComponentName() const override { return GetDefaultName(); }

	static FName GetDefaultName() { return TEXT("PhysicsControl"); }
};

