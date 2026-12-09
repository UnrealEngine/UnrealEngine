// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosClothAsset/ClothComponentAdapter.h"
#include "ChaosDeformableBase/DeformableComponentBase.h"
#include "ChaosDeformableBase/DeformableSimulationPropertiesBase.h"
#include "Containers/Array.h"
#include "Dataflow/Interfaces/DataflowInterfaceGeometryCachable.h"
#include "ClothComponent.generated.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

namespace UE_DEPRECATED(5.5, "Use UE::Dataflow instead.") Dataflow {}

using FChaosClothComponentEndTickFunction UE_DEPRECATED(6.0, "Use FChaosDeformableComponentEndTickFunction instead.") = FChaosDeformableComponentEndTickFunction;

class UChaosClothAssetBase;
class UChaosClothAsset;
class UChaosClothAssetInteractor;
struct FManagedArrayCollection;

namespace Chaos::Softs
{
	class FCollectionPropertyFacade;
}

namespace UE::Chaos::ClothAsset
{
	class FClothSimulationProxy;
	class FClothComponentCacheAdapter;
}

/**
 * Private structure that contains all simulation properties runtime elements.
 * These get created per cloth asset/outfit piece when the component is registered.
 */
USTRUCT()
struct FChaosClothSimulationProperties final : public FChaosDeformableSimulationPropertiesBase
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UChaosClothAssetInteractor> ClothOutfitInteractor;

	FChaosClothSimulationProperties() = default;
	explicit FChaosClothSimulationProperties(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections)
	{
		Initialize(AssetPropertyCollections);
	}
	void Initialize(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections);

	/** Update the existing property values from the asset collections, and point the interactor at the new asset facades. */
	void UpdateProperties(const TArray<TSharedRef<const FManagedArrayCollection>>& AssetPropertyCollections);
};

/**
 * Cloth simulation component.
 */
