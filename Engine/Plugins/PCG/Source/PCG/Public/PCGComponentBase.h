// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"
#include "PCGData.h"
#include "PCGGraphExecutionInspection.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResourceContainer.h"
#include "ChangeTracking/PCGChangeTracker.h"
#include "Elements/PCGActorSelector.h"
#include "Graph/PCGSourceDataContainer.h"
#include "Grid/PCGGridDescriptor.h"
#include "Utils/PCGExtraCapture.h"

#include "ComponentInstanceDataCache.h"
#include "Components/ActorComponent.h"
#include "Misc/ScopeExit.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectKey.h"

#include "PCGComponentBase.generated.h"

namespace EEndPlayReason { enum Type : int; }

class APCGPartitionActor;
class FObjectInitializer;
class UPCGGraph;
class UPCGGraphInstance;
class UPCGGraphInterface;
class UPCGManagedResource;
class UPCGSettings;
class UPCGSubsystem;
struct FPCGContext;
struct FPCGMoveResourceParams;
struct FPCGStackContext;

UENUM(meta = (Bitflags))
enum class EPCGComponentDirtyFlag : uint8
{
	None = 0,
	Actor = 1 << 0,
	Landscape = 1 << 1,
	Input = 1 << 2,
	Data = 1 << 3,
	All = Actor | Landscape | Input | Data
};
ENUM_CLASS_FLAGS(EPCGComponentDirtyFlag);

UENUM()
enum class EPCGIgnoreChangeOriginReason : uint8
{
	None = 0,
	ComponentDisabledLandscapeTracking,
	GraphDisabledLandscapeTracking,
	GenerationIgnoredObject,
	GraphIgnoredClass
};

/** Determines whether shared refresh scheduling is needed after component-specific processing. */
enum class EPCGRefreshRequestResult : uint8
{
	/** The component declined the request. */
	Rejected,
	/** The component handled the request without shared scheduling. */
	Handled,
	/** Shared refresh scheduling should proceed. */
	Continue
};

/**
 * Actor-component host for PCG execution sources.
 */
UCLASS(Abstract, MinimalAPI)
class UPCGComponentBase : public UActorComponent, public IPCGGraphExecutionSource
{
	GENERATED_BODY()

	friend class FPCGComponentBaseExecutionState;
	friend class UPCGSubsystem;
	friend struct FPCGComponentBaseInstanceData;

public:
	/** Subclasses must supply both overloads; the base does not allocate an execution state. */
	virtual IPCGGraphExecutionState& GetExecutionState() override PURE_VIRTUAL(UPCGComponentBase::GetExecutionState, UE_ASSUME(false););
	virtual const IPCGGraphExecutionState& GetExecutionState() const override PURE_VIRTUAL(UPCGComponentBase::GetExecutionState, UE_ASSUME(false););

	//~Begin UObject interface
	PCG_API virtual void Serialize(FArchive& Ar) override;
	PCG_API virtual void PostLoad() override;
	PCG_API virtual void PostInitProperties() override;
	PCG_API virtual void BeginDestroy() override;
#if WITH_EDITOR
	static PCG_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	PCG_API virtual bool Modify(bool bAlwaysMarkDirty = true) override;
	PCG_API virtual void PostEditImport() override;
	PCG_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	PCG_API virtual void PreEditUndo() override;
	PCG_API virtual void PostEditUndo() override;
	PCG_API virtual void PostEditUndo(TSharedPtr<ITransactionObjectAnnotation> TransactionAnnotation) override;
#endif
	//~End UObject interface

	//~Begin UActorComponent interface
	PCG_API virtual void BeginPlay() override;
	PCG_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	PCG_API virtual void OnRegister() override;
	PCG_API virtual void OnUnregister() override;
	PCG_API virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	//~End UActorComponent interface

	/**
	 * Returns the underlying PCG Graph for this component.
	 * Note that this is not the Graph Instance on the PCG Component, but the PCG Graph asset at the top of the instance hierarchy.
	 * If it is needed to set Graph Parameters on the component, use the GraphInstance.
	 */
	PCG_API UPCGGraph* GetGraph() const;

	UPCGGraphInstance* GetGraphInstance() const { return GraphInstance; }

	/** Assigns the graph or graph instance to the owned graph instance and notifies the change, at runtime too where the instance stays silent. */
	PCG_API void SetGraphInterface(UPCGGraphInterface* InGraphInterface);

	PCG_API UPCGSubsystem* GetSubsystem() const;

	/** Cancels the in-flight generation, if any. */
	PCG_API void CancelGeneration();

