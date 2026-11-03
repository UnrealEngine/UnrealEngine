// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGComponentBase.h"
#include "PCGComponentExecutionState.h"
#include "PCGGraphExecutionInspection.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResourceContainer.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "Data/PCGToolData.h"
#include "Graph/PCGSourceDataContainer.h"
#include "Graph/PCGStackContext.h"
#include "Grid/PCGGridDescriptor.h"
#include "Utils/PCGExtraCapture.h"

#include "ComponentInstanceDataCache.h"
#include "Components/ActorComponent.h"
#include "Containers/Map.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "Misc/TransactionallySafeRWLock.h"

#include "PCGComponent.generated.h"

#define UE_API PCG_API

namespace EEndPlayReason { enum Type : int; }

class APCGPartitionActor;
class FPCGActorAndComponentMapping;
class UPCGComponent;
class UPCGData;
class IPCGGenSourceBase;
class UPCGGraph;
class UPCGGraphInstance;
class UPCGGraphInterface;
class UPCGManagedResource;
class UPCGSchedulingPolicyBase;
class UPCGSubsystem;
class ALandscapeProxy;
class FLandscapeProxyComponentDataChangedParams;
class UClass;
struct FPCGContext;
struct FPCGStackContext;
struct FPCGMoveResourceParams;
namespace UE 
{
	class FPCGInternalHelpers;
}

DECLARE_MULTICAST_DELEGATE_OneParam(FOnPCGGraphStartGenerating, UPCGComponent*);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPCGGraphCancelled, UPCGComponent*);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPCGGraphGenerated, UPCGComponent*);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPCGGraphCleaned, UPCGComponent*);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPCGGraphStartGeneratingExternal, UPCGComponent*, PCGComponent);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPCGGraphCancelledExternal, UPCGComponent*, PCGComponent);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPCGGraphGeneratedExternal, UPCGComponent*, PCGComponent);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPCGGraphCleanedExternal, UPCGComponent*, PCGComponent);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnPCGLinkClearedExternal, UPCGComponent*, PCGComponent, UObject*, NewOwner);

UENUM(Blueprintable)
enum class EPCGComponentInput : uint8
{
	Actor, /** Generates based on owning actor */
	Landscape,
	Other,
	// More?
	EPCGComponentInput_MAX
};

UENUM(Blueprintable)
enum class EPCGComponentGenerationTrigger : uint8
{
	GenerateOnLoad    UMETA(ToolTip = "Generates only when the component is loaded into the level."),
	GenerateOnDemand  UMETA(ToolTip = "Generates only when requested (e.g. via Blueprint)."),
	GenerateAtRuntime UMETA(ToolTip = "Generates only when scheduled by the Runtime Generation Scheduler.")
};

namespace PCGTestsCommon
{
	struct FTestData;
}

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), meta = (BlueprintSpawnableComponent, PrioritizeCategories = "PCG"))
class UPCGComponent : public UPCGComponentBase
{
	GENERATED_BODY()

	friend class FPCGComponentExecutionState;
	friend class UPCGManagedActors;
	friend class UPCGSubsystem;
	friend class FPCGGraphExecutor;
	friend class FPCGTrackingManager;
	friend class UE::FPCGInternalHelpers;
	friend struct FPCGWorldPartitionBuilder;

public:
	UE_API UPCGComponent(const FObjectInitializer& InObjectInitializer);

	/** ~Begin IPCGGraphExecutionSource interface */
	virtual IPCGGraphExecutionState& GetExecutionState() override { return ExecutionState; }
	virtual const IPCGGraphExecutionState& GetExecutionState() const override { return ExecutionState; }
	/** ~End IPCGGraphExecutionSource interface */

	/** ~Begin UObject interface */
	UE_API virtual void Serialize(FArchive& Ar) override;
	UE_API virtual void PostLoad() override;
	UE_API virtual bool IsEditorOnly() const override;
	UE_API virtual bool NeedsLoadForTargetPlatform(const ITargetPlatform* TargetPlatform) const override;

#if WITH_EDITOR
	UE_API virtual bool CanEditChange(const FProperty* InProperty) const override;
	UE_API virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
#endif
	/** ~End UObject interface */

