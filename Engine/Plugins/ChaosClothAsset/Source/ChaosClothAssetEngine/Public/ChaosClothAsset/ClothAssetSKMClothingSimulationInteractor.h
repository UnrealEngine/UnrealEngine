// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ClothingSimulationInteractor.h"
#include "ClothAssetSKMClothingSimulationInteractor.generated.h"

namespace UE::Chaos::ClothAsset
{
	class FSKMClothingSimulation;
}
class UChaosClothAssetInteractor;

/** Simulation interactor for Cloth Assets running through a Skeletal Mesh simulation. */
UCLASS(Transient, BlueprintType, MinimalAPI)
class UChaosClothAssetSKMClothingSimulationInteractor final : public UClothingSimulationInteractor
{
	GENERATED_BODY()

public:
	/** Return the interactor driving a single asset model of the named Clothing Data, or null when there is none. */
	UFUNCTION(BlueprintCallable, Category = ClothingSimulation)
	CHAOSCLOTHASSETENGINE_API UChaosClothAssetInteractor* GetClothingModelInteractor(const FName ClothingAssetName, int32 AssetModelIndex) const;

	/** Return the number of asset models of the named Clothing Data, the valid range of the asset model index. */
	UFUNCTION(BlueprintCallable, Category = ClothingSimulation)
	CHAOSCLOTHASSETENGINE_API int32 GetNumClothingModels(const FName ClothingAssetName) const;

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