	/** Registers some managed resource to the current component. The resource must be outered to this component. */
	PCG_API void AddToManagedResources(UPCGManagedResource* InResource);

	/** Creates a managed component resource and adds it to the current component. Note: in native code, consider using the explicit creation especially if there are special resource objects involved. */
	PCG_API void AddComponentsToManagedResources(const TArray<UActorComponent*>& InComponents);

	/** Creates a managed actors resource and adds it to the current component. Note: in native code, consider using the explicit creation especially if there are special resource objects involved. */
	PCG_API void AddActorsToManagedResources(const TArray<AActor*>& InActors);

	PCG_API bool AreManagedResourcesAccessible() const;
	PCG_API void ForEachManagedResource(TFunctionRef<void(UPCGManagedResource*)> InFunction);
	PCG_API void ForEachConstManagedResource(TFunctionRef<void(const UPCGManagedResource*)> InFunction) const;

	/** Will scan the managed resources to check if any resource manage one of the objects. */
	PCG_API bool IsAnyObjectManagedByResource(const TArrayView<const UObject*> InObjects) const;

	/** Output retained from the last generation. Distinct from the per-pin data exchanged between generation grids. */
	const FPCGDataCollection& GetGeneratedGraphOutput() const { return GeneratedGraphOutput; }

	/** Return if we are currently generating the graph for this component */
	bool IsGenerating() const { return CurrentGenerationTask != InvalidPCGTaskId; }
	bool IsCleaningUp() const { return CurrentCleanupTask != InvalidPCGTaskId; }

	/** Return if this component was already generated when it was loaded */
	bool IsGeneratedOffline() const { return bGeneratedOffline; }

	/** Returns task ids to do internal chaining */
	FPCGTaskId GetGenerationTaskId() const { return CurrentGenerationTask; }
	FPCGTaskId GetCleanupTaskId() const { return CurrentCleanupTask; }

	/** Whether a source about to read this component's retained output should schedule its generation first. By default missing content is intentionally absent. */
	virtual bool ShouldGenerateForDependentSource() const { return false; }

	// Partitioned execution: an original component dispatches its generation to local components hosted by partition actors, one per grid cell.

	/** Whether this component dispatches its generation to local components. Leaves decide the policy; a component on a partition actor never is. */
	virtual bool IsPartitioned() const { return false; }

	/** Whether this component could be partitioned at all: components hosted by a partition actor cannot. */
	PCG_API bool CanPartition() const;

	/** Whether the partition policy no longer matches the path, partitioned or not, this component is registered on; a graph owning the policy can change it. */
	PCG_API bool HasPartitionStateChanged() const;

	/**
	 * Moves this component to the path its partition policy now requires, the way a change of the partition flag does on the legacy component:
	 * the content generated on this component is released, the re-registration creates or removes the local components, and what was
	 * generated regenerates. Independent of the refresh, as the flag change is.
	 */
	PCG_API void ApplyPartitionStateChange();

	/** Whether this component is the local component of a partition actor. */
	UFUNCTION()
	bool IsLocalComponent() const { return bIsComponentLocal; }

	/** Called by the partition actor hosting this component. */
	void MarkAsLocalComponent() { bIsComponentLocal = true; }

	/** The original component of a local component; this component otherwise. */
	PCG_API UPCGComponentBase* GetOriginalComponentBase() const;

	/** Self data of the original component, cached for the duration of this component's execution; the own self data when not local. */
	PCG_API UPCGData* GetOriginalSelfData() const;

	/** Visits the local components this component dispatches to; none unless partitioned. */
	PCG_API void ForEachLocalComponent(TFunctionRef<void(UPCGComponentBase*)> InFunc);

	/**
	 * Copies the state a local component shares with its original and dirties changed content. Leaf policy is copied before assigning the
	 * graph, whose notifications can synchronously request a refresh; leaf finalization runs after the parameter overrides are copied.
	 */
	PCG_API void SynchronizeFromOriginal(const UPCGComponentBase* InOriginalComponent);

	uint32 GetGenerationGridSize() const { return GenerationGridSize; }
	void SetGenerationGridSize(uint32 InGenerationGridSize) { GenerationGridSize = InGenerationGridSize; }

	/** Whether the graph partitions on a 2D grid. */
	PCG_API bool Use2DGrid() const;

	/** Grid descriptor of the partition actors this component maps to for the given grid size. A local component serves its partition actor's. */
	PCG_API FPCGGridDescriptor GetGridDescriptor(uint32 InGridSize) const;