	//~Begin UActorComponent Interface
	UE_API virtual void BeginPlay() override;

protected:
	friend struct FPCGComponentInstanceData;
	friend struct PCGTestsCommon::FTestData;

	UE_API virtual TStructOnScope<FActorComponentInstanceData> GetComponentInstanceData() const override;
	//~End UActorComponent Interface

public:
	UE_API UPCGData* GetPCGData() const;
	UE_API UPCGData* GetInputPCGData() const;
	UE_API UPCGData* GetActorPCGData() const;
	UE_API UPCGData* GetLandscapePCGData() const;
	UE_API UPCGData* GetLandscapeHeightPCGData() const;
	UE_API UPCGData* GetOriginalActorPCGData() const;

	UE_DEPRECATED(6.0, "Use GetOriginalComponentBase or GetExecutionState().GetOriginalSource() instead.")
	UE_API UPCGComponent* GetOriginalComponent() const;

	UE_DEPRECATED(6.0, "Use GetOriginalComponentBase or GetExecutionState().GetOriginalSource() instead.")
	UE_API const UPCGComponent* GetConstOriginalComponent() const;

	UPCGSchedulingPolicyBase* GetRuntimeGenSchedulingPolicy() const { return SchedulingPolicy; }

	UE_API bool DoesGridDependOnWorldStreaming(uint32 InGridSize) const;

	/**
	 * Returns the underlying PCG Graph for this component.
	 * Note that this is not the Graph Instance on the PCG Component, but the PCG Graph asset at the top of the instance hierarchy.
	 * If it is needed to set Graph Parameters on the component, use the GraphInstance.
	 */
	UFUNCTION(BlueprintCallable, Category = PCG)
	UE_API UPCGGraph* GetGraph() const;

	UE_API void SetGraphLocal(UPCGGraphInterface* InGraph);

	UFUNCTION(BlueprintCallable, NetMulticast, Reliable, Category = PCG)
	UE_API void SetGraph(UPCGGraphInterface* InGraph);

	/** Registers some managed resource to the current component */
	UFUNCTION(BlueprintCallable, Category = PCG)
	UE_API void AddToManagedResources(UPCGManagedResource* InResource);

	/** Creates a managed component resource and adds it to the current component. Note: in native code, consider using the explicit creation especially if there are special resource objects involved. */
	UFUNCTION(BlueprintCallable, Category = PCG)
	UE_API void AddComponentsToManagedResources(const TArray<UActorComponent*>& InComponents);

	/** Creates a managed actors resource and adds it to the current component. Note: in native code, consider using the explicit creation especially if there are special resource objects involved. */
	UFUNCTION(BlueprintCallable, Category = PCG)
	UE_API void AddActorsToManagedResources(const TArray<AActor*>& InActors);

	UE_API void Generate();
	UE_API void Cleanup();

	/** Starts generation from a local (vs. remote) standpoint. Will not be replicated. Will be delayed. */
	UFUNCTION(BlueprintCallable, Category = PCG, meta = (ScriptNoExport))
	UE_API void GenerateLocal(bool bForce);

	/** Requests the component to generate only on the specified grid level (all grid levels if EPCGHiGenGrid::Uninitialized). */
	UE_API void GenerateLocal(EPCGComponentGenerationTrigger RequestedGenerationTrigger, bool bForce, uint32 Grid = PCGHiGenGrid::UninitializedGridSize(), const TArray<FPCGTaskId>& Dependencies = {});

	UE_API FPCGTaskId GenerateLocalGetTaskId(bool bForce);
	UE_API FPCGTaskId GenerateLocalGetTaskId(EPCGComponentGenerationTrigger RequestedGenerationTrigger, bool bForce, uint32 Grid = PCGHiGenGrid::UninitializedGridSize());
	UE_API FPCGTaskId GenerateLocalGetTaskId(EPCGComponentGenerationTrigger RequestedGenerationTrigger, bool bForce, uint32 Grid, const TArray<FPCGTaskId>& Dependencies);

