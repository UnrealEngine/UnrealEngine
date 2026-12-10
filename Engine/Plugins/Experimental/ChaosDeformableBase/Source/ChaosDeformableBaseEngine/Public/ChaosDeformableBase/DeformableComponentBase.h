// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBase/DeformableSimulationProxyBase.h"
#include "Components/SkinnedMeshComponent.h"
#include "Dataflow/Interfaces/DataflowPhysicsSolver.h"
#include "Templates/UniquePtr.h"
#include "DeformableComponentBase.generated.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class UChaosDeformableAssetBase;
class UChaosDeformableComponentBase;
class UPhysicsAsset;
class UThumbnailInfo;
enum class EClothingTeleportMode : uint8;

namespace UE::Chaos::Deformable
{
	class FCollisionSources;
}

/** TG_LastDemotable wait on the parallel simulation task. Mirror of FSkeletalMeshComponentClothEndTickFunction. */
USTRUCT()
struct FChaosDeformableComponentEndTickFunction : public FTickFunction
{
	GENERATED_BODY()

	UChaosDeformableComponentBase* Target = nullptr;

	virtual void ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
	virtual FName DiagnosticContext(bool bDetailed) override;
};

template<>
struct TStructOpsTypeTraits<FChaosDeformableComponentEndTickFunction> : public TStructOpsTypeTraitsBase2<FChaosDeformableComponentEndTickFunction>
{
	enum
	{
		WithCopy = false
	};
};

/**
 * Simulation component shared by the deformable asset family (cloth and deformable components).
 * Holds the simulation settings, teleport and collision source handling common to both families.
 */
UCLASS(Abstract, MinimalAPI)
class UChaosDeformableComponentBase : public USkinnedMeshComponent, public IDataflowPhysicsSolverInterface
{
	GENERATED_BODY()
public:
	UE_API UChaosDeformableComponentBase(const FObjectInitializer& ObjectInitializer);
	UE_API UChaosDeformableComponentBase(FVTableHelper& Helper);
	UE_API virtual ~UChaosDeformableComponentBase() override;

	/** Reset the teleport mode. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Teleport", Meta = (Keywords = "Chaos Cloth Deformable Teleport"))
	void ResetTeleportMode() { bTeleport = bReset = false; }

	/** Teleport the simulated particles to the new reference bone location keeping pose and velocities prior to advancing the simulation. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Teleport", Meta = (Keywords = "Chaos Cloth Deformable Teleport"))
	void ForceNextUpdateTeleport() { bTeleportOnce = true; bResetOnce = false; }

	/** Teleport the simulated particles to the new reference bone location while reseting the pose and velocities prior to advancing the simulation. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Teleport", Meta = (Keywords = "Chaos Cloth Deformable Teleport Reset"))
	void ForceNextUpdateTeleportAndReset() { bTeleportOnce = bResetOnce = true; }

	/** Return whether teleport is currently requested. Use GetTeleportMode to get teleport mode including any auto-teleport based on teleport thresholds. */
	bool NeedsTeleport() const { return bTeleport || bTeleportOnce; }

	/** Return whether reseting the pose is currently requested. Use GetTeleportMode to get teleport mode including any auto-teleport based on teleport thresholds*/
	bool NeedsReset() const { return bReset || bResetOnce; }

	/**
	* Gets the teleportation distance threshold.
	*
	* @return Threshold value.
	*/
	UFUNCTION(BlueprintGetter, Category = "Simulation|Teleport")
	UE_API float GetTeleportDistanceThreshold() const;

	/**
	* Sets the teleportation distance threshold.
	*
	* @param threshold Threshold value.
	*/
	UFUNCTION(BlueprintSetter, Category = "Simulation|Teleport")
	UE_API void SetTeleportDistanceThreshold(float Threshold);

	/**
	* Gets the teleportation rotation threshold.
	*
	* @return Threshold in degrees.
	*/
	UFUNCTION(BlueprintGetter, Category = "Simulation|Teleport")
	UE_API float GetTeleportRotationThreshold() const;

	/**
	* Sets the teleportation rotation threshold.
	*
	* @param threshold Threshold in degrees.
	*/
	UFUNCTION(BlueprintSetter, Category = "Simulation|Teleport")
	UE_API void SetTeleportRotationThreshold(float Threshold);

