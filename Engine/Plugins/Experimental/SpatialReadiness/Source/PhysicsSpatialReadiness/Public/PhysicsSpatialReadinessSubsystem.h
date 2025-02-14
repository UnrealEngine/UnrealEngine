// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SpatialReadinessAPI.h"
#include "PhysicsSpatialReadinessSimCallback.h"
#include "PhysicsSpatialReadinessSubsystem.generated.h"

UCLASS()
class UPhysicsSpatialReadinessSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

	/* begin: UWorldSubsystem */
protected:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	/* end: UWorldSubsystem */

public:
	FSpatialReadinessHandle AddReadinessVolume(const FBox& Bounds, const FString& Description);

private:
	bool CreateSimCallback();
	bool DestroySimCallback();
	FPhysScene_Chaos* GetScene();
	Chaos::FPhysicsSolver* GetSolver();

	FPhysicsSpatialReadinessSimCallback* SimCallback = nullptr;
};
