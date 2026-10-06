// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGComponentBaseExecutionState.h"

class UPCGComponent;

/** Legacy component specialization: implicit inputs, the activation flag and runtime generation. */
class FPCGComponentExecutionState : public FPCGComponentBaseExecutionState
{
public:
	FPCGComponentExecutionState() = default;
	explicit FPCGComponentExecutionState(UPCGComponent* InComponent);

	virtual UPCGData* GetSelfData() const override;
	virtual bool IsActive() const override;
	virtual bool IsManagedByRuntimeGenSystem() const override;
	virtual const UPCGSchedulingPolicyBase* GetRuntimeGenSchedulingPolicy() const override;
	virtual const FPCGRuntimeGenerationRadii& GetGenerationRadii() const override;
	virtual double GetGenerationRadiusFromGrid(uint32 InGrid) const override;
	virtual double GetCleanupRadiusFromGrid(uint32 InGrid) const override;

	UE_DEPRECATED_OVERRIDE(5.8, "Call/Implement Generate instead.")
	virtual FPCGTaskId GenerateLocalGetTaskId(EPCGHiGenGrid Grid = EPCGHiGenGrid::Uninitialized) override;

private:
	UPCGComponent* GetComponent() const;
};