	/** Reset the simulation rest lengths with a given morph target (applied to base pose). If MorphTargetName is empty or does not exist, the rest lengths will be reset to default. */
	UFUNCTION(BlueprintCallable, Category = "Simulation", Meta = (Keywords = "Chaos Cloth Deformable Reset Rest Length Morph Target"))
	void ResetRestLengthsWithMorphTarget(const FString& MorphTargetName) { bResetRestLengthsFromMorphTarget = true; ResetRestLengthsMorphTargetName = MorphTargetName; }

	/** Stop the simulation, and keep the simulated mesh in its last pose. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Simulation", Meta = (UnsafeDuringActorConstruction, Keywords = "Chaos Cloth Deformable Simulation Suspend"))
	void SuspendSimulation() { bSuspendSimulation = true; }

	/** Resume a previously suspended simulation. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Simulation", Meta = (UnsafeDuringActorConstruction, Keywords = "Chaos Cloth Deformable Simulation Resume"))
	void ResumeSimulation() { bSuspendSimulation = false; }

	/** Set whether or not to enable simulation. */
	UFUNCTION(BlueprintCallable, Category = "Simulation", Meta = (UnsafeDuringActorConstruction, Keywords = "Chaos Cloth Deformable Simulation Enable"))
	void SetEnableSimulation(bool bEnable) { bEnableSimulation = bEnable; }

	/** Return whether or not the simulation is currently suspended. */
	UFUNCTION(BlueprintCallable, Category = "Simulation", Meta = (Keywords = "Chaos Cloth Deformable Simulation Suspend"))
	UE_API virtual bool IsSimulationSuspended() const;

	/** Return whether or not the simulation is currently enabled. */
	UFUNCTION(BlueprintCallable, Category = "Simulation", Meta = (Keywords = "Chaos Cloth Deformable Simulation Enable"))
	UE_API virtual bool IsSimulationEnabled() const;

	/** Hard reset the simulation by recreating the proxy. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Simulation", Meta = (DisplayName = "Hard Reset Simulation", Keywords = "Chaos Cloth Deformable Recreate Simulation Proxy"))
	UE_API void RecreateSimulationProxy();

	void SetBindToLeaderComponent(bool bValue) { bBindToLeaderComponent = bValue; }
	bool GetBindToLeaderComponent() const { return bBindToLeaderComponent; }

	/**
	 * Set the scale applied to all simulated geometry (e.g., simulation meshes and collisions) in order to simulate in a different scale space than world.
	 * This scale is not applied to distance-based simulation parameters such as MaxDistance.
	 */
	void SetGeometryScale(float Scale) { GeometryScale = Scale; }

	/**
	 * Add a collision source for the simulation on this component.
	 * Each simulation tick, the collision defined by the physics asset, transformed by the bones in the source component, will be applied to the simulation.
	 * @param SourceComponent The component to extract collision transforms from.
	 * @param SourcePhysicsAsset The physics asset that defines the collision primitives (that will be transformed by the SourceComponent's bones).
	 * @param bUseSphylsOnly Whether to only use spheres and capsules from the collision sources (which is faster and matches the legacy behavior).
	 */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Cloth Deformable Collision Source"))
	UE_API void AddCollisionSource(USkinnedMeshComponent* SourceComponent, const UPhysicsAsset* SourcePhysicsAsset, bool bUseSphylsOnly = false);

	/** Remove a collision source matching the specified component and physics asset, */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Cloth Deformable Collision Source"))
	UE_API void RemoveCollisionSource(const USkinnedMeshComponent* SourceComponent, const UPhysicsAsset* SourcePhysicsAsset);

	/** Remove all collision sources matching the specified component. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Cloth Deformable Collision Source"))
	UE_API void RemoveCollisionSources(const USkinnedMeshComponent* SourceComponent);

	/** Remove all collision sources. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Cloth Deformable Collision Source"))
	UE_API void ResetCollisionSources();

	/** Set whether or not to collide with the environment. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Cloth Deformable Collide Environment"))
	UE_API void SetCollideWithEnvironment(bool bCollide);

	/** Return whether or not collision with the environment is enabled. */
	UFUNCTION(BlueprintCallable, Category = "Simulation|Colliders", Meta = (Keywords = "Chaos Cloth Deformable Collide Environment"))
	bool GetCollideWithEnvironment() const { return bCollideWithEnvironment; }

