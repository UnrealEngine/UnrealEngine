// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothAssetInteractor.h"
#include "ClothingSimulationInteractor.h"
#include "ClothAssetSKMClothingSimulationInteractor.generated.h"

namespace UE::Chaos::ClothAsset
{
	class FSKMClothingSimulation;
}
class UChaosClothAssetSKMClothingAsset;

/**
 * One aggregate interactor per Clothing Data, with a stable identity for its lifetime.
 * Drives every bound model through weak references onto the simulation-owned property facades, refreshed on facade revision change during Sync.
 */
UCLASS(Transient, NotBlueprintType, Hidden, HideDropdown, MinimalAPI)
class UChaosClothAssetSKMClothingInteractor final : public UChaosClothAssetInteractor
{
	GENERATED_BODY()

private:
	friend UChaosClothAssetSKMClothingSimulationInteractor;

	void Initialize(const UChaosClothAssetSKMClothingAsset* InClothingAsset, int32 InClothingId);

	UPROPERTY()
	TObjectPtr<const UChaosClothAssetSKMClothingAsset> ClothingAsset;
};

/** Simulation interactor for Cloth Assets running through a Skeletal Mesh simulation. */
UCLASS(Transient, BlueprintType, MinimalAPI)
class UChaosClothAssetSKMClothingSimulationInteractor final : public UClothingSimulationInteractor
{
	GENERATED_BODY()

private:
	DECLARE_DELEGATE_OneParam(FCommand, UE::Chaos::ClothAsset::FSKMClothingSimulation*)

	//~ Begin UClothingSimulationInteractor Interface
	virtual void CreateClothingInteractor(const UClothingAssetBase* ClothingAsset, int32 ClothingId) override;
	virtual void Sync(IClothingSimulationInterface* InSimulation, const IClothingSimulationContext* InContext) override;

	virtual void PhysicsAssetUpdated() override;
	virtual void ClothConfigUpdated() override;
	virtual void SetAnimDriveSpringStiffness(float InStiffness) override;
	virtual void EnableGravityOverride(const FVector& InVector) override;
	virtual void DisableGravityOverride() override;

	virtual void SetNumIterations(int32 NumIterations) override;
	virtual void SetMaxNumIterations(int32 MaxNumIterations) override;
	virtual void SetNumSubsteps(int32 NumSubsteps) override;
	//~ End UClothingSimulationInteractor Interface

	TArray<FCommand> Commands;

	/** Simulation facade revision the child interactors last refreshed against; zero forces the next Sync to refresh, e.g. after a new child is created. */
	uint32 LastPropertyFacadesRevision = 0;
};
