// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassProcessor.h"
#include "MassMovementProcessors.generated.h"

/**
 * Calculate desired movement based on input forces
 */
UCLASS()
class MASSMOVEMENT_API UMassApplyForceProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassApplyForceProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};


/**
 * Updates entities position based on desired velocity.
 * Only required for agents that have code driven displacement
 * Not applied on Off-LOD entities.
 */
UCLASS()
class MASSMOVEMENT_API UMassApplyMovementProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassApplyMovementProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};
