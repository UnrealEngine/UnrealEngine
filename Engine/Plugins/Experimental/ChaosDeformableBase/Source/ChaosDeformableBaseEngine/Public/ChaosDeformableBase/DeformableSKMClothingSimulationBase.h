// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBase/DeformableComponentAdapterBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ClothingSimulationInterface.h"
#include "Containers/BitArray.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/GCObject.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class UChaosDeformableAssetBase;
class USkeletalMeshComponent;
struct FChaosDeformableSimulationPropertiesBase;
struct FManagedArrayCollection;
class USkinnedMeshComponent;
struct FReferenceSkeleton;
enum class EClothingTeleportMode : uint8;

namespace Chaos::Softs
{
	class FCollectionPropertyConstFacade;
	class FCollectionPropertyFacade;
}

namespace UE::Chaos::Deformable
{
	class FCollisionSources;
	class FDeformableSimulationProxyBase;

	/** Context for the SKM simulation, only used to temporarily store the simulation timestep, the actual simulation context is managed by the simulation proxy. */
	class FSKMDeformableSimulationContext final : public IClothingSimulationContext
	{
	private:
		friend class FSKMDeformableSimulationBase;

		FSKMDeformableSimulationContext() : IClothingSimulationContext() {}
		virtual ~FSKMDeformableSimulationContext() override = default;

		/** Simulation timestep. */
		float DeltaTime = 0.f;
	};

