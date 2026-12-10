// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBase/DeformableComponentBase.h"
#include "Chaos/Deformable/ChaosDeformableSolverTypes.h"
#include "ChaosDeformable/DeformableComponentAdapter.h"
#include "ChaosDeformable/DeformableSimulationProperties.h"
#include "DeformableComponent.generated.h"

#define UE_API CHAOSDEFORMABLEENGINE_API

class UDeformableAsset;
class UDeformableAssetInteractor;
class UStaticMeshComponent;
struct FManagedArrayCollection;

namespace UE::Chaos::Deformable
{
	class FDeformableSimulationProxy;
}

/**
 * Deformable simulation component.
 */
UCLASS(MinimalAPI,
	ClassGroup = Physics,
	Meta = (BlueprintSpawnableComponent, ToolTip = "Deformable Component"),
	DisplayName = "Deformable Component",
	HideCategories = (Object, "Mesh|SkeletalAsset", Constraints, Advanced, Cooking, Collision, Navigation))
	class UDeformableComponent final : public UChaosDeformableComponentBase, public UE::Chaos::Deformable::IDeformableComponentAdapter
{
	GENERATED_BODY()
public:
	UE_API UDeformableComponent(const FObjectInitializer& ObjectInitializer);
	UE_API UDeformableComponent(FVTableHelper& Helper);
	UE_API ~UDeformableComponent();

	/** Set the deformable asset used by this component. */
	UFUNCTION(BlueprintCallable, Category = "DeformableComponent", Meta = (Keywords = "Chaos Deformable Asset"))
	UE_API void SetAsset(UDeformableAsset* InAsset);

	/** Get the deformable asset used by this component. */
	UFUNCTION(BlueprintPure, Category = "DeformableComponent", Meta = (Keywords = "Chaos Deformable Asset"))
	UE_API UDeformableAsset* GetAsset() const;

	/** Get mapping from final mesh vertex index to raw import vertex index, used by the geometry-cache bake. */
	UE_API TOptional<TArray<int32>> GetMeshImportVertexMap(const USkinnedAsset& SkinnedMeshAsset) const;

	/** Deform MeshId's embedded render vertices using ExternalBindings against the component's current sim positions, for geometry-cache bake. */
	static UE_API TArray<FVector3f> ComputeGeometryCachePositions(const UDeformableComponent& Component, const FString& MeshId, const FManagedArrayCollection& ExternalBindings);

	//~ Begin IDeformableComponentAdapter Interface
	virtual bool NeedsResetRestLengths() const override { return bResetRestLengthsFromMorphTarget; }
	virtual const FString& GetRestLengthsMorphTargetName() const override { return ResetRestLengthsMorphTargetName; }
	virtual EClothingTeleportMode GetTeleportMode() const override { return TeleportMode; }
	virtual UE::Chaos::Deformable::FCollisionSources& GetCollisionSources() const override { return *CollisionSources; }
	virtual bool IsSimulationSuspended() const override { return UChaosDeformableComponentBase::IsSimulationSuspended(); }
	virtual bool IsSimulationEnabled() const override { return UChaosDeformableComponentBase::IsSimulationEnabled(); }
	//~ End IDeformableComponentAdapter Interface

	/** Reset all deformable simulation config properties to the values stored in the original deformable asset.*/
	UFUNCTION(BlueprintCallable, Category = "DeformableComponent", Meta = (Keywords = "Chaos Deformable Config Property"))
	UE_API void ResetConfigProperties();

	/**
	 * Find the current interactor for a simulation model (piece) of the deformable asset associated with this deformable component.
	 * A model can be chosen by specifying either the model index or the model name.
	 * @param ModelIndex The index of the simulation model to retrieve the interactor for. Can be ignored or used as a fallback when searching by name.
	 * @param DeformableSimulationModelName The name of the simulation model to retrieve the interactor for. Leave it empty to use the ModelIndex instead.
	 */
	UFUNCTION(BlueprintCallable, Category = "DeformableComponent")
	UE_API UDeformableAssetInteractor* GetDeformableInteractor(int32 ModelIndex = 0, const FName DeformableSimulationModelName = NAME_None);

	/** Return the interactor for the unified deformable solver properties shared by all the simulation models of this component. */
	UFUNCTION(BlueprintCallable, Category = "DeformableComponent")
	UDeformableAssetInteractor* GetUnifiedDeformableSolverInteractor() const;

	/**
	 * Add a static mesh collision source for the deformable on this component.
	 * Each deformable tick, the simple collision shapes of the static mesh, placed and scaled by the source component, will be applied to the simulation.
	 */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Deformable Collision Source"))
	UE_API void AddStaticMeshCollisionSource(UStaticMeshComponent* SourceComponent);

