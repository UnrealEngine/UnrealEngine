// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassProcessor.h"
#include "MassNavMeshNavigationProcessors.generated.h"

class UMassSignalSubsystem;

/** Processor for updating move target on a navmesh short path. */
UCLASS()
class MASSNAVMESHNAVIGATION_API UMassNavMeshPathFollowProcessor : public UMassProcessor
{
	GENERATED_BODY()

protected:
	UMassNavMeshPathFollowProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& ) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery_Conditional;

	UPROPERTY(Transient)
	TObjectPtr<UMassSignalSubsystem> SignalSubsystem = nullptr;
};
