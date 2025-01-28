// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SpatialReadinessInterface.h"
#include "PhysicsSpatialReadinessSimCallback.h"
#include "PhysicsSpatialReadinessSubsystem.generated.h"

UCLASS()
class UPhysicsSpatialReadinessSubsystem : public UWorldSubsystem, public ISpatialReadiness
{
	GENERATED_BODY()

protected:

	// Begin: UWorldSubsystem
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// End: UWorldSubsystem

	// Begin: ISpatialReadiness
	virtual FUnreadyVolumeHandle AddUnreadyVolume(const FBox& AABB, const FString& Description) override;
	virtual void RemoveUnreadyVolume(FUnreadyVolumeHandle Handle) override;
	// End: ISpatialReadiness

private:
	bool CreateSimCallback();
	bool DestroySimCallback();

	FPhysicsSpatialReadinessSimCallback* SimCallback = nullptr;

	TSparseArray<FSingleParticlePhysicsProxy*> UnreadyVolumes;
};
