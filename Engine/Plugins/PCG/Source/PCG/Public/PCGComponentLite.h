// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGComponentBase.h"
#include "PCGComponentBaseExecutionState.h"
#include "PCGGraphExecutionStateInterface.h"

#include "PCGComponentLite.generated.h"

/**
 * PCG actor component that generates in editor worlds only. It is the actor-component implementation shared with UPCGComponent without
 * the implicit inputs, generation triggers and runtime generation: the graph receives no implicit input data. The graph owns the partition
 * policy: a graph using hierarchical generation executes on local components hosted by partition actors.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), meta = (DisplayName="PCG (Lite)", BlueprintSpawnableComponent, PrioritizeCategories = "PCG"))
class UPCGComponentLite : public UPCGComponentBase
{
	GENERATED_BODY()

public:
	PCG_API UPCGComponentLite(const FObjectInitializer& InObjectInitializer);

	//~Begin IPCGGraphExecutionSource interface
	PCG_API virtual IPCGGraphExecutionState& GetExecutionState() override;
	PCG_API virtual const IPCGGraphExecutionState& GetExecutionState() const override;
	//~End IPCGGraphExecutionSource interface

	//~Begin UPCGComponentBase interface
	/** Partitioned when the graph uses hierarchical generation, until the graph exposes a partition setting of its own. */
	PCG_API virtual bool IsPartitioned() const override;
	//~End UPCGComponentBase interface

	/** Generation is supported in editor worlds only: not in PIE or game worlds. */
	PCG_API bool IsGenerationSupported() const;

protected:
	//~Begin UPCGComponentBase interface
	PCG_API virtual FPCGTaskId RequestGeneration(const IPCGGraphExecutionState::FGenerateParams& InGenerateParams) override;
	PCG_API virtual void ExecutePreGraph(FPCGContext* InContext) override;
	//~End UPCGComponentBase interface

private:
	FPCGComponentBaseExecutionState ExecutionState;
};