	/** Cleans up the generation from a local (vs. remote) standpoint. Will not be replicated. Will be delayed. */
	UFUNCTION(BlueprintCallable, Category = PCG)
	UE_API void CleanupLocal(bool bRemoveComponents);

	UE_API FPCGTaskId CleanupLocal(bool bRemoveComponents, const TArray<FPCGTaskId>& Dependencies);

	/** Cleanup the generation while purging Actors and Components tagged as generated by PCG but are no longer managed by this or any other actor*/
	UE_API void CleanupLocalDeleteAllGeneratedObjects(const TArray<FPCGTaskId>& Dependencies);

	/**
	 * Same as CleanupLocal, but without any delayed tasks. All is done immediately. If 'bCleanupLocalComponents' is true and the
	 * component is partitioned, we will forward the calls to its registered local components.
	 */
	UE_API void CleanupLocalImmediate(bool bRemoveComponents, bool bCleanupLocalComponents = false);

	/** Networked generation call that also activates the component as needed */
	UFUNCTION(BlueprintCallable, NetMulticast, Reliable, Category = PCG, meta = (ScriptNoExport))
	UE_API void Generate(bool bForce);

	/** Networked cleanup call */
	UFUNCTION(BlueprintCallable, NetMulticast, Reliable, Category = PCG)
	UE_API void Cleanup(bool bRemoveComponents);

	/** Notify properties changed, used in runtime cases, will dirty & trigger a regeneration if needed */
	UFUNCTION(BlueprintCallable, Category = PCG)
	UE_API void NotifyPropertiesChangedFromBlueprint();

	/** Retrieves generated data */
	UFUNCTION(BlueprintCallable, Category = PCG)
	const FPCGDataCollection& GetGeneratedGraphOutput() const { return Super::GetGeneratedGraphOutput(); }

	/** Move all generated resources under a new actor, following a template, clearing all link to this PCG component. Returns the newly created actor. */
	UFUNCTION(BlueprintCallable, Category = PCG)
	UE_API AActor* ClearPCGLink(UClass* TemplateActor = nullptr);
	using UPCGComponentBase::ClearPCGLink;

	/** Get the grid that this component is executing on without grid scaling applied. */
	EPCGHiGenGrid GetUnscaledGenerationGrid() const;

	/** Set the runtime generation scheduling policy type. */
	UE_API void SetSchedulingPolicyClass(TSubclassOf<UPCGSchedulingPolicyBase> InSchedulingPolicyClass);

	/** Get the generation radii that are currently active for this component. */
	UE_API const FPCGRuntimeGenerationRadii& GetGenerationRadii() const;

	/** Get the runtime generation radius for the given (scaled) grid size. */
	UE_API double GetGenerationRadiusFromGrid(uint32 Grid) const;

	/** Compute the runtime cleanup radius for the given (scaled) grid size. */
	UE_API double GetCleanupRadiusFromGrid(uint32 Grid) const;

	/** Allows executing runtime PCG graphs without partition actors and local PCG components. */
	UE_API bool UseActorComponentlessGeneration() const;
	