	/** Store data with a resource key that identifies the pin, for the edges crossing execution grids. */
	PCG_API void StoreOutputDataForPin(const FString& InResourceKey, const FPCGDataCollection& InData);

	/** Lookup data using a resource key that identifies the pin. */
	PCG_API const FPCGDataCollection* RetrieveOutputDataForPin(const FString& InResourceKey);

	/** Clear any data stored for any pins. */
	PCG_API void ClearPerPinGeneratedOutput();
	
	/** To be overridden on the child class for World-space grid translation for aligning partitioned generation with other grids, such as landscape components.*/
	PCG_API virtual FVector GetGridCellOffset() const;

	/**
	 * Moves the generated resources that meet the params to the target actor, spawned from the template class when the params name none,
	 * clearing their link to this component. Returns the actor that received the resources, null when nothing moved.
	 */
	PCG_API AActor* ClearPCGLink(const FPCGMoveResourceParams& InParams);

	/** Cleans up the generation and deletes the actors and components tagged as generated by PCG on the owner that no PCG component manages. */
	PCG_API void CleanupAndPurgeUnlinkedResources(const TArray<FPCGTaskId>& InDependencies);

	/** Whether the generated content is preview content: transient, and replaced by the persistent result on save. */
	bool IsInPreviewMode() const { return CurrentEditingMode == EPCGEditorDirtyMode::Preview; }

	/** Records the editing modes without touching the generated content; ChangeTransientState applies them. */
	PCG_API void SetEditingMode(EPCGEditorDirtyMode InEditingMode, EPCGEditorDirtyMode InSerializedEditingMode);

	EPCGEditorDirtyMode GetEditingMode() const { return CurrentEditingMode; }
	EPCGEditorDirtyMode GetSerializedEditingMode() const { return SerializedEditingMode; }

#if WITH_EDITOR
	/**
	 * Applies the editing mode to the generated content. Runs outside of the transaction buffer: an undo restores the editing mode
	 * and the component reapplies it, rather than replaying the package changes made here.
	 */
	PCG_API void ChangeTransientState(EPCGEditorDirtyMode NewEditingMode);

	/** Get execution stack information. */
	PCG_API bool GetStackContext(FPCGStackContext& OutStackContext) const;

	/** Used to preserve generated content when unregistering due to unloading. */
	bool WasUnregisteredThroughUnloading() const
	{
		return bUnregisteredThroughUnloading;
	}

	/** Schedules a refresh of the component. If bCancelExistingRefresh is true, any existing refresh is cancelled and a new one is scheduled. */
	PCG_API void Refresh(EPCGChangeType ChangeType = EPCGChangeType::None, bool bCancelExistingRefresh = false);

	/** Runs the scheduled refresh: re-registers the component and regenerates it when its generated content is stale. */
	PCG_API virtual void OnRefresh(bool bForceRefresh);

	bool IsRefreshInProgress() const { return CurrentRefreshTask != InvalidPCGTaskId; }

	/** Marks the generated content stale, invalidates leaf caches, then optionally forwards to local sources. */
	PCG_API virtual void DirtyGenerated(EPCGComponentDirtyFlag DirtyFlag = EPCGComponentDirtyFlag::None, bool bDispatchToLocalSources = true);

	/** Marks the current generation as executing rather than scheduled: a refresh then has to cancel it. */
	PCG_API virtual void StartGenerationInProgress();
	void StopGenerationInProgress() { bGenerationInProgress = false; }
	bool IsGenerationInProgress() const { return bGenerationInProgress; }

	/** To be called by an element to notify the component that this settings have a dynamic dependency. */
	PCG_API void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling);

	/** To be called to notify the component that this list of keys have a dynamic dependency. */
	PCG_API void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings);

	/** For duration of the current/next generation, any change triggers from this change origin will be discarded. */
	PCG_API void StartIgnoringChangeOriginDuringGeneration(const UObject* InChangeOriginToIgnore);
	PCG_API void StartIgnoringChangeOriginsDuringGeneration(const TArrayView<const UObject*> InChangeOriginsToIgnore);

	PCG_API void StopIgnoringChangeOriginDuringGeneration(const UObject* InChangeOriginToIgnore);
	PCG_API void StopIgnoringChangeOriginsDuringGeneration(const TArrayView<const UObject*> InChangeOriginsToIgnore);

	PCG_API bool IsIgnoringChangeOrigin(const UObject* InChangeOrigin) const;
	PCG_API bool IsIgnoringAnyChangeOrigins(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound) const;
	PCG_API bool IsIgnoringAnyChangeOrigins(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound, EPCGIgnoreChangeOriginReason& OutReason) const;
	PCG_API void ResetIgnoredChangeOrigins(bool bLogIfAnyPresent);