	/**
	 * Skeletal Mesh simulation shared by the deformable asset family, interfacing between the Skeletal Mesh Component and a family simulation proxy.
	 * Derived classes own the per Clothing Data runtime properties and implement their family component adapter through TSKMDeformableSimulation.
	 */
	class FSKMDeformableSimulationBase
		: public IClothingSimulationInterface
		, public FGCObject
	{
	public:
		UE_API virtual ~FSKMDeformableSimulationBase() override;

		/** Reset all simulation config properties to the values stored in the original assets. Game thread only. */
		virtual void ResetConfigProperties() = 0;

		/** Recreate the simulation proxy, e.g. after a physics asset update. */
		void RecreateSimulationProxy();

		/** Return the simulation proxy, null until the simulation is initialized. */
		const TSharedPtr<FDeformableSimulationProxyBase>& GetSimulationProxy() const
		{
			return Proxy;
		}

		/** Return the revision incremented whenever the property facades are recreated, so interactors only refresh on change. */
		uint32 GetPropertyFacadesRevision() const
		{
			return PropertyFacadesRevision;
		}

		/** Return the property facades of the given asset and model, indexed by LOD. */
		UE_API const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& GetModelPropertyFacades(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

		/** Return the read-only facades over the given asset and model's original asset values, indexed by LOD. */
		UE_API const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& GetModelAssetPropertyFacades(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

		/** Return the solver property facades shared by every simulated model, indexed by LOD. */
		virtual const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& GetSolverPropertyFacades() const = 0;

		/** Set a solver property value on every LOD. */
		void SetSolverPropertyValue(const FName PropertyName, int32 Value);

	protected:
		UE_API FSKMDeformableSimulationBase();

		/** Create the family simulation proxy, using this simulation as its component adapter. */
		virtual TSharedRef<FDeformableSimulationProxyBase> CreateSimulationProxy() = 0;

		/** Return the number of simulation groups, one per bound Clothing Data, matching CreateActor's SimDataIndex. */
		int32 GetNumSimulationGroups() const
		{
			return SimulationGroupClothingAssets.Num();
		}

		/** Return the Clothing Data bound to the given simulation group, or null when the group is unused. */
		const UDeformableSKMClothingAssetBase* GetSimulationGroupClothingAsset(int32 SimulationGroupId) const
		{
			return SimulationGroupClothingAssets.IsValidIndex(SimulationGroupId) ? SimulationGroupClothingAssets[SimulationGroupId].Get() : nullptr;
		}

		//~ Begin per asset model properties storage hooks, one properties element per asset model of every bound Clothing Data
		/** Size the given simulation group's properties to the number of asset models of its Clothing Data, adding the missing groups. */
		virtual void ResetModelProperties(int32 SimDataIndex, int32 NumAssetModels) = 0;

		/** Return the given asset model's properties, or null when it has none. */
		virtual FChaosDeformableSimulationPropertiesBase* GetModelProperties(int32 SimDataIndex, int32 AssetModelIndex) = 0;
		const FChaosDeformableSimulationPropertiesBase* GetModelProperties(int32 SimDataIndex, int32 AssetModelIndex) const
		{
			return const_cast<FSKMDeformableSimulationBase*>(this)->GetModelProperties(SimDataIndex, AssetModelIndex);
		}

		/** (Re)initialize the given asset model's properties from its asset's collections. */
		UE_API virtual void InitializeModelProperties(int32 SimDataIndex, int32 AssetModelIndex, const TArray<TSharedRef<const FManagedArrayCollection>>& AssetCollections);
		//~ End per asset model properties storage hooks

		/**
		 * Add a Clothing Data to the simulation groups at its SimDataIndex, and initialize the properties of each asset model it binds.
		 * The same (Asset, ModelIndex) pair can be bound by several asset models or Clothing Data; only its first occurrence owns properties, the others resolve to it through FindAssetModel.
		 */
		UE_API void AddClothingData(USkeletalMeshComponent* InOwnerComponent, const UDeformableSKMClothingAssetBase& ClothingData, int32 SimDataIndex);

		/** Re-initialize every owning asset model's properties from its asset. */
		UE_API void ResetModelConfigProperties();

		/** Return the properties owned by the first occurrence of the given asset and model, or null when it isn't bound. */
		const FChaosDeformableSimulationPropertiesBase* FindModelProperties(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

		/** Return the runtime property collections of the given asset and model, indexed by LOD. */
		UE_API const TArray<TSharedPtr<const FManagedArrayCollection>>& GetModelPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

		/** Clear every asset model's properties dirty flags at the given LOD. */
		UE_API void ClearModelPropertiesDirtyFlags(int32 LodIndex) const;

		/** Location of an asset model in the bound Clothing Data: the simulation group (SimDataIndex) and the index into its AssetModels. */
		struct FAssetModelLocation
		{
			int32 SimDataIndex = INDEX_NONE;
			int32 AssetModelIndex = INDEX_NONE;
			bool IsValid() const { return SimDataIndex != INDEX_NONE && AssetModelIndex != INDEX_NONE; }
		};

		/** Locate the first (SimDataIndex, AssetModelIndex) whose asset model binds the given asset and model, or an invalid location when none does. */
		UE_API FAssetModelLocation FindAssetModel(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

		/** Return the next simulation group whose Clothing Data binds the identical ordered asset model composition, or INDEX_NONE when there is none. */
		UE_API int32 FindNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const;

		/** Return every asset bound by the Clothing Data, once each. */
		template<typename AssetType>
		TArray<const AssetType*> GatherClothingDataAssets() const
		{
			TArray<const AssetType*> Assets;
			Assets.Reserve(GetNumSimulationGroups());  // At least one asset per Clothing Data
			for (int32 SimDataIndex = 0; SimDataIndex < GetNumSimulationGroups(); ++SimDataIndex)
			{
				if (const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(SimDataIndex))
				{
					for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingData->GetNumAssetModels(); ++AssetModelIndex)
					{
						if (const AssetType* const Asset = Cast<const AssetType>(ClothingData->GetAssetModelAsset(AssetModelIndex)))
						{
							Assets.AddUnique(Asset);
						}
					}
				}
			}
			return Assets;
		}

		/** Append one simulation group per bound Clothing Data, keyed by its SimDataIndex, even when it shares its asset models with another group. */
		template<typename AssetType>
		void GatherClothingDataSimulationGroups(TArray<TSimulationGroupDescriptor<AssetType>>& OutSimulationGroups) const
		{
			for (int32 SimDataIndex = 0; SimDataIndex < GetNumSimulationGroups(); ++SimDataIndex)
			{
				const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(SimDataIndex);
				if (!ClothingData)
				{
					continue;
				}
				TSimulationGroupDescriptor<AssetType>& Descriptor = OutSimulationGroups.AddDefaulted_GetRef();
				Descriptor.SimulationGroupId = SimDataIndex;
				Descriptor.AssetModels.Reserve(ClothingData->GetNumAssetModels());
				for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingData->GetNumAssetModels(); ++AssetModelIndex)
				{
					Descriptor.AssetModels.Emplace(Cast<const AssetType>(ClothingData->GetAssetModelAsset(AssetModelIndex)), ClothingData->GetSimulationModelIndex(AssetModelIndex));
				}
			}
		}

		/** Prepare the proxy for the next simulation step, called from FillContextAndPrepareTick. */
		UE_API virtual void PrepareTick_GameThread(float DeltaTime);

		/** Track the owner component, set on the first CreateActor call. */
		void SetOwnerComponent(USkeletalMeshComponent* InOwnerComponent);

		//~ Begin IClothingSimulationInterface Interface
		UE_API virtual void Initialize() override;
		UE_API virtual void Shutdown() override;
		UE_API virtual IClothingSimulationContext* CreateContext() override;
		UE_API virtual void FillContextAndPrepareTick(const USkeletalMeshComponent* InComponent, float InDeltaTime, IClothingSimulationContext* InOutContext, bool bIsInitialization, bool bForceTeleportResetOnly) override;
		UE_API virtual void DestroyContext(IClothingSimulationContext* Context) override;
		UE_API virtual void EndCreateActor() override;
		UE_API virtual void DestroyActors() override;
		UE_API virtual bool ShouldSimulateLOD(int32 OwnerLODIndex) const override;
		UE_API virtual void Simulate_AnyThread(const IClothingSimulationContext* Context) override;
		UE_API virtual void ForceClothNextUpdateTeleportAndReset_AnyThread() override;
		UE_API virtual void HardResetSimulation(const IClothingSimulationContext* InContext) override;
		UE_API virtual void AppendSimulationData(TMap<int32, FClothSimulData>& OutData, const USkeletalMeshComponent* OwnerComponent, const USkinnedMeshComponent* OverrideComponent) const override;
		UE_API virtual FBoxSphereBounds GetBounds(const USkeletalMeshComponent* OwnerComponent) const override;
		UE_API virtual void AddExternalCollisions(const FClothCollisionData& Data) override;
		UE_API virtual void ClearExternalCollisions() override;
		UE_API virtual int32 GetNumKinematicParticles() const override;
		UE_API virtual int32 GetNumDynamicParticles() const override;
		UE_API virtual int32 GetNumIterations() const override;
		UE_API virtual int32 GetNumSubsteps() const override;
		UE_API virtual FClothCollisionCounts GetColliderCounts() const override;
		UE_API virtual float GetSimulationTime() const override;
		UE_API virtual bool IsTeleported() const override;
		//~ End IClothingSimulationInterface Interface

		//~ Begin FGCObject Interface
		UE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		//~ End FGCObject Interface

		// Host queries shared by the family component adapters, see TSKMDeformableSimulation
		UE_API const USkinnedMeshComponent& GetOwnerComponent() const;
		UE_API FCollisionSources& GetCollisionSources() const;
		UE_API const FReferenceSkeleton* GetReferenceSkeleton() const;
		UE_API EClothingTeleportMode GetTeleportMode() const;
		UE_API bool IsSimulationEnabled() const;
		UE_API bool IsSimulationSuspended() const;
		UE_API float GetGeometryScale() const;
		UE_API bool HasAnySimulationMeshData(int32 LodIndex) const;

		USkeletalMeshComponent* OwnerComponent = nullptr;
		TUniquePtr<FCollisionSources> CollisionSources;
		TSharedPtr<FDeformableSimulationProxyBase> Proxy;

		/** Incremented by the derived classes whenever the property facades are recreated. */
		uint32 PropertyFacadesRevision = 1;

	private:
		void CalculateLODHasAnyRenderClothMappingData();

		TBitArray<> LODHasAnyRenderClothMappingData;

		// One entry per bound Clothing Data, indexed by CreateActor's SimDataIndex (the simulation group id); some entries might be null
		TArray<TObjectPtr<const UDeformableSKMClothingAssetBase>> SimulationGroupClothingAssets;
	};

	/** SKM simulation implementing the host queries of its family component adapter once, by forwarding them to the shared base. */
	template<typename AdapterType>
	class TSKMDeformableSimulation
		: public FSKMDeformableSimulationBase
		, public AdapterType
	{
	protected:
		//~ Begin component adapter Interface
		virtual const USkinnedMeshComponent& GetOwnerComponent() const override
		{
			return FSKMDeformableSimulationBase::GetOwnerComponent();
		}
		virtual FCollisionSources& GetCollisionSources() const override
		{
			return FSKMDeformableSimulationBase::GetCollisionSources();
		}
		virtual const FReferenceSkeleton* GetReferenceSkeleton() const override
		{
			return FSKMDeformableSimulationBase::GetReferenceSkeleton();
		}
		virtual EClothingTeleportMode GetTeleportMode() const override
		{
			return FSKMDeformableSimulationBase::GetTeleportMode();
		}
		virtual bool IsSimulationEnabled() const override
		{
			return FSKMDeformableSimulationBase::IsSimulationEnabled();
		}
		virtual bool IsSimulationSuspended() const override
		{
			return FSKMDeformableSimulationBase::IsSimulationSuspended();
		}
		virtual float GetGeometryScale() const override
		{
			return FSKMDeformableSimulationBase::GetGeometryScale();
		}
		virtual bool HasAnySimulationMeshData(int32 LodIndex) const override
		{
			return FSKMDeformableSimulationBase::HasAnySimulationMeshData(LodIndex);
		}
		//~ End component adapter Interface
	};
}  // namespace UE::Chaos::Deformable

#undef UE_API
