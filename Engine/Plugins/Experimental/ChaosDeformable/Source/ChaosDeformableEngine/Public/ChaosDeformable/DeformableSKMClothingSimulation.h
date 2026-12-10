// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformable/DeformableComponentAdapter.h"
#include "ChaosDeformableBase/DeformableSimulationPropertiesBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingSimulationBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingSimulationFactoryBase.h"
#include "DeformableSKMClothingSimulation.generated.h"

class USkinnedMeshComponent;
class UDeformableSKMClothingAsset;

namespace UE::Chaos::Deformable
{
	class FDeformableSimulationProxy;

	/** Skeletal Mesh simulation class that interfaces between the Skeletal Mesh Component and the Deformable Simulation Proxy. */
	class FSKMDeformableSimulation final : public TSKMDeformableSimulation<IDeformableComponentAdapter>
	{
	public:
		FSKMDeformableSimulation();
		virtual ~FSKMDeformableSimulation() override;

		/** Reset all deformable simulation config properties to the values stored in the original deformable asset. Game thread only. */
		virtual void ResetConfigProperties() override;

		//~ Begin FSKMDeformableSimulationBase Interface
		virtual const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& GetSolverPropertyFacades() const override
		{
			return SolverProperties.CollectionPropertyFacades;
		}
		//~ End FSKMDeformableSimulationBase Interface

	private:
		FDeformableSimulationProxy& GetDeformableSimulationProxy() const;

		//~ Begin FSKMDeformableSimulationBase Interface
		virtual TSharedRef<FDeformableSimulationProxyBase> CreateSimulationProxy() override;
		virtual void ResetModelProperties(int32 SimDataIndex, int32 NumAssetModels) override;
		virtual FChaosDeformableSimulationPropertiesBase* GetModelProperties(int32 SimDataIndex, int32 AssetModelIndex) override;
		//~ End FSKMDeformableSimulationBase Interface

		//~ Begin IClothingSimulationInterface Interface
		virtual void CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex) override;
		virtual void EndCreateActor() override;
		virtual void DestroyActors() override;
		virtual int32 GetNumCloths() const override;
		//~ End IClothingSimulationInterface Interface

		//~ Begin IDeformableComponentAdapter Interface
		// Roster of every bound deformable asset; they all share the bridge's single proxy and solver
		virtual TArray<const UDeformableAsset*> GetAssets() const override;
		// Asset-keyed lookup over the roster, preferring the wrapper's transient (bone-remapped) model
		virtual TSharedPtr<const FChaosDeformableSimulationModelBase> GetActiveDeformableSimulationModel(const UDeformableAsset* Asset, int32 ModelIndex) const override;
		virtual int32 GetSimulationGroupId(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
		virtual int32 GetNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const override;
		virtual void GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const override;
		virtual bool NeedsResetRestLengths() const override
		{
			return false;
		}
		virtual const FString& GetRestLengthsMorphTargetName() const override;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const override;
		virtual void ClearPropertyCollectionsDirtyFlags(int32 LodIndex) const override;
		virtual TArray<TPair<FName, float>> GetAnimationCurveValues() const override;
		//~ End IDeformableComponentAdapter Interface

		//~ Begin FGCObject Interface
		virtual FString GetReferencerName() const override;
		//~ End FGCObject Interface

		/** Solver settings come from the first asset with a simulated model, shared by every asset on the roster. */
		FChaosDeformableSimulationPropertiesBase SolverProperties;

		// One properties element per asset model of every bound Clothing Data, indexed by SimDataIndex then AssetModelIndex (see FSKMDeformableSimulationBase::AddClothingData).
		// Collections and facades only, the Clothing Data interactors are the aggregate ones created by the simulation interactor.
		TArray<TArray<FChaosDeformableSimulationPropertiesBase>> ModelProperties;
	};
}  // namespace UE::Chaos::Deformable

UCLASS(MinimalAPI)
class UDeformableSKMClothingSimulationFactory final : public UDeformableSKMClothingSimulationFactoryBase
{
	GENERATED_BODY()

public:
	UDeformableSKMClothingSimulationFactory();
	virtual ~UDeformableSKMClothingSimulationFactory() override;

private:
	//~ Begin UClothingSimulationFactory Interface
	virtual IClothingSimulationInterface* CreateSimulation() const override
	{
		return static_cast<IClothingSimulationInterface*>(new UE::Chaos::Deformable::FSKMDeformableSimulation());
	}

	virtual bool SupportsAsset(const UClothingAssetBase* Asset) const override;

	virtual bool SupportsRuntimeInteraction() const override
	{
		return true;
	}

	virtual UClothingSimulationInteractor* CreateInteractor() override;
	//~ End UClothingSimulationFactory Interface
};