	UE_API virtual FVector GetGridCellOffset() const override;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (DisplayPriority = 100))
	bool bActivated = true;

	/**
	 * Will partition the component in a grid, dispatching the generation to multiple local components. Grid size is determined by the
	 * PCGWorldActor unless the graph has Hierarchical Generation enabled, in which case grid sizes are determined by the graph.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (EditCondition = "!IsLocalComponent()", DisplayName = "Is Partitioned", DisplayPriority = 500))
	bool bIsComponentPartitioned = false;

	/** World-space grid translation for aligning partitioned generation with other grids, such as landscape components. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = Settings, meta = (EditCondition = "bIsComponentPartitioned && !IsLocalComponent()", EditConditionHides))
	FVector GridCellOffset = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (EditCondition = "!IsLocalComponent()", EditConditionHides, DisplayPriority = 200))
	EPCGComponentGenerationTrigger GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnLoad;

	/** When Generation Trigger is OnDemand, we can still force the component to generate on drop. */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Settings|Advanced" , meta = (EditCondition = "GenerationTrigger == EPCGComponentGenerationTrigger::GenerateOnDemand"))
	bool bGenerateOnDropWhenTriggerOnDemand = false;

	/** Manual overrides for the graph generation radii and cleanup radius multiplier. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = RuntimeGeneration, meta = (EditCondition = "GenerationTrigger == EPCGComponentGenerationTrigger::GenerateAtRuntime", EditConditionHides))
	bool bOverrideGenerationRadii = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = RuntimeGeneration, meta = (EditCondition = "GenerationTrigger == EPCGComponentGenerationTrigger::GenerateAtRuntime && bOverrideGenerationRadii", EditConditionHides))
	FPCGRuntimeGenerationRadii GenerationRadii;

public:
	/** A Scheduling Policy dictates the order in which instances of this component will be scheduled. */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, NoClear, Category = RuntimeGeneration, meta = (EditCondition = "GenerationTrigger == EPCGComponentGenerationTrigger::GenerateAtRuntime", EditConditionHides))
	TSubclassOf<UPCGSchedulingPolicyBase> SchedulingPolicyClass;

	/** This is the instanced UPCGSchedulingPolicy object which holds scheduling parameters and calculates priorities. */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Instanced, Category = RuntimeGeneration, meta = (EditCondition = "GenerationTrigger == EPCGComponentGenerationTrigger::GenerateAtRuntime", EditConditionHides))
	TObjectPtr<UPCGSchedulingPolicyBase> SchedulingPolicy;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(6.0, "Now stored in the SourceDataContainer")
	UPROPERTY()
	FPCGInteractiveToolDataContainer ToolDataContainer;
#endif // WITH_EDITORONLY_DATA
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	
#if WITH_EDITORONLY_DATA
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Editing Settings", meta = (DisplayName = "Regenerate PCG Volume In Editor", DisplayPriority = 400))
	bool bRegenerateInEditor = true;

	/** Marks the component to be not refreshed automatically when the landscape changes, even if it is used. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Editing Settings", meta = (DisplayPriority = 451))
	bool bIgnoreLandscapeTracking = false;

	// Property that will automatically be set on BP templates, to allow for "Generate on add to world" in editor.
	// Set it as a property to automatically transfer it to its child.
	// Don't use it directly, use ShouldGenerateBPPCGAddedToWorld, as there are other conditions checked.
	UPROPERTY()
	bool bForceGenerateOnBPAddedToWorld = false;

#endif // WITH_EDITORONLY_DATA

	FOnPCGGraphStartGenerating OnPCGGraphStartGeneratingDelegate;
	FOnPCGGraphCancelled OnPCGGraphCancelledDelegate;
	FOnPCGGraphGenerated OnPCGGraphGeneratedDelegate;
	FOnPCGGraphCleaned OnPCGGraphCleanedDelegate;

	/** Event dispatched when a graph begins generation on this component. */
	UPROPERTY(BlueprintAssignable, meta = (DisplayName = "On Graph Started Generating"))
	FOnPCGGraphStartGeneratingExternal OnPCGGraphStartGeneratingExternal;
	/** Event dispatched when a graph cancels generation on this component. */
	UPROPERTY(BlueprintAssignable, meta = (DisplayName = "On Graph Cancelled"))
	FOnPCGGraphCancelledExternal OnPCGGraphCancelledExternal;
	/** Event dispatched when a graph completes its generation on this component. */
	UPROPERTY(BlueprintAssignable, meta = (DisplayName = "On Graph Generated"))
	FOnPCGGraphGeneratedExternal OnPCGGraphGeneratedExternal;
	/** Event dispatched when a graph cleans on this component. */
	UPROPERTY(BlueprintAssignable, meta = (DisplayName = "On Graph Cleaned"))
	FOnPCGGraphCleanedExternal OnPCGGraphCleanedExternal;
	/** Event dispatched when a component has finished to do its Clear PCG Link. */
	UPROPERTY(BlueprintAssignable, meta = (DisplayName = "On PCG Link Cleared"))
	FOnPCGLinkClearedExternal OnPCGLinkClearedExternal;

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "No longer used.")
	UPROPERTY(NonPIEDuplicateTransient)
	bool bRuntimeGenerated = false;