#endif // WITH_EDITOR

	// Allow for the function to be defined outside of editor, so it's lighter at the calling site and will just call the InFunc.
	// Note that this will mark the original component.
	template <typename Func>
	void IgnoreChangeOriginsDuringGenerationWithScope(const TArrayView<const UObject*> InChangeOriginsToIgnore, Func InFunc)
	{
#if WITH_EDITOR
		UPCGComponentBase* OriginalComponent = Cast<UPCGComponentBase>(GetExecutionState().GetOriginalSource());
		check(OriginalComponent);

		OriginalComponent->StartIgnoringChangeOriginsDuringGeneration(InChangeOriginsToIgnore);

		ON_SCOPE_EXIT
		{
			OriginalComponent->StopIgnoringChangeOriginsDuringGeneration(InChangeOriginsToIgnore);
		};
#endif // WITH_EDITOR

		InFunc();
	}

	template <typename Func>
	void IgnoreChangeOriginDuringGenerationWithScope(const UObject* InChangeOriginToIgnore, Func InFunc)
	{
		IgnoreChangeOriginsDuringGenerationWithScope(TArrayView<const UObject*>(&InChangeOriginToIgnore, 1), std::move(InFunc));
	}

	/** Called during execution if one or more procedural ISM components are in use. */
	void NotifyProceduralInstancesInUse() { bProceduralInstancesInUse = true; }

	/** Whether this component created one or more procedural ISM components when last generated. */
	bool AreProceduralInstancesInUse() const { return bProceduralInstancesInUse; }

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (DisplayPriority = 600))
	int32 Seed = 42;

	/** Flag to indicate whether this component has run in the editor. Note that for partitionable actors, this will always be false. */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = Debug, NonTransactional, meta = (NoResetToDefault, DisplayPriority=200))
	bool bGenerated = false;

#if WITH_EDITORONLY_DATA
	/** Even if the graph has external dependencies, the component won't react to them. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Editing Settings", meta = (DisplayPriority = 450))
	bool bOnlyTrackItself = false;

	/** Tracking priority used to solve tracking dependencies between PCG Components. By default object path is used to create a default priority (order) but overriding this value gives control to the user. (smaller value is higher priority) */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category= "Editing Settings", meta = (DisplayPriority = 452, ClampMin="-10000.0", ClampMax="10000.0", UIMin="-10000.0", UIMax="10000.0", Delta="1"))
	double TrackingPriority = 0;

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Transient, Category = Debug, meta = (NoResetToDefault, DisplayPriority="100"))
	bool bDirtyGenerated = false;
#endif // WITH_EDITORONLY_DATA

#if PCG_PROFILING_ENABLED
	mutable PCGUtils::FExtraCapture ExtraCapture;
#endif // PCG_PROFILING_ENABLED

protected:
	PCG_API UPCGComponentBase(const FObjectInitializer& InObjectInitializer);

	//~Begin UActorComponent interface
	PCG_API virtual TStructOnScope<FActorComponentInstanceData> GetComponentInstanceData() const override;
	//~End UActorComponent interface

	/** Runs after resource teardown and before subsystem unregister. The base removes the local component's original relationship. */
	PCG_API virtual void OnComponentDestroyedBeforeUnregister();

	/**
	 * Copies leaf policy before graph assignment can notify observers. Returns whether the generated content changed and widens
	 * InOutDirtyFlag accordingly. Graph-dependent leaf state belongs in FinalizeSynchronizationFromOriginal.
	 */
	virtual bool SynchronizeLeafStateFromOriginal(const UPCGComponentBase* InOriginalComponent, EPCGComponentDirtyFlag& InOutDirtyFlag) { return false; }

	/** Finalizes graph-dependent leaf state after graph and parameter synchronization. Returns whether the generated content changed. */
	virtual bool FinalizeSynchronizationFromOriginal(const UPCGComponentBase* InOriginalComponent)
	{
		return false;
	}

	/** Hash a game world matches partition actors with, in place of the data layer and HLOD assignments the editor compares. */
	virtual uint32 GetRuntimeGridDescriptorHash() const { return 0; }

	/** Builds the grid descriptor; bIgnoreRuntimeHash describes the editor assignments even in a game world, to compute the hash they serialize to. */
	PCG_API FPCGGridDescriptor MakeGridDescriptor(uint32 InGridSize, bool bIgnoreRuntimeHash) const;

	/** Called once Clear PCG Link is done, with the actor that received the resources. */
	virtual void OnPCGLinkCleared(AActor* InNewActor) {}

	/** Moves the resources that meet the params to the target actor, or to a child actor spawned under it. Returns whether anything moved. */
	PCG_API bool MoveResourcesToNewActor(const FPCGMoveResourceParams& InParams, bool bCreateChild);

	/** Deletes the actors attached to InActor and the components on it that are tagged as generated by PCG but managed by none of its PCG components. */
	static PCG_API void PurgeUnlinkedResources(const AActor* InActor);

