// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"
#include "MassCharacterTrajectoryMovementProcessor.generated.h"

struct FMassExecutionContext;

/** Moves the character along the generated trajectory.
 *  Requires FCharacterTrajectoryMovementTag (added by UCharacterTrajectoryMovementTrait). */
UCLASS(MinimalAPI)
class UCharacterTrajectoryToMovementProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	MASSCHARACTERTRAJECTORY_API UCharacterTrajectoryToMovementProcessor();

protected:
	MASSCHARACTERTRAJECTORY_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	MASSCHARACTERTRAJECTORY_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};