#endif // WITH_EDITORONLY_DATA

	/** Can specify a list of functions from the owner of this component to be called when generation is done, in order.
	*   Need to take (and only take) a PCGDataCollection as parameter and with "CallInEditor" flag enabled.
	*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (DisplayPriority = 700))
	TArray<FName> PostGenerateFunctionNames;

#if WITH_EDITOR
	UE_API virtual void OnRefresh(bool bForceRefresh) override;

	bool WasGeneratedThisSession() const { return bWasGeneratedThisSession; }

	/** Know if we need to force a generation, in case of BP added to the world in editor */
	UE_API bool ShouldGenerateBPPCGAddedToWorld() const;
#endif

	/** Utility function (mostly for tests) to properly set the value of bIsComponentPartitioned.
	*   Will do an immediate cleanup first and then register/unregister the component to the subsystem.
	*   It's your responsibility after to regenerate the graph if you want to.
	*/
	UE_API void SetIsPartitioned(bool bIsNowPartitioned);

	/** Partitioned when the component asks for it, through bIsComponentPartitioned. */
	UE_API virtual bool IsPartitioned() const override;

	/** Returns true if the component is managed by the runtime generation system. Nothing else should generate or cleanup this component. */
	bool IsManagedByRuntimeGenSystem() const { return GenerationTrigger == EPCGComponentGenerationTrigger::GenerateAtRuntime; }

	UE_DEPRECATED(6.0, "Use SynchronizeFromOriginal instead.")
	UE_API void SetPropertiesFromOriginal(const UPCGComponent* Original);

	UFUNCTION(BlueprintCallable, Category="PCG|Advanced")
	void SetEditingMode(EPCGEditorDirtyMode InEditingMode, EPCGEditorDirtyMode InSerializedEditingMode) { Super::SetEditingMode(InEditingMode, InSerializedEditingMode); }

	/** Returns the current editing mode */
	UFUNCTION(BlueprintCallable, Category="PCG|Advanced")
	EPCGEditorDirtyMode GetEditingMode() const { return Super::GetEditingMode(); }

	UFUNCTION(BlueprintCallable, Category = "PCG|Advanced")
	EPCGEditorDirtyMode GetSerializedEditingMode() const { return Super::GetSerializedEditingMode(); }

	UE_API FBox GetGridBounds() const;
	UE_API FBox GetOriginalGridBounds() const;
	UE_API FBox GetLocalSpaceBounds() const;
	UE_API FBox GetOriginalLocalSpaceBounds() const;
	UE_API FBox GetTotalBounds() const;

	FBox GetLastGeneratedBounds() const { return LastGeneratedBounds; }

	/** Builds the PCG data from a given actor and its PCG component, and places it in a data collection with appropriate tags */
	static UE_API FPCGDataCollection CreateActorPCGDataCollection(AActor* Actor, const UPCGComponent* Component, EPCGDataType InDataFilter, bool bParseActor = true, bool* bOutOptionalSanitizedTagAttributeName = nullptr);

	/** Builds the canonical PCG data from a given actor and its PCG component if any. */
	static UE_API UPCGData* CreateActorPCGData(AActor* Actor, const UPCGComponent* Component, bool bParseActor = true);

#if WITH_EDITOR

	UE_DEPRECATED(all, "Do not use")
	UE_API bool ShouldTrackLandscape() const;

#endif // WITH_EDITOR

protected:
	UE_API void RefreshSchedulingPolicy();