#if WITH_EDITOR
	PCG_API virtual TSharedPtr<ITransactionObjectAnnotation> FactoryTransactionAnnotation(const ETransactionAnnotationCreationMode InCreationMode) const override;

	/** Restores resources from older asset formats before applying the loaded editing mode. */
	virtual void MigrateDeprecatedManagedResources()
	{
	}

	/** Whether the user may change the editing mode; a leaf policy may impose one. Edit condition of CurrentEditingMode. */
	UFUNCTION()
	virtual bool CanEditEditingMode() const { return true; }

	/** Editing mode to run with after a load. The serialized one unless a leaf policy forces another. */
	virtual EPCGEditorDirtyMode ResolveEditingModeOnLoad() const { return SerializedEditingMode; }

	/**
	 * Leaf reaction once the generated content took the new editing mode. The default dirties the package when the content changed and makes a
	 * preview local component transient, so that its partition actor does not save it. Local propagation follows this callback's return.
	 */
	PCG_API virtual void OnTransientStateChanged(EPCGEditorDirtyMode NewEditingMode, bool bGeneratedContentChanged);

	/** Invalidates leaf caches after this component is marked dirty and before any local component is notified. */
	virtual void InvalidateCachedData(EPCGComponentDirtyFlag DirtyFlag)
	{
	}

	/** Warns when the graph reads input-node pins that the default input element leaves empty. */
	PCG_API void LogImplicitInputUsage() const;

	/** Reapplies leaf-owned state restored by the undo, before the shared tracking update and refresh. */
	virtual void RestoreStateAfterUndo() {}

	/** Applies component-specific refresh behavior and side effects. Only Continue proceeds to shared scheduling. */
	virtual EPCGRefreshRequestResult ProcessRefreshRequest(EPCGChangeType ChangeType)
	{
		return EPCGRefreshRequestResult::Continue;
	}

	/** Reaction to a property change, once the component is known to have survived the edit (a construction script may have replaced it). */
	PCG_API virtual void OnEditorPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent);

	/** Keys tracked on top of the graph's, with the settings tracking them. Only consulted while there is a graph. */
	virtual void AppendTrackedKeys(FPCGSelectionKeyToSettingsMap& InOutKeysToSettings) const {}

	/** Leaf policy discarding change origins regardless of the generation scopes. */
	virtual bool IsChangeOriginIgnoredByPolicy(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound, EPCGIgnoreChangeOriginReason& OutReason) const { return false; }

	/** Recomputes the statically tracked keys from the graph. Returns true if something changed in the tracking. */
	PCG_API bool UpdateTrackingCache(TArray<FPCGSelectionKey>* OptionalChangedKeys = nullptr);

	/** Recomputes the statically tracked keys and pushes the changed ones to the subsystem. */
	PCG_API void UpdateTracking();

	/** Merges the keys registered during the execution into the dynamically tracked ones and pushes the changes to the subsystem. */
	PCG_API void UpdateDynamicTracking();

	/** Schedules OnRefresh on the executor. */
	PCG_API FPCGTaskId ScheduleRefreshTask(bool bForceRefresh);

	/**
	 * Bounds the tracking treats as changed by the generation that just completed: this component's total bounds, which a local also adds to
	 * its original's. Unset when the whole bounds have to be used.
	 */
	PCG_API TOptional<FBox> UpdateLocalChangedBounds();

	PCG_API void ResetLocalChangedBounds();