	/**
	* Sets whether or not to simulate in the editor.
	* This is supported only in the editor
	*/
	UFUNCTION(BlueprintCallable, Category = "Simulation", meta = (DevelopmentOnly, UnsafeDuringActorConstruction = "true"))
	UE_API void SetSimulateInEditor(const bool bInSimulateInEditor);

#if WITH_EDITORONLY_DATA
	/** Return whether the simulation is set to run in the editor. */
	bool GetSimulateInEditor() const { return bSimulateInEditor; }
#endif

#if WITH_EDITOR
	/** This will cause the component to tick once in editor. Both flags will be consumed on that tick. Used for the cache adapter. */
	void SetTickOnceInEditor() { bTickOnceInEditor = true; bTickInEditor = true; }
#endif

#if WITH_EDITORONLY_DATA
	UThumbnailInfo* GetThumbnailInfo()
	{
		return ThumbnailInfo;
	}
#endif

	/** Update config properties from the asset. Will only update existing values. */
	virtual void UpdateConfigProperties() PURE_VIRTUAL(UChaosDeformableComponentBase::UpdateConfigProperties, );

	/** Stalls on any currently running simulation. */
	UE_API void WaitForExistingParallelSimulation_GameThread();

	//~ Begin UPrimitiveComponent Interface
	UE_API virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	//~ End UPrimitiveComponent Interface

protected:
	//~ Begin UObject Interface
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif // WITH_EDITOR
	//~ End UObject Interface

	//~ Begin UActorComponent Interface
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	UE_API virtual void SetComponentTickEnabled(bool bEnabled) override;
	UE_API virtual bool IsComponentTickEnabled() const override;
	UE_API virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual bool RequiresPreEndOfFrameSync() const override;
	UE_API virtual void OnPreEndOfFrameSync() override;
	//~ End UActorComponent Interface

	//~ Begin USceneComponent Interface.
	UE_API virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	UE_API virtual void OnAttachmentChanged() override;
	UE_API virtual bool IsVisible() const override;
	//~ End USceneComponent Interface

	//~ Begin UPrimitiveComponent Interface
	UE_API virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) override;
	//~ End UPrimitiveComponent Interface

	//~ Begin USkinnedMeshComponent Interface
	UE_API virtual void RefreshBoneTransforms(FActorComponentTickFunction* TickFunction = nullptr) override;
	UE_API virtual void GetUpdateClothSimulationData_AnyThread(TMap<int32, FClothSimulData>& OutClothSimulData, FMatrix& OutLocalToWorld, float& OutBlendWeight) const override;
	UE_API virtual void GetAdditionalRequiredBonesForLeader(int32 LODIndex, TArray<FBoneIndexType>& InOutRequiredBones) const override;
	UE_API virtual void FinalizeBoneTransform() override;
	UE_API virtual FDelegateHandle RegisterOnBoneTransformsFinalizedDelegate(const FOnBoneTransformsFinalizedMultiCast::FDelegate& Delegate) override;
	UE_API virtual void UnregisterOnBoneTransformsFinalizedDelegate(const FDelegateHandle& DelegateHandle) override;
	//~ End USkinnedMeshComponent Interface

	/** Fill the runtime simulation properties with the asset values, when registering before the proxy is created. */
	virtual void InitializeSimulationProperties() PURE_VIRTUAL(UChaosDeformableComponentBase::InitializeSimulationProperties, );

	/** Release the runtime simulation properties and interactors, when unregistering. */
	virtual void ReleaseSimulationProperties() PURE_VIRTUAL(UChaosDeformableComponentBase::ReleaseSimulationProperties, );

	/**
	 * Return the index of the asset simulation model named ModelName, or ModelIndex when there is no such model.
	 * @param NumSimulationProperties The number of simulation properties of the component, the names are only looked up when it matches the asset's model count.
	 */
	UE_API int32 FindSimulationModelIndex(int32 ModelIndex, FName ModelName, int32 NumSimulationProperties) const;

	//~ Begin IDataflowPhysicsSolverInterface Interface
	/** Return the simulation proxy of this component, or nullptr when none is running. */
	virtual UE::Chaos::Deformable::FDeformableSimulationProxyBase* GetSimulationProxy() override PURE_VIRTUAL(UChaosDeformableComponentBase::GetSimulationProxy, return nullptr;);
	virtual const UE::Chaos::Deformable::FDeformableSimulationProxyBase* GetSimulationProxy() const override PURE_VIRTUAL(UChaosDeformableComponentBase::GetSimulationProxy, return nullptr;);
	//~ End IDataflowPhysicsSolverInterface Interface

	/** Return the skinned asset as this family's asset type, or nullptr when it isn't one this component can simulate. */
	virtual const UChaosDeformableAssetBase* GetDeformableAsset() const PURE_VIRTUAL(UChaosDeformableComponentBase::GetDeformableAsset, return nullptr;);

	/** Create this family's simulation proxy and store it, without calling PostConstructor. */
	virtual void CreateSimulationProxy() PURE_VIRTUAL(UChaosDeformableComponentBase::CreateSimulationProxy, );

	/** Return whether the specified attach parent can be bound to as the leader simulation component. */
	virtual bool IsCompatibleLeader(const UChaosDeformableComponentBase& LeaderComponent) const PURE_VIRTUAL(UChaosDeformableComponentBase::IsCompatibleLeader, return false;);

	/** Return the leader component whose simulation result is used when bBindToLeaderComponent is set. */
	UChaosDeformableComponentBase* GetLeaderSimulationComponent() const { return LeaderSimulationComponent.Get(); }

	/** Update the component bone transforms (for colliders) from the asset reference pose, until these are animated from a leader component. */
	UE_API void UpdateComponentSpaceTransforms();

	/** Update the render visibility, so that an asset without a valid render LOD doesn't go to render. */
	UE_API void UpdateVisibility();

	//~ Begin IDataflowPhysicsSolverInterface Interface
	virtual FString GetSimulationName() const override { return GetName(); }
	virtual FDataflowSimulationAsset& GetSimulationAsset() override { return SimulationAsset; }
	virtual const FDataflowSimulationAsset& GetSimulationAsset() const override { return SimulationAsset; }
	UE_API virtual void BuildSimulationProxy() override;
	virtual void ResetSimulationProxy() override PURE_VIRTUAL(UChaosDeformableComponentBase::ResetSimulationProxy, );
	//~ End IDataflowPhysicsSolverInterface Interface

