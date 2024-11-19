// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassProcessor.h"
#include "MassNavMeshNavigationBoundaryProcessor.generated.h"

/** Fills FMassNavigationEdgesFragment using FMassNavMeshShortPathFragment. */
UCLASS()
class MASSNAVMESHNAVIGATION_API UMassNavMeshNavigationBoundaryProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassNavMeshNavigationBoundaryProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};