#endif

	/** Reacts to a change of the assigned graph: in editor, updates the tracking, dirties and refreshes (or cleans up when the graph is gone). */
	PCG_API virtual void OnGraphChanged(UPCGGraphInterface* InGraph, EPCGChangeType ChangeType);

	/** Runtime and PIE reaction to a non-trivial graph change. Note that most of tracking changes are disabled at runtime (no Editor callbacks), so this will only catch a very small subset of changes (such as when the graph reference on the component is changed). */
	virtual void OnGraphChangedAtRuntime(bool bHasGraph, EPCGChangeType ChangeType) {}

	/**
	 * A construction-script re-run recreates the component and reapplies its instance data; the content generated by the replaced
	 * instance is carried over rather than regenerated. Returns the instance the subsystem recorded as replaced by this component,
	 * consuming the record, or InFallback when there is none.
	 */
	PCG_API const UPCGComponentBase* FindConstructionScriptSourceComponent(const UPCGComponentBase* InFallback) const;

	/** Inherits the replaced instance's generated content and source data, rebinds graph callbacks and takes its place in the subsystem. */
	PCG_API void CompleteReconstruction(const UPCGComponentBase* InConstructionSourceComponent);

#if WITH_EDITOR
	/** Restores forward-only editor state before reconstruction invokes policy or resource callbacks. Call before CompleteReconstruction. */
	PCG_API void RestoreConstructionScriptEditorState(const UPCGComponentBase* InConstructionSourceComponent);

	PCG_API bool IsOwnedByEditorPreviewActor() const;

	/** Rebinds this component to its graph instance's change notifications, dropping any stale binding first. */
	PCG_API void BindGraphInstanceCallbacks();

	/** Flags the loaded resources as preview content that must survive unchanged until the component leaves preview mode. */
	PCG_API void MarkResourcesAsTransientOnLoad();

	/**
	 * Applies the editing mode to the managed resources and the retained preview output. Returns whether the package needs dirtying.
	 * Callers suppress the transaction buffer: undo replays the editing-mode change itself rather than the package changes made here.
	 */
	PCG_API bool ChangeGeneratedContentTransientState(EPCGEditorDirtyMode NewEditingMode);
#endif

	PCG_API void OnManagedResourceAdded(UPCGManagedResource* InResource);
	PCG_API void CleanupUnusedManagedResources();

	/** Called as part of the RerunConstructionScript, just takes resources as-is, assumes current state is empty + the resources have been retargeted if needed */
	PCG_API void SetManagedResources(const TArray<TObjectPtr<UPCGManagedResource>>& Resources);

	/**
	 * Takes ownership of one generated data item so it can be retained in GeneratedGraphOutput: steals it when safe, duplicates it otherwise,
	 * then flattens it and re-outers it to this component. Returns false if the data could not be retained.
	 */
	PCG_API bool RetainGeneratedOutputData(FPCGTaggedData& InOutTaggedData, FPCGContext* Context);

	/** Releases the retained graph output; component-owned data is re-outered to the transient package. */
	PCG_API void ClearGraphGeneratedOutput(bool bClearLoadedPreviewData = false);

	// Execution mechanics shared by the actor components. Eligibility, dispatch to local sources and input delivery are decided by the policy seams below.

	/** Validates the operational state, records the task returned by ScheduleGenerationTasks and notifies the start of the generation. */
	PCG_API FPCGTaskId ScheduleGeneration(bool bForce, uint32 Grid, const TArray<FPCGTaskId>& InDependencies);

	/** Records the task returned by ScheduleCleanupTasks when there is something to clean up. */
	PCG_API FPCGTaskId ScheduleCleanup(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies);

	/** Cancels generation immediately and releases the resources without scheduling anything, forwarding to the local components when asked. */
	PCG_API void CleanupImmediate(bool bReleaseManagedResources, bool bCleanupLocalSources = false);

	/** Schedules this component's graph. Returns InvalidTask when nothing was scheduled. */
	PCG_API FPCGTaskId CreateGenerateTask(const TArray<FPCGTaskId>& InDependencies);

	/** Schedules the release of this component's resources. Returns InvalidTask when there is nothing to clean up. */
	PCG_API FPCGTaskId CreateCleanupTask(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies);

	/** Schedules PostProcessGraph after the graph task and the local source tasks. Aborts the generation when neither was scheduled. */
	PCG_API FPCGTaskId ScheduleGenerationCompletion(FPCGTaskId InGraphTask, const TArray<FPCGTaskId>& InLocalSourceTasks);

	/** Runs PostCleanupGraph once the cleanup tasks are done, immediately when there are none. */
	PCG_API FPCGTaskId ScheduleCleanupCompletion(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InCleanupTasks);

	PCG_API virtual void PostProcessGraph(const FBox& InNewBounds, FPCGContext* InContext);
	PCG_API virtual void PostCleanupGraph(bool bReleaseManagedResources);
	PCG_API virtual void OnProcessGraphAborted(bool bQuiet = false, bool bCleanupUnusedResources = true);

	/** Forgets the refresh and cleanup tasks the executor cancelled while no generation was scheduled, so that they can be scheduled again. */
	void OnPendingTasksCancelled();

	PCG_API void BeginPostProcessGraph(const FBox& InNewBounds);
	/** Retains information from the generated output. */
	PCG_API void RetainGeneratedOutput(FPCGContext* InContext);
	PCG_API void AbortExecution(bool bQuiet, bool bCleanupUnusedResources);
	PCG_API void NotifyGenerationDone(EPCGGenerationStatus InStatus);