	/** Remove the static mesh collision source matching the specified component. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Deformable Collision Source"))
	UE_API void RemoveStaticMeshCollisionSource(const UStaticMeshComponent* SourceComponent);

	/**
	 * Return the property collections holding the runtime properties for this deformable component model (one per LOD).
	 * This might be different from the deformable asset's since the component's properties can be modified in code or in blueprints.
	 * This could also be different from the deformable simulation object until the deformable simulation thread synchronise the properties.
	 */
	const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(int32 ModelIndex) const
	{
		return DeformableSimulationProperties[ModelIndex].PropertyCollections;
	}
	/** Return the solver property collections. */
	virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const override
	{
		return DeformableSolverProperties.PropertyCollections;
	}

	const UE::Chaos::Deformable::FDeformableSimulationProxy* GetDeformableSimulationProxy() const { return DeformableSimulationProxy.Get(); }

	/** Update config properties from the asset. Will only update existing values.*/
	UE_API virtual void UpdateConfigProperties() override;

	//~ Begin IDataflowPhysicsSolverInterface Interface
	UE_API virtual UE::Chaos::Deformable::FDeformableSimulationProxyBase* GetSimulationProxy() override;
	UE_API virtual const UE::Chaos::Deformable::FDeformableSimulationProxyBase* GetSimulationProxy() const override;
	//~ End IDataflowPhysicsSolverInterface Interface

protected:

	//~ Begin UObject Interface
	UE_API virtual void PostLoad() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditImport() override;
#endif // WITH_EDITOR
	//~ End UObject Interface

	//~ Begin USkinnedMeshComponent Interface
	UE_API virtual void SetSkinnedAssetAndUpdate(USkinnedAsset* InSkinnedAsset, bool bReinitPose = true) override;
	//~ End USkinnedMeshComponent Interface

	//~ Begin UChaosDeformableComponentBase Interface
	virtual const UChaosDeformableAssetBase* GetDeformableAsset() const override;
	virtual void StartNewParallelSimulation(float DeltaTime) override;
	virtual void CreateSimulationProxy() override;
	virtual bool IsCompatibleLeader(const UChaosDeformableComponentBase& LeaderComponent) const override;
	virtual void InitializeSimulationProperties() override;
	virtual void ReleaseSimulationProperties() override;
	//~ End UChaosDeformableComponentBase Interface

	// Begin IDataflowPhysicsSolverInterface overrides
	UE_API virtual void ResetSimulationProxy() override;
	UE_API virtual void WriteToSimulation(const float DeltaTime, const bool bAsyncTask) override;
	UE_API virtual void ReadFromSimulation(const float DeltaTime, const bool bAsyncTask) override;
	// End IDataflowPhysicsSolverInterface overrides

	/** Create the simulation proxy when the component is registered. */
	UE_API TSharedPtr<UE::Chaos::Deformable::FDeformableSimulationProxy> CreateDeformableSimulationProxy();

	//~ Begin IDeformableComponentAdapter Interface
	virtual const USkinnedMeshComponent& GetOwnerComponent() const override
	{
		return *this;
	}
	virtual TArray<const UDeformableAsset*> GetAssets() const override { return { GetAsset() }; }
	UE_API virtual int32 GetSimulationGroupId(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex) const override;
	UE_API virtual const FReferenceSkeleton* GetReferenceSkeleton() const override;
	virtual float GetGeometryScale() const override { return GeometryScale; }
	UE_API virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex) const override;
	UE_API virtual void ClearPropertyCollectionsDirtyFlags(int32 LodIndex) const override;
	UE_API virtual bool HasAnySimulationMeshData(int32 LodIndex) const override;
	UE_API virtual TArray<TPair<FName, float>> GetAnimationCurveValues() const override;
	//~ End IDeformableComponentAdapter Interface

private:
	/** Sync the editor-only Asset alias from the underlying SkinnedAsset. */
	void RefreshAsset();

#if WITH_EDITORONLY_DATA
	/** Deformable asset used by this component. */
	UE_DEPRECATED(5.6, "This property isn't deprecated, but getter and setter must be used at all times to preserve correct operations.")
	UPROPERTY(EditAnywhere, Transient, Setter = SetAsset, BlueprintSetter = SetAsset, Getter = GetAsset, BlueprintGetter = GetAsset, Category = DeformableComponent)
	TObjectPtr<UDeformableAsset> Asset;
#endif

	/**
	 * Simulation properties per deformable model.
	 * Transient because it doesn't need to be serialized but contains pointers to UObject that needs not be garbage collected.
	 */
	UPROPERTY(Transient)
	TArray<FChaosDeformableSimulationProperties> DeformableSimulationProperties;

	/**
	 * Solver properties for all deformable models.
	 * Transient because it doesn't need to be serialized but contains pointers to UObject that needs not be garbage collected.
	 */
	UPROPERTY(Transient)
	FChaosDeformableSimulationProperties DeformableSolverProperties;

	TSharedPtr<UE::Chaos::Deformable::FDeformableSimulationProxy> DeformableSimulationProxy;
};

#undef UE_API
