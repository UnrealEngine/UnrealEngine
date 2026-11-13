// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothComponentAdapter.h"
#include "ChaosClothAsset/ClothSimulationProxy.h"
#include "ChaosDeformableBase/DeformableSKMClothingSimulationFactoryBase.h"
#include "ClothingSimulationInterface.h"
#include "UObject/GCObject.h"
#include "ClothAssetSKMClothingSimulation.generated.h"

class USkinnedMeshComponent;
class UChaosClothAssetInteractor;
class UChaosClothAssetSKMClothingAsset;
class UChaosClothAssetSKMClothingSimulationInteractor;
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

	/** Context for the SKM simulation, only used to temporarily store the simulation timestep, the actual simulation context is managed by the simulation proxy. */
	class FSKMClothingSimulationContext final: public IClothingSimulationContext
	{
	private:
		friend class FSKMClothingSimulation;

		FSKMClothingSimulationContext() : IClothingSimulationContext() {}
		virtual ~FSKMClothingSimulationContext() override = default;

		/** Simulation timestep. */
		float DeltaTime = 0.f;
	};

	/** Skeletal Mesh simulation class that interfaces between the Skeletal Mesh Component and the Cloth Simulation Proxy. */
	class FSKMClothingSimulation final
		: public IClothingSimulationInterface
		, public IClothComponentAdapter
		, public FGCObject
	{
	public:
		FSKMClothingSimulation();
		virtual ~FSKMClothingSimulation() override;

		/** Reset all cloth simulation config properties to the values stored in the original cloth asset. Game thread only. */
		void ResetConfigProperties();

		/** Hard reset the cloth simulation by recreating the proxy. */
		void RecreateClothSimulationProxy();

		/** Return the property facades of the specified asset and model, indexed by LOD. */
		const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& GetModelPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		/**
		 * Return the asset property facades of the specified asset and model, indexed by LOD.
		 * These are read-only facades over the original values stored in the asset, never modified by interactors.
		 */
		const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& GetModelAssetPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		/** Return the revision incremented whenever the property facades are recreated, so interactors only refresh on change. */
		uint32 GetPropertyFacadesRevision() const
		{
			return PropertyFacadesRevision;
		}

		/** Return the property interactor owning the specified asset and model. */
		UE_DEPRECATED(6.0, "Use the component's GetClothingSimulationInteractor(), cast to UChaosClothAssetSKMClothingSimulationInteractor, then GetClothingModelInteractor() with the asset model index instead.")
		UChaosClothAssetInteractor* GetPropertyInteractor(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		/** Return the visualization object for this simulation. */
		const ::Chaos::FClothVisualizationNoGC* GetClothVisualization() const
		{
			return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetClothVisualization() : nullptr;
		}

	private:
		friend UChaosClothAssetSKMClothingSimulationInteractor;  // For the SetNumIterations/SetNumSubsteps methods

		void SetNumIterations(int32 NumIterations);
		void SetMaxNumIterations(int32 MaxNumIterations);
		void SetNumSubsteps(int32 NumSubsteps);

		//~ Begin IClothingSimulationInterface Interface
		virtual void Initialize() override;
		virtual void Shutdown() override;

		virtual IClothingSimulationContext* CreateContext() override
		{
			return new FSKMClothingSimulationContext();
		}
		virtual void FillContextAndPrepareTick(const USkeletalMeshComponent* InComponent, float InDeltaTime, IClothingSimulationContext* InOutContext, bool bIsInitialization, bool bForceTeleportResetOnly) override;
		virtual void DestroyContext(IClothingSimulationContext* Context) override
		{
			delete Context;
		}

		virtual void CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex) override;
		virtual void EndCreateActor() override;
		virtual void DestroyActors() override;

		virtual bool ShouldSimulateLOD(int32 OwnerLODIndex) const override;
		virtual void Simulate_AnyThread(const IClothingSimulationContext* Context) override;
		virtual void ForceClothNextUpdateTeleportAndReset_AnyThread() override;
		virtual void HardResetSimulation(const IClothingSimulationContext* InContext) override;
		virtual void AppendSimulationData(TMap<int32, FClothSimulData>& OutData, const USkeletalMeshComponent* OwnerComponent, const USkinnedMeshComponent* OverrideComponent) const override;

		virtual FBoxSphereBounds GetBounds(const USkeletalMeshComponent* OwnerComponent) const override;

		virtual void AddExternalCollisions(const FClothCollisionData& Data) override;
		virtual void ClearExternalCollisions() override;
		virtual int32 GetNumCloths() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetNumCloths() : 0; }
		virtual int32 GetNumKinematicParticles() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetNumKinematicParticles() : 0; }
		virtual int32 GetNumDynamicParticles() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetNumDynamicParticles() : 0; }
		virtual int32 GetNumIterations() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetNumIterations() : 0; }
		virtual int32 GetNumSubsteps() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetNumSubsteps() : 0; }
		virtual FClothCollisionCounts GetColliderCounts() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetColliderCounts() : FClothCollisionCounts(); }
		virtual float GetSimulationTime() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->GetSimulationTime() : 0.f; }
		virtual bool IsTeleported() const override { return ClothSimulationProxy.IsValid() ? ClothSimulationProxy->IsTeleported() : false; }
		//~ End IClothingSimulationInterface Interface

		//~ Begin IClothComponentAdapter Interface
		virtual const USkinnedMeshComponent& GetOwnerComponent() const override;
		virtual FCollisionSources& GetCollisionSources() const override
		{
			return *CollisionSources;
		}
		virtual TArray<const UChaosClothAssetBase*> GetAssets() const override;
		virtual TSharedPtr<const FChaosClothSimulationModel> GetActiveClothSimulationModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const override;
		virtual int32 GetSimulationGroupId(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
		virtual int32 GetNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const override;
		virtual void GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const override;
		virtual const FReferenceSkeleton* GetReferenceSkeleton() const override;
		virtual EClothingTeleportMode GetTeleportMode() const override;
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
		virtual float GetGeometryScale() const override;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const override;
		virtual void ClearPropertyCollectionsDirtyFlags(int32 LodIndex) const override;
		virtual bool HasAnySimulationMeshData(int32 LodIndex) const override;
		//~ End IClothComponentAdapter Interface

		//~ Begin FGCObject Interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;
		//~ End FGCObject Interface

		const FChaosClothSimulationProperties* GetSolverProperties() const;
		const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& GetSolverPropertyFacades() const;

		void CalculateLODHasAnyRenderClothMappingData();

		USkeletalMeshComponent* OwnerComponent = nullptr;
		TUniquePtr<FCollisionSources> CollisionSources;
		TSharedPtr<FClothSimulationProxy> ClothSimulationProxy;
		
		// One record per bound Clothing Data, indexed by CreateActor's SimDataIndex (the simulation group id).
		// The value holds one properties element per asset model; only the first occurrence of a given (Asset, ModelIndex) pair is initialized (the others resolve to that owner through FindAssetModel).
		using FAssetClothSimulationProperties = TPair<const UChaosClothAssetSKMClothingAsset*, TArray<FChaosClothSimulationProperties>>;
		TArray<FAssetClothSimulationProperties> AssetClothSimulationProperties;

		// Locate the first (SimDataIndex, AssetModelIndex) whose asset model binds the given asset and model, or an invalid location when none does.
		struct FAssetModelLocation
		{
			int32 SimDataIndex = INDEX_NONE;
			int32 AssetModelIndex = INDEX_NONE;
			bool IsValid() const { return SimDataIndex != INDEX_NONE && AssetModelIndex != INDEX_NONE; }
		};
		FAssetModelLocation FindAssetModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		// Incremented whenever the property facades are recreated
		uint32 PropertyFacadesRevision = 1;

		TBitArray<> LODHasAnyRenderClothMappingData;
	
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