#if WITH_EDITOR
	PCG_API void BroadcastGeneratedOutputChanged(bool bHadGeneratedOutputBefore);
#endif

	// Generation/Cleanup delegates to child classes to validate if a generation/cleanup is possible.

	/** Generation eligibility. The default only refuses a component that is already generated and not forced. */
	PCG_API virtual FPCGTaskId RequestGeneration(const IPCGGraphExecutionState::FGenerateParams& InGenerateParams);
	PCG_API virtual FPCGTaskId RequestCleanup(const IPCGGraphExecutionState::FCleanupParams& InCleanupParams);

	/** Schedules accepted requests through the subsystem, which includes local components when partitioned. */
	PCG_API virtual FPCGTaskId ScheduleGenerationTasks(bool bForce, uint32 Grid, const TArray<FPCGTaskId>& InDependencies);
	PCG_API virtual FPCGTaskId ScheduleCleanupTasks(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies);

	/** Whether a cleanup must be scheduled even when this component holds nothing, to reach the local components it maps to. */
	PCG_API bool HasLocalSourcesToCleanup() const;

	/** Element feeding the graph's input node. The default provides no input and warns when the graph reads those pins; graph parameters come from the pre-graph task regardless. */
	PCG_API virtual FPCGElementPtr CreateInputElement() const;

	/** Game-thread preparation run by the pre-graph task before any element executes. */
	PCG_API virtual void ExecutePreGraph(FPCGContext* InContext);

	/** Called once a generation request is accepted, after the subsystem was notified. */
	virtual void OnGenerationStarted() {}

	/** Reset when a generation is scheduled; the execution reports its own usage. */
	void ClearProceduralInstancesInUse() { bProceduralInstancesInUse = false; }

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = Settings, Instanced, meta = (NoResetToDefault, DisplayPriority = 100))
	TObjectPtr<UPCGGraphInstance> GraphInstance;

	UPROPERTY()
	FPCGManagedResourceContainer ManagedResourceContainer;

	mutable FTransactionallySafeCriticalSection GeneratedResourcesLock;

	UPROPERTY(VisibleInstanceOnly, Category = Debug, meta = (DisplayPriority=500))
	FBox LastGeneratedBounds = FBox(EForceInit::ForceInit);

	UPROPERTY(VisibleInstanceOnly, Category = Debug, meta = (DisplayPriority=600))
	FPCGDataCollection GeneratedGraphOutput;

#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	FPCGDataCollection LoadedPreviewGeneratedGraphOutput;
#endif // WITH_EDITORONLY_DATA

	/** Generalized storage for the execution source (ex. tool data, runtime gen data, manual overrides, etc.) */
	UPROPERTY()
	FPCGSourceDataContainer SourceDataContainer;

	/** Current editing mode that depends on the serialized editing mode and loading. A component managed by the runtime generation system behaves as Preview. */
	UPROPERTY(Transient, EditAnywhere, Category = "Editing Settings", meta = (DisplayName = "Editing Mode", EditCondition = "CanEditEditingMode()", DisplayPriority = 300))
	EPCGEditorDirtyMode CurrentEditingMode = EPCGEditorDirtyMode::Normal;

	UPROPERTY(VisibleAnywhere, Category = "Editing Settings", meta = (NoResetToDefault, DisplayPriority = 300))
	EPCGEditorDirtyMode SerializedEditingMode = EPCGEditorDirtyMode::Normal;

	/** Grid the component executes on: the partition actor's for a local component, unbounded otherwise. */
	UPROPERTY(Transient, VisibleAnywhere, Category = Debug, meta = (DisplayPriority=300))
	uint32 GenerationGridSize = PCGHiGenGrid::UnboundedGridSize();

#if PCG_PROFILING_ENABLED
	FPCGGraphExecutionInspection ExecutionInspection;
#endif // PCG_PROFILING_ENABLED

	FPCGTaskId CurrentGenerationTask = InvalidPCGTaskId;
	FPCGTaskId CurrentCleanupTask = InvalidPCGTaskId;

	/** Whether this component was already generated when it was loaded. */
	bool bGeneratedOffline = false;