UCLASS(MinimalAPI,
	ClassGroup = Physics,
	Meta = (BlueprintSpawnableComponent, ToolTip = "Chaos Cloth Component"),
	DisplayName = "Chaos Cloth Component",
	HideCategories = (Object, "Mesh|SkeletalAsset", Constraints, Advanced, Cooking, Collision, Navigation))
	class UChaosClothComponent
	: public UChaosDeformableComponentBase
	, public UE::Chaos::ClothAsset::IClothComponentAdapter
	, public IDataflowGeometryCachable
{
	GENERATED_BODY()
public:
	UE_API UChaosClothComponent(const FObjectInitializer& ObjectInitializer);
	UE_API UChaosClothComponent(FVTableHelper& Helper);
	UE_API ~UChaosClothComponent();

	/** Set the cloth object used by this component, could be a cloth asset, an outfit asset, or any other type of asset inheriting from UChaosClothAssetBase. */
	UFUNCTION(BlueprintCallable, Category = "ClothComponent", Meta = (Keywords = "Chaos Cloth Outfit Asset"))
	UE_API void SetAsset(UChaosClothAssetBase* InAsset);

	/** Get the cloth object used by this component, could be a cloth asset, an outfit asset, or any other type of asset inheriting from UChaosClothAssetBase. */
	UFUNCTION(BlueprintPure, Category = "ClothComponent", Meta = (Keywords = "Chaos Cloth Outfit Asset"))
	UE_API UChaosClothAssetBase* GetAsset() const;

	/** Set the cloth asset used by this component. */
	UFUNCTION(BlueprintCallable, Category = "ClothComponent", Meta = (DeprecatedFunction, Keywords = "Chaos Cloth Asset"))
	UE_DEPRECATED(5.6, "Use SetAsset instead.")
	UE_API void SetClothAsset(UChaosClothAsset* InClothAsset);

	/** Get the cloth asset used by this component. */
	UFUNCTION(BlueprintPure, Category = "ClothComponent", Meta = (DeprecatedFunction, Keywords = "Chaos Cloth Asset"))
	UE_DEPRECATED(5.6, "Use GetAsset instead.")
	UE_API UChaosClothAsset* GetClothAsset() const;

	/** Part of the IClothComponentAdapter implementation. */
	virtual bool NeedsResetRestLengths() const override { return bResetRestLengthsFromMorphTarget; }
	virtual const FString& GetRestLengthsMorphTargetName() const override { return ResetRestLengthsMorphTargetName; }

	/** Get currently calculated teleport mode. */
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(6.0, "Use GetTeleportMode() instead.")
	virtual EClothingTeleportMode GetClothTeleportMode() const override { return GetTeleportMode(); }
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/** Part of the IClothComponentAdapter implementation. */
	virtual EClothingTeleportMode GetTeleportMode() const override { return TeleportMode; }

	/** Part of the IClothComponentAdapter implementation. */
	virtual bool IsSimulationSuspended() const override { return UChaosDeformableComponentBase::IsSimulationSuspended(); }
	virtual bool IsSimulationEnabled() const override { return UChaosDeformableComponentBase::IsSimulationEnabled(); }

	/** Reset all cloth simulation config properties to the values stored in the original cloth asset.*/
	UFUNCTION(BlueprintCallable, Category = "ClothComponent", Meta = (Keywords = "Chaos Cloth Config Property"))
	UE_API void ResetConfigProperties();

	/** Hard reset the cloth simulation by recreating the proxy. */
	UFUNCTION(BlueprintCallable, Category = "ClothComponent", Meta = (DeprecatedFunction, DeprecationMessage = "Use RecreateSimulationProxy instead.", Keywords = "Chaos Cloth Recreate Simulation Proxy"))
	UE_DEPRECATED(6.0, "Use RecreateSimulationProxy() instead.")
	UE_API void RecreateClothSimulationProxy();

	/**
	 * Find the current interactor for the cloth outfit associated with this cloth component.
	 * The default parameter values will always find the interactor when the cloth component is using a cloth asset.
	 * When using an outfit asset, an interactor from each cloth simulation models can be chosen by specifying either the model index or the model name.
	 * The solver properties interactor can also be obtained on model index 0 as it is shared across all models, but only set on the first one.
	 * @param ModelIndex The index of the outfit simulation model to retrieve the interactor for. Can be ignored or used as a fallback when seraching by name. Must be 0 for the solver interactor.
	 * @param ClothSimulationModelName The name of the outfit model to retrieve the interactor for. Leave it empty to use the ModelIndex instead of when retieving the solver interactor.
	 */
	UFUNCTION(BlueprintCallable, Category = "ClothComponent")
	UE_API UChaosClothAssetInteractor* GetClothOutfitInteractor(int32 ModelIndex = 0, const FName ClothSimulationModelName = NAME_None);

	/**
	 * Return all collision sources currently assigned to this component.
	 * Part of the IClothComponentAdapter implementation.
	 */
	virtual UE::Chaos::Deformable::FCollisionSources& GetCollisionSources() const override { return *CollisionSources; }

	/**
	 * Return the property collections holding the runtime properties for this cloth component model (one per LOD).
	 * This might be different from the cloth asset's since the component's properties can be modified in code or in blueprints.
	 * This could also be different from the cloth simulation object until the cloth simulation thread synchronise the properties.
	 */
	const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(int32 ModelIndex) const
	{
		return ClothSimulationProperties[ModelIndex].PropertyCollections;
	}
	/**
	 * Return the solver property collections.
	 * Part of the IClothComponentAdapter implementation.
	 */
	virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const override
	{
		return ClothSimulationProperties[0].PropertyCollections;
	}
	UE_DEPRECATED(5.6, "Use GetPropertyCollections(int32 ModelIndex) instead.")
	const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections() const
	{
		return reinterpret_cast<const TArray<TSharedPtr<const FManagedArrayCollection>>&>(ClothSimulationProperties[0].PropertyCollections);
	}

	const UE::Chaos::ClothAsset::FClothSimulationProxy* GetClothSimulationProxy() const { return ClothSimulationProxy.Get(); }

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(6.0, "Use GetGeometryScale() instead.")
	virtual float GetClothGeometryScale() const override { return GetGeometryScale(); }
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(6.0, "Use SetGeometryScale() instead.")
	void SetClothGeometryScale(float Scale) { SetGeometryScale(Scale); }

	/** Part of the IClothComponentAdapter implementation. */
	virtual float GetGeometryScale() const override { return GeometryScale; }

	/** Update config properties from the asset. Will only update existing values.*/
	UE_API virtual void UpdateConfigProperties() override;

	/** Stalls on any currently running clothing simulations.*/
	UE_API void WaitForExistingParallelClothSimulation_GameThread();

protected:
	
	//~ Begin UObject Interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void PostDuplicate(bool bDuplicateForPIE) override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostEditImport() override;
#endif // WITH_EDITOR
	//~ End UObject Interface

	//~ Begin UActorComponent Interface
#if WITH_EDITOR
	UE_API virtual TStructOnScope<FActorComponentInstanceData> GetComponentInstanceData() const override;
#endif
	//~ End UActorComponent Interface

	//~ Begin USkinnedMeshComponent Interface
	UE_API virtual void SetSkinnedAssetAndUpdate(USkinnedAsset* InSkinnedAsset, bool bReinitPose = true) override;
	//~ End USkinnedMeshComponent Interface

	//~ Begin UChaosDeformableComponentBase Interface
	UE_API virtual const UChaosDeformableAssetBase* GetDeformableAsset() const override;
	UE_API virtual void StartNewParallelSimulation(float DeltaTime) override;
	UE_API virtual void CreateSimulationProxy() override;
	UE_API virtual bool IsCompatibleLeader(const UChaosDeformableComponentBase& LeaderComponent) const override;
	UE_API virtual void InitializeSimulationProperties() override;
	UE_API virtual void ReleaseSimulationProperties() override;
	//~ End UChaosDeformableComponentBase Interface

	//~ Begin IDataflowPhysicsSolverInterface Interface
	UE_API virtual UE::Chaos::Deformable::FDeformableSimulationProxyBase* GetSimulationProxy() override;
	UE_API virtual const UE::Chaos::Deformable::FDeformableSimulationProxyBase* GetSimulationProxy() const override;
	UE_API virtual void ResetSimulationProxy() override;
	UE_API virtual void WriteToSimulation(const float DeltaTime, const bool bAsyncTask) override;
	UE_API virtual void ReadFromSimulation(const float DeltaTime, const bool bAsyncTask) override;
	UE_API virtual void PreProcessSimulation(const float DeltaTime) override;
	UE_API virtual void PostProcessSimulation(const float DeltaTime) override;
	//~ End IDataflowPhysicsSolverInterface Interface

	//~ Begin IClothComponentAdapter Interface
	virtual const USkinnedMeshComponent& GetOwnerComponent() const override
	{
		return *this;
	}
	UE_API virtual const FReferenceSkeleton* GetReferenceSkeleton() const override;
	virtual TArray<const UChaosClothAssetBase*> GetAssets() const override
	{
		return GetAsset() ? TArray<const UChaosClothAssetBase*>{ GetAsset() } : TArray<const UChaosClothAssetBase*>{};
	}
	UE_API virtual int32 GetSimulationGroupId(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex) const override;
	virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex) const override
	{
		checkf(GetSimulationGroupId(InAsset, ModelIndex) != INDEX_NONE, TEXT("Invalid arguments"));
		return GetPropertyCollections(ModelIndex);  // There's only this one asset for now, therefore this is the same as calling GetPropertyCollections(ModelIndex)
	}
	UE_API virtual void ClearPropertyCollectionsDirtyFlags(int32 LODIndex) const override;
	UE_API virtual bool HasAnySimulationMeshData(int32 LODIndex) const override;
	//~ End IClothComponentAdapter Interface

	//~ Begin IDataflowGeometryCachable Interface
	using IDataflowGeometryCachable::GetGeometryCachePositions;  // Keep the embedded-mesh overloads visible
	UE_API virtual TUniquePtr<IDataflowGeometryCachable::IState> BeginGeometryCacheGeneration() override;
	UE_API virtual void AdvanceGeometryCacheFrame() override;
	UE_API virtual TArray<FVector3f> GetGeometryCachePositions() const override;
	UE_API virtual void EndGeometryCacheGeneration(TUniquePtr<IDataflowGeometryCachable::IState> CaptureState) override;
	UE_API virtual const USkinnedAsset* GetGeometryCacheSkinnedAsset() const override;
	UE_API virtual TOptional<TArray<int32>> GetMeshImportVertexMap(const USkinnedAsset& SkinnedMeshAsset) const override;
	//~ End IDataflowGeometryCachable Interface

	/** Override this function for setting up custom simulation proxies when the component is registered. */
	UE_API virtual TSharedPtr<UE::Chaos::ClothAsset::FClothSimulationProxy> CreateClothSimulationProxy();