protected:
	/** Used to store the CurrentEditingMode when it is forcefully changed by another system, such as runtime generation. */
	EPCGEditorDirtyMode PreviousEditingMode = EPCGEditorDirtyMode::Normal;

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Input Node Settings (Deprecated)", meta = (DisplayPriority = 800))
	EPCGComponentInput InputType = EPCGComponentInput::Actor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Input Node Settings (Deprecated)", meta = (DisplayPriority = 900))
	bool bParseActorComponents = true;

protected:
#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UPCGGraph> Graph_DEPRECATED;

private:
	/** Track if component should disable 'bIsComponentPartitioned'. Used to deprecate partitioned components in non-WP levels before support for partitioning in non-WP levels. */
	bool bDisableIsComponentPartitionedOnLoad = false;
#endif // WITH_EDITORONLY_DATA
	
	UPROPERTY()
	uint32 RuntimeGridDescriptorHash = 0;

private:
	UE_API UPCGData* CreatePCGData() const;
	UE_API UPCGData* CreateInputPCGData() const;
	UE_API UPCGData* CreateActorPCGData() const;
	UE_API UPCGData* CreateActorPCGData(AActor* Actor, bool bParseActor = true) const;
	UE_API UPCGData* CreateLandscapePCGData(bool bHeightOnly) const;
	UE_API bool IsLandscapeCachedDataDirty(const UPCGData* Data) const;

	UE_API bool ShouldGenerate(bool bForce, EPCGComponentGenerationTrigger RequestedGenerationTrigger) const;

	/* Applies the trigger policy to a generation request, then schedules it through the shared mechanics. Returns the generation task id. */
	UE_API FPCGTaskId GenerateInternal(bool bForce, uint32 Grid, EPCGComponentGenerationTrigger RequestedGenerationTrigger, const TArray<FPCGTaskId>& Dependencies);

	/** ~Begin UPCGComponentBase interface */
	virtual FPCGTaskId RequestGeneration(const IPCGGraphExecutionState::FGenerateParams& InGenerateParams) override;
	virtual FPCGElementPtr CreateInputElement() const override;
	virtual void ExecutePreGraph(FPCGContext* InContext) override;
	virtual void OnGenerationStarted() override;
	virtual bool ShouldGenerateForDependentSource() const override;
	virtual void PostProcessGraph(const FBox& InNewBounds, FPCGContext* InContext) override;
	virtual void PostCleanupGraph(bool bRemoveComponents) override;
	virtual void OnProcessGraphAborted(bool bQuiet, bool bCleanupUnusedResources) override;
	virtual void OnGraphChangedAtRuntime(bool bHasGraph, EPCGChangeType ChangeType) override;
	virtual void OnPCGLinkCleared(AActor* InNewActor) override;
	virtual bool SynchronizeLeafStateFromOriginal(const UPCGComponentBase* InOriginalComponent, EPCGComponentDirtyFlag& InOutDirtyFlag) override;
	virtual bool FinalizeSynchronizationFromOriginal(const UPCGComponentBase* InOriginalComponent) override;
	virtual uint32 GetRuntimeGridDescriptorHash() const override { return RuntimeGridDescriptorHash; }
	/** ~End UPCGComponentBase interface */

	UE_API void CallPostGenerateFunctions(FPCGContext* Context) const;

#if WITH_EDITOR
	UE_API virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	UE_API virtual void PreEditUndo() override;

protected:
	/** ~Begin UPCGComponentBase interface */
	UE_API virtual void MigrateDeprecatedManagedResources() override;
	UE_API virtual bool CanEditEditingMode() const override;
	UE_API virtual EPCGEditorDirtyMode ResolveEditingModeOnLoad() const override;
	UE_API virtual void InvalidateCachedData(EPCGComponentDirtyFlag DirtyFlag) override;
	UE_API virtual EPCGRefreshRequestResult ProcessRefreshRequest(EPCGChangeType ChangeType) override;
	UE_API virtual void OnEditorPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void AppendTrackedKeys(FPCGSelectionKeyToSettingsMap& InOutKeysToSettings) const override;
	UE_API virtual bool IsChangeOriginIgnoredByPolicy(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound, EPCGIgnoreChangeOriginReason& OutReason) const override;
	/** ~End UPCGComponentBase interface */