#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient, VisibleInstanceOnly, Category = Debug, meta = (DisplayPriority=400))
	bool bGenerationInProgress = false;

	FPCGChangeTracker ChangeTracker;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	FPCGTaskId CurrentRefreshTask = InvalidPCGTaskId;

	bool bWasGeneratedThisSession = false;
	bool bPendingGenerationGridChange = false;
#endif // WITH_EDITOR

private:
	/** Whether procedural ISM components were used/generated in the last execution. */
	UPROPERTY()
	bool bProceduralInstancesInUse = false;

	UPROPERTY(VisibleAnywhere, Transient, Category = Debug, meta = (EditCondition = false, EditConditionHides))
	bool bIsComponentLocal = false;

	/** If any graph edges cross execution grid sizes, data on the edge is stored / retrieved from this map. */
	UPROPERTY(Transient, NonTransactional, VisibleAnywhere, Category = Debug, meta = (DisplayPriority=700))
	TMap<FString, FPCGDataCollection> PerPinGeneratedOutput;

	mutable FTransactionallySafeRWLock PerPinGeneratedOutputLock;

#if WITH_EDITORONLY_DATA
	/** Accumulated bounds of the local generations, so that a partitioned component depending on this one only refreshes what changed. */
	UPROPERTY(Transient)
	FBox LocalChangedBounds = FBox(EForceInit::ForceInit);

	mutable PCG::FLock LocalChangedBoundsLock;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	FBox LastGeneratedBoundsPriorToUndo = FBox(EForceInit::ForceInit);

	/** Compared with the editing mode the undo restored, to reapply the transient state. */
	EPCGEditorDirtyMode LastEditingModePriorToUndo = EPCGEditorDirtyMode::Normal;

	/** Track if component was unregistered while in an unloading scope. */
	bool bUnregisteredThroughUnloading = false;

	/**
	 * The tracking system will not trigger a generation on this component for these change origins. Populated within the scope
	 * of an element. Entries removed when counter is decremented to 0, so empty map means no active ignores.
	 */
	TMap<TObjectKey<UObject>, int32> IgnoredChangeOriginsToCounters;
	mutable FTransactionallySafeRWLock IgnoredChangeOriginsLock;
#endif // WITH_EDITOR
};

USTRUCT()
struct FPCGTrackedKeyInstanceData
{
	GENERATED_BODY();

	UPROPERTY()
	FPCGSelectionKey SelectionKey;

	UPROPERTY()
	TSoftObjectPtr<const UPCGSettings> Settings;

	UPROPERTY()
	bool bValue = false;
};

/**
 * Carries the component state that reflection does not copy across a construction-script re-run, and hands the replaced instance's
 * generated content over to the new one. Leaves add their own state through the hooks.
 */
USTRUCT()
struct FPCGComponentBaseInstanceData : public FActorComponentInstanceData
{
	GENERATED_BODY()

	FPCGComponentBaseInstanceData() = default;
	PCG_API explicit FPCGComponentBaseInstanceData(const UPCGComponentBase* InSourceComponent);

protected:
	//~Begin FActorComponentInstanceData interface
	virtual bool ContainsData() const override { return true; }
	PCG_API virtual void ApplyToComponent(UActorComponent* Component, const ECacheApplyPhase CacheApplyPhase) override;
	PCG_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	//~End FActorComponentInstanceData interface

	/** Reapplies leaf state before the shared reconstruction, which reads it when the subsystem remaps the component. */
	virtual void RestoreLeafStateBeforeReconstruction(UPCGComponentBase* InComponent) {}

	/** Leaf reaction once the shared reconstruction is done, before the refresh. */
	virtual void FinalizeLeafStateAfterReconstruction(UPCGComponentBase* InComponent) {}

	/** The replaced instance on a regular edit, the annotated instance during undo/redo. */
	UPROPERTY()
	TObjectPtr<const UPCGComponentBase> SourceComponent;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	bool bGeneratedOffline = false;

	UPROPERTY()
	EPCGEditorDirtyMode CurrentEditingMode = EPCGEditorDirtyMode::Normal;

	// The tracked keys are stored as arrays to avoid custom serialization.
	UPROPERTY()
	TArray<FPCGTrackedKeyInstanceData> DynamicallyTrackedKeysToSettings;

	UPROPERTY()
	TArray<FPCGTrackedKeyInstanceData> StaticallyTrackedKeysToSettings;
#endif // WITH_EDITORONLY_DATA
};
