// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingSimulationInteractor.h"
#include "DeformableSKMClothingSimulationInteractorBase.generated.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class UChaosDeformableAssetInteractorBase;
class UDeformableSKMClothingAssetBase;

namespace UE::Chaos::Deformable
{
	class FSKMDeformableSimulationBase;
}

/**
 * Simulation interactor shared by the deformable asset family when running through a Skeletal Mesh simulation.
 * Creates one aggregate property interactor per Clothing Data, with a stable identity for its lifetime, driving one child interactor per asset model
 * through weak references onto the simulation-owned property facades, refreshed on facade revision change during Sync.
 */
UCLASS(Abstract, Transient, MinimalAPI)
class UDeformableSKMClothingSimulationInteractorBase : public UClothingSimulationInteractor
{
	GENERATED_BODY()

protected:
	/** Create the family property interactor for the given Clothing Data, or return null when the Clothing Data isn't of this family. */
	virtual UChaosDeformableAssetInteractorBase* NewClothingInteractor(const UDeformableSKMClothingAssetBase* ClothingAsset)
	PURE_VIRTUAL(UDeformableSKMClothingSimulationInteractorBase::NewClothingInteractor, return nullptr;);

	/** Create the family property interactor driving a single asset model, as a child of the Clothing Data interactor. */
	virtual UChaosDeformableAssetInteractorBase* NewModelInteractor(UChaosDeformableAssetInteractorBase* ClothingInteractor)
	PURE_VIRTUAL(UDeformableSKMClothingSimulationInteractorBase::NewModelInteractor, return nullptr;);

	/** Return the interactor driving a single asset model of the named Clothing Data, or null when there is none. */
	UE_API UChaosDeformableAssetInteractorBase* GetModelInteractor(const FName ClothingAssetName, int32 AssetModelIndex) const;

	/** Return the number of asset models of the named Clothing Data, the valid range of the asset model index. */
	UE_API int32 GetNumModelInteractors(const FName ClothingAssetName) const;

private:
	DECLARE_DELEGATE_OneParam(FCommand, UE::Chaos::Deformable::FSKMDeformableSimulationBase*)

	//~ Begin UClothingSimulationInteractor Interface
	UE_API virtual void CreateClothingInteractor(const UClothingAssetBase* ClothingAsset, int32 ClothingId) override;
	UE_API virtual void Sync(IClothingSimulationInterface* InSimulation, const IClothingSimulationContext* InContext) override;

	UE_API virtual void PhysicsAssetUpdated() override;
	UE_API virtual void ClothConfigUpdated() override;
	UE_API virtual void SetAnimDriveSpringStiffness(float InStiffness) override;
	UE_API virtual void EnableGravityOverride(const FVector& InVector) override;
	UE_API virtual void DisableGravityOverride() override;

	UE_API virtual void SetNumIterations(int32 NumIterations) override;
	UE_API virtual void SetMaxNumIterations(int32 MaxNumIterations) override;
	UE_API virtual void SetNumSubsteps(int32 NumSubsteps) override;
	//~ End UClothingSimulationInteractor Interface

	TArray<FCommand> Commands;

	/** Simulation facade revision the property interactors last refreshed against; zero forces the next Sync to refresh, e.g. after a new property interactor is created. */
	uint32 LastPropertyFacadesRevision = 0;
};

#undef UE_API