private:
	/* Solver dataflow asset used to advance in time */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (EditConditionHides), AdvancedDisplay)
	FDataflowSimulationAsset SimulationAsset;

	/** Blend amount between the skinned (=0) and the simulated pose (=1). */
	UPROPERTY(Interp, Category = "Simulation")
	float BlendWeight = 1.f;

	/** If enabled, and the parent is another Skinned Mesh Component (e.g. another Cloth Component, Poseable Mesh Component, Skeletal Mesh Component, ...etc.), use its pose. */
	UPROPERTY(EditAnywhere, Category = "Simulation")
	uint8 bUseAttachedParentAsPoseComponent : 1;

	/** Whether to wait for the simulation to end in the TickComponent instead of in the EndOfFrameUpdates. */
	UPROPERTY(EditAnywhere, Category = "Simulation")
	uint8 bWaitForParallelTask : 1;

	/** Whether to enable the simulation or use the skinned pose instead. */
	UPROPERTY(Interp, Category = "Simulation")
	uint8 bEnableSimulation : 1;

	/** Whether to suspend the simulation and use the last simulated pose. */
	UPROPERTY(Interp, Category = "Simulation")
	uint8 bSuspendSimulation : 1;

	/** Whether to use the leader component simulation result.
	 * Currently only supported when using UseAttachedParentAsPoseComponent
	 *
	 * If this component has a valid LeaderPoseComponent then this makes the simulated items on the follower component
	 * take the transforms of the simulated items on the leader component instead of simulating separately.
	 * @Note The meshes used in the components must be identical for the simulation to bind correctly
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation")
	uint8 bBindToLeaderComponent : 1;

	/** Whether to teleport the simulation prior to advancing the simulation. */
	UPROPERTY(Interp, Category = "Simulation|Teleport")
	uint8 bTeleport : 1;

	/** Whether to reset the pose, bTeleport must be true. */
	UPROPERTY(Interp, Category = "Simulation|Teleport")
	uint8 bReset : 1;

	/** Collide with the environment. */
	UPROPERTY(EditAnywhere, Category = "Simulation|Colliders")
	uint8 bCollideWithEnvironment : 1;

#if WITH_EDITORONLY_DATA
	/** Whether to run the simulation in editor. */
	UPROPERTY(EditInstanceOnly, Transient, Setter = SetSimulateInEditor, Getter = GetSimulateInEditor, Category = "Simulation")
	uint8 bSimulateInEditor : 1;
