// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosClothAsset/ClothComponentAdapter.h"
#include "ChaosClothAsset/ClothSimulationProxy.h"
#include "ChaosDeformableBase/DeformableSKMClothingSimulationBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingSimulationFactoryBase.h"
#include "ClothAssetSKMClothingSimulation.generated.h"

class USkinnedMeshComponent;
class UChaosClothAssetInteractor;
class UChaosClothAssetSKMClothingAsset;
struct FChaosClothSimulationProperties;

namespace Chaos
{
	class FClothVisualizationNoGC;
	namespace Softs
	{
		class FCollectionPropertyConstFacade;
		class FCollectionPropertyFacade;
	}
}

namespace UE::Chaos::ClothAsset
{
	/** Skeletal Mesh simulation class that interfaces between the Skeletal Mesh Component and the Cloth Simulation Proxy. */
	class FSKMClothingSimulation final : public UE::Chaos::Deformable::TSKMDeformableSimulation<IClothComponentAdapter>
	{
	public:
		FSKMClothingSimulation();
		virtual ~FSKMClothingSimulation() override;

		/** Reset all cloth simulation config properties to the values stored in the original cloth asset. Game thread only. */
		virtual void ResetConfigProperties() override;

		/** Return the property facades of the specified asset and model, indexed by LOD. */
		const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& GetModelPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		/**
		 * Return the asset property facades of the specified asset and model, indexed by LOD.
		 * These are read-only facades over the original values stored in the asset, never modified by interactors.
		 */
		const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& GetModelAssetPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		//~ Begin FSKMDeformableSimulationBase Interface
		virtual const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& GetSolverPropertyFacades() const override;
		//~ End FSKMDeformableSimulationBase Interface

		/** Return the property interactor owning the specified asset and model. */
		UE_DEPRECATED(6.0, "Use the component's GetClothingSimulationInteractor(), cast to UChaosClothAssetSKMClothingSimulationInteractor, then GetClothingModelInteractor() with the asset model index instead.")
		UChaosClothAssetInteractor* GetPropertyInteractor(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		/** Return the visualization object for this simulation. */
		const ::Chaos::FClothVisualizationNoGC* GetClothVisualization() const
		{
			return Proxy.IsValid() ? GetClothSimulationProxy().GetClothVisualization() : nullptr;
		}

	private:
		FClothSimulationProxy& GetClothSimulationProxy() const
		{
			return static_cast<FClothSimulationProxy&>(*Proxy);
		}

		//~ Begin FSKMDeformableSimulationBase Interface
		virtual TSharedRef<UE::Chaos::Deformable::FDeformableSimulationProxyBase> CreateSimulationProxy() override;
		virtual void ResetModelProperties(int32 SimDataIndex, int32 NumAssetModels) override;
		virtual FChaosDeformableSimulationPropertiesBase* GetModelProperties(int32 SimDataIndex, int32 AssetModelIndex) override;
		virtual void InitializeModelProperties(int32 SimDataIndex, int32 AssetModelIndex, const TArray<TSharedRef<const FManagedArrayCollection>>& AssetCollections) override;
		virtual void PrepareTick_GameThread(float DeltaTime) override;
		//~ End FSKMDeformableSimulationBase Interface

		//~ Begin IClothingSimulationInterface Interface
		virtual void CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex) override;
		virtual void DestroyActors() override;
		virtual int32 GetNumCloths() const override
		{
			return Proxy.IsValid() ? GetClothSimulationProxy().GetNumCloths() : 0;
		}
		//~ End IClothingSimulationInterface Interface

		//~ Begin IClothComponentAdapter Interface
		virtual TArray<const UChaosClothAssetBase*> GetAssets() const override;
		virtual TSharedPtr<const FChaosClothSimulationModel> GetActiveClothSimulationModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const override;
		virtual int32 GetSimulationGroupId(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
		virtual int32 GetNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const override;
		virtual void GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const override;
		virtual bool NeedsResetRestLengths() const override  // TODO: Make this a property interactor function
		{
			return bNeedsResetRestLengths;
		}
		virtual const FString& GetRestLengthsMorphTargetName() const override  // TODO: Make this a property interactor function
		{
			return RestLengthsMorphTargetName;
		}
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const override;
		virtual void ClearPropertyCollectionsDirtyFlags(int32 LodIndex) const override;
		//~ End IClothComponentAdapter Interface

		//~ Begin FGCObject Interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;
		//~ End FGCObject Interface

		const FChaosClothSimulationProperties* GetSolverProperties() const;

		// One properties element per asset model of every bound Clothing Data, indexed by SimDataIndex then AssetModelIndex (see FSKMDeformableSimulationBase::AddClothingData)
		TArray<TArray<FChaosClothSimulationProperties>> ModelProperties;

		bool bNeedsResetRestLengths = false;
		FString RestLengthsMorphTargetName;
	};
}  // namespace UE::Chaos::ClothAsset

UCLASS(MinimalAPI)
class UChaosClothAssetSKMClothingSimulationFactory final : public UDeformableSKMClothingSimulationFactoryBase
{
	GENERATED_BODY()

public:
	UChaosClothAssetSKMClothingSimulationFactory();
	virtual ~UChaosClothAssetSKMClothingSimulationFactory() override;

private:
	//~ Begin UClothingSimulationFactory Interface
	virtual IClothingSimulationInterface* CreateSimulation() const override
	{
		return static_cast<IClothingSimulationInterface*>(new UE::Chaos::ClothAsset::FSKMClothingSimulation());
	}

	virtual bool SupportsAsset(const UClothingAssetBase* Asset) const override;

	virtual bool SupportsRuntimeInteraction() const override
	{
		return true;
	}

	virtual UClothingSimulationInteractor* CreateInteractor() override;
	//~ End UClothingSimulationFactory Interface
};
