// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SpatialReadinessAPI.h"
#include "SpatialReadinessSimCallback.h"
#include "SpatialReadinessSubsystem.generated.h"

UCLASS()
class USpatialReadinessSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
	using This = USpatialReadinessSubsystem;

public:
	USpatialReadinessSubsystem();
	USpatialReadinessSubsystem(FVTableHelper& Helper);

	/* begin: UWorldSubsystem */
protected:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	/* end: UWorldSubsystem */

public:
	FSpatialReadinessVolume AddReadinessVolume(const FBox& Bounds, const FString& Description);

private:

	// The spatial readiness API object which manages giving out volume "handles"
	FSpatialReadinessAPI SpatialReadiness;

	// The functions to bind to the spatial readiness API.
	int32 AddUnreadyVolume(const FBox& Bounds, const FString& Description);
	void RemoveUnreadyVolume(int32 UnreadyVolumeIndex);

	// Create and destroy the physics sim callback
	bool CreateSimCallback();
	bool DestroySimCallback();

	// Getters
	FPhysScene_Chaos* GetScene();
	Chaos::FPhysicsSolver* GetSolver();

	FSpatialReadinessSimCallback* SimCallback = nullptr;
};
