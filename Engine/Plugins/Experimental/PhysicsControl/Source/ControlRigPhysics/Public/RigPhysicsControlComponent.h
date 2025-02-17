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

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Control)
	FRigComponentKey ParentBodyComponentKey;

	/** Describes the initial strength etc of the new control */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Control)
	FPhysicsControlData ControlData;

	/** Describes the initial target for the new control */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Control)
	FPhysicsControlTarget ControlTarget;

	virtual void Save(FArchive& A) override;
	virtual void Load(FArchive& Ar) override;

	virtual bool CanBeAddedTo(
		const FRigElementKey& InElementKey, const URigHierarchy* InHierarchy, FString* OutFailureReason) const override;
};