#endif

	/** Leader component used to drive the simulation. This may have its own leader component. */
	UPROPERTY()
	TWeakObjectPtr<UChaosDeformableComponentBase> LeaderSimulationComponent;

	/**
	* Conduct teleportation if the character's movement is greater than this threshold in 1 frame.
	* Zero or negative values will skip the check.
	* You can also do force teleport manually using ForceNextUpdateTeleport() / ForceNextUpdateTeleportAndReset().
	*/
	UPROPERTY(EditAnywhere, BlueprintGetter = GetTeleportDistanceThreshold, BlueprintSetter = SetTeleportDistanceThreshold, Category = "Simulation|Teleport")
	float TeleportDistanceThreshold;

	/**
	* Rotation threshold in degrees, ranging from 0 to 180.
	* Conduct teleportation if the character's rotation is greater than this threshold in 1 frame.
	* Zero or negative values will skip the check.
	*/
	UPROPERTY(EditAnywhere, BlueprintGetter = GetTeleportRotationThreshold, BlueprintSetter = SetTeleportRotationThreshold, Category = "Simulation|Teleport")
	float TeleportRotationThreshold;

	/** Used for pre-computation using TeleportDistanceThreshold property */
	float TeleportDistThresholdSquared;

	/** Used for pre-computation using TeleportRotationThreshold property */
	float TeleportCosineThresholdInRad;

	/** previous root bone matrix to compare the difference and decide to do teleport  */
	FMatrix PrevRootBoneMatrix;

	/** Like bTeleport, but cleared every frame */
	bool bTeleportOnce = false;

	/** Like bReset, but cleared every frame */
	bool bResetOnce = false;

	bool bHasValidRenderDataForVisibility = false;

	// Multicaster fired when this component bone transforms are finalized
	FOnBoneTransformsFinalizedMultiCast OnBoneTransformsFinalizedMC;

#if WITH_EDITOR
	bool bTickOnceInEditor = false;
#endif

#if WITH_EDITORONLY_DATA
	/** Information for thumbnail rendering */
	UPROPERTY(VisibleAnywhere, Instanced, AdvancedDisplay, Category = StaticMesh)
	TObjectPtr<UThumbnailInfo> ThumbnailInfo;
#endif

	/** Update the proxy and start the simulation parallel task. */
	virtual void StartNewParallelSimulation(float DeltaTime) PURE_VIRTUAL(UChaosDeformableComponentBase::StartNewParallelSimulation, );

	/** Complete the simulation parallel task of this component and of its bound leader. */
	void HandleExistingParallelSimulation();

	bool ShouldWaitForParallelSimulationInTickComponent() const;
	bool ShouldUseEndTickWait() const;
	void UpdateTeleport();

	/** Update the collision sources and the teleport thresholds from the component properties, when registering. */
	void InitializeSimulationSettings();

	/** Register or unregister the TG_LastDemotable wait tick depending on the wait CVars and the simulation state. */
	void UpdateEndTickRegistration();

	/** Register/unregister the TG_LastDemotable wait tick. */
	void RegisterEndTick(bool bRegister);

	/** Tick function that waits on the parallel simulation task in TG_LastDemotable. */
	FChaosDeformableComponentEndTickFunction EndTickFunction;

	friend struct FChaosDeformableComponentEndTickFunction;

protected:
	// Read directly by the derived components' adapter overrides, declared last since CollisionSources is constructed from bCollideWithEnvironment
	/**
	 * This scale is applied to all simulated geometry (e.g., simulation meshes and collisions) in order to simulate in a different scale space than world.
	 * This scale is not applied to distance-based simulation parameters such as MaxDistance.
	 * This property is currently only read by the solver when creating the simulation actors, but may become animatable in the future.
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (UIMin = 0.0, UIMax = 10.0, ClampMin = 0.0, ClampMax = 10000.0))
	float GeometryScale = 1.f;

	/** Currently calculated teleport based on bTeleport, bReset as well as any teleport calculated based on TeleportDistanceThreshold and TeleportRotationThreshold */
	EClothingTeleportMode TeleportMode;

	/** Reset restlengths from morph target. */
	bool bResetRestLengthsFromMorphTarget = false;
	FString ResetRestLengthsMorphTargetName;

	// External sources for collision
	TUniquePtr<UE::Chaos::Deformable::FCollisionSources> CollisionSources;
};

#undef UE_API