private:
	static UE_API TArray<TSoftObjectPtr<AActor>> GetManagedActorPaths(AActor* InActor);

	UE_API void UpdateRuntimeGridDescriptorHash();
#endif

	UE_API FBox GetGridBounds(const AActor* InActor) const;

	UPROPERTY(Transient, NonPIEDuplicateTransient)
	mutable TObjectPtr<UPCGData> CachedPCGData = nullptr;

	UPROPERTY(Transient, NonPIEDuplicateTransient)
	mutable TObjectPtr<UPCGData> CachedInputData = nullptr;

	UPROPERTY(Transient, NonPIEDuplicateTransient)
	mutable TObjectPtr<UPCGData> CachedActorData = nullptr;

	UPROPERTY(Transient, NonPIEDuplicateTransient)
	mutable TObjectPtr<UPCGData> CachedLandscapeData = nullptr;

	UPROPERTY(Transient, NonPIEDuplicateTransient)
	mutable TObjectPtr<UPCGData> CachedLandscapeHeightData = nullptr;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TSet<TSoftObjectPtr<AActor>> GeneratedActors_DEPRECATED;
#endif

	// NOTE: This should not be made visible or editable because it will change the way the BP actors are
	// duplicated/setup and might trigger an ensure in the resources.
#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Moved to ManagedResourceContainer")
	UPROPERTY()
	TArray<TObjectPtr<UPCGManagedResource>> GeneratedResources_DEPRECATED;
#endif // WITH_EDITORONLY_DATA

	/** Manual override for the enabling actor componentless generation. */
	UPROPERTY(EditAnywhere, Category = "RuntimeGeneration|Advanced", meta = (EditCondition = "GenerationTrigger == EPCGComponentGenerationTrigger::GenerateAtRuntime", EditConditionHides))
	bool bOverrideUseActorComponentlessGeneration = false;

	/** [EXPERIMENTAL] Avoids creating partition actors and local PCG components. Any functionality which depends on a target actor/component are not supported in this mode. */
	UPROPERTY(EditAnywhere, Category = "RuntimeGeneration|Advanced", meta = (EditCondition = "GenerationTrigger == EPCGComponentGenerationTrigger::GenerateAtRuntime && bOverrideUseActorComponentlessGeneration", EditConditionHides))
	bool bUseActorComponentlessGeneration = false;

private:
	FPCGComponentExecutionState ExecutionState;
};

/** Adds the editing mode to return to after runtime generation and the Blueprint generation flag to the shared instance data. */
USTRUCT()
struct FPCGComponentInstanceData : public FPCGComponentBaseInstanceData
{
	GENERATED_BODY()
public:
	FPCGComponentInstanceData() = default;
	explicit FPCGComponentInstanceData(const UPCGComponent* InSourceComponent);

protected:
	//~Begin FPCGComponentBaseInstanceData interface
	virtual void RestoreLeafStateBeforeReconstruction(UPCGComponentBase* InComponent) override;
	//~End FPCGComponentBaseInstanceData interface

#if WITH_EDITORONLY_DATA
	// We could rely on the SourceComponent to re-apply the non editable members but to simplify future code we capture
	// the values in the FPCGComponentInstanceData constructor so we do not depend on the state of the SourceComponent anymore.

	// UPCGComponent::PreviousEditingMode is not a property so we need to capture/apply it ourselves
	UPROPERTY()
	EPCGEditorDirtyMode PreviousEditingMode = EPCGEditorDirtyMode::Normal;

	// UPCGComponent::bForceGenerateOnBPAddedToWorld is not a visible property so we need to capture/apply it ourselves
	UPROPERTY()
	bool bForceGenerateOnBPAddedToWorld = false;
#endif
};

#undef UE_API