private:
	/** Sync the editor-only Asset alias from the underlying SkinnedAsset. */
	void RefreshAsset();

	friend UE::Chaos::ClothAsset::FClothComponentCacheAdapter;
	friend struct FChaosClothComponentInstanceData;

#if WITH_EDITORONLY_DATA
	/** Asset used by this component. Can be either a cloth asset or an outfit asset. */
	UE_DEPRECATED(5.6, "This property isn't deprecated, but getter and setter must be used at all times to preserve correct operations.")
	UPROPERTY(EditAnywhere, Transient, Setter = SetAsset, BlueprintSetter = SetAsset, Getter = GetAsset, BlueprintGetter = GetAsset, Category = ClothComponent)
	TObjectPtr<UChaosClothAssetBase> Asset;

	/** Render positions skinned by the last AdvanceGeometryCacheFrame. */
	TArray<FVector3f> GeometryCachePositions;
#endif

	/**
	 * Simulation properties per cloth model.
	 * Transient because it doesn't need to be serialized but contains pointers to UObject that needs not be garbage collected.
	 */
	UPROPERTY(Transient, NonTransactional)
	TArray<FChaosClothSimulationProperties> ClothSimulationProperties;

	TSharedPtr<UE::Chaos::ClothAsset::FClothSimulationProxy> ClothSimulationProxy;
};

#undef UE_API
