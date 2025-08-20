// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothComponentAdapter.h"
#include "ClothingSimulation.h"
#include "ClothingSimulationFactory.h"
#include "UObject/GCObject.h"
#include "ClothAssetSKMClothingSimulation.generated.h"

class USkinnedMeshComponent;
class UChaosClothAssetSKMClothingAsset;
struct FChaosClothSimulationProperties;

namespace UE::Chaos::ClothAsset
{
	using FSKMClothingSimulationContext = FClothingSimulationContextCommon;
	class FClothSimulationProxy;

	class FSKMClothingSimulation final
		: public FClothingSimulationCommon
		, public IClothComponentAdapter
		, public FGCObject
	{
	public:
		FSKMClothingSimulation();
		virtual ~FSKMClothingSimulation() override;

	private:
		//~ Begin IClothingSimulation Interface
		virtual void Initialize() override;
		virtual void Shutdown() override;

		virtual IClothingSimulationContext* CreateContext() override
		{
			return new FSKMClothingSimulationContext();
		}
		virtual void DestroyContext(IClothingSimulationContext* Context) override
		{
			delete Context;
		}

		virtual void CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex) override;
		virtual void EndCreateActor() override;
		virtual void DestroyActors() override;

		virtual bool ShouldSimulate() const override;
		virtual void Simulate(const IClothingSimulationContext* Context) override;
		virtual void GetSimulationData(TMap<int32, FClothSimulData>& OutData, const USkeletalMeshComponent* OwnerComponent, const USkinnedMeshComponent* OverrideComponent) const override;

		virtual FBoxSphereBounds GetBounds(const USkeletalMeshComponent* OwnerComponent) const override;

		virtual void AddExternalCollisions(const FClothCollisionData& Data) override;
		virtual void ClearExternalCollisions() override;
		virtual void GetCollisions(FClothCollisionData& OutCollisions, bool bIncludeExternal = true) const override;
		//~ End IClothingSimulation Interface

		//~ Begin IClothComponentAdapter Interface
		virtual const USkinnedMeshComponent& GetOwnerComponent() const override;
		virtual FCollisionSources& GetCollisionSources() const override
		{
			return *CollisionSources;
		}
		virtual TArray<const UChaosClothAssetBase*> GetAssets() const override;
		virtual int32 GetSimulationGroupId(const UChaosClothAssetBase* Asset, int32 ModelIndex) const override;

		virtual const FReferenceSkeleton* GetReferenceSkeleton() const override;
		virtual EClothingTeleportMode GetClothTeleportMode() const override;
		virtual bool IsSimulationEnabled() const override;
		virtual bool IsSimulationSuspended() const override;

		virtual bool NeedsResetRestLengths() const override  // TODO: Make this a property interactor function
		{
			return bNeedsResetRestLengths;
		}
		virtual const FString& GetRestLengthsMorphTargetName() const override  // TODO: Make this a property interactor function
		{
			return RestLengthsMorphTargetName;
		}
		virtual float GetClothGeometryScale() const override;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosClothAssetBase* Asset, int32 ModelIndex) const override;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const override;
		//~ End IClothComponentAdapter Interface

		//~ Begin FGCObject Interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;
		//~ End FGCObject Interface

		USkeletalMeshComponent* OwnerComponent = nullptr;
		TUniquePtr<FCollisionSources> CollisionSources;
		TSharedPtr<FClothSimulationProxy> ClothSimulationProxy;
		
		using FAssetClothSimulationProperties = TPair<const UChaosClothAssetSKMClothingAsset*, FChaosClothSimulationProperties>;
		TArray<FAssetClothSimulationProperties> AssetClothSimulationProperties;  // Asset properties, matches CreateActor's SimDataIndex, some assets may appear multiple times, some entries might have a null asset
	
		bool bNeedsResetRestLengths = false;
		FString RestLengthsMorphTargetName;
	};
}  // namespace UE::Chaos::ClothAsset

UCLASS(MinimalAPI)
class UChaosClothAssetSKMClothingSimulationFactory final : public UClothingSimulationFactory
{
	GENERATED_BODY()

public:
	UChaosClothAssetSKMClothingSimulationFactory();
	virtual ~UChaosClothAssetSKMClothingSimulationFactory() override;

private:
	//~ Begin UClothingSimulationFactory Interface
	virtual IClothingSimulation* CreateSimulation() override
	{
		return static_cast<IClothingSimulation*>(new UE::Chaos::ClothAsset::FSKMClothingSimulation());
	}

	virtual void DestroySimulation(IClothingSimulation* Simulation) override
	{
		delete Simulation;
	}

	virtual bool SupportsAsset(const UClothingAssetBase* Asset) const override;

	virtual bool SupportsRuntimeInteraction() const override
	{
		return false;
	}

	virtual UClothingSimulationInteractor* CreateInteractor() override
	{
		return nullptr;  // NewObject<UChaosClothAssetSimulationInteractor>(GetTransientPackage());
	}

	virtual TArrayView<const TSubclassOf<UClothConfigBase>> GetClothConfigClasses() const override
	{
		return TArrayView<const TSubclassOf<UClothConfigBase>>();
	}

	const UEnum* GetWeightMapTargetEnum() const override
	{
		return nullptr;
	}
	//~ End UClothingSimulationFactory Interface
};
