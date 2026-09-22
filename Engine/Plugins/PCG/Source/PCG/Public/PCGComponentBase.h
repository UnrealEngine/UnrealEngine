// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGData.h"
#include "PCGGraphExecutionInspection.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResourceContainer.h"
#include "Graph/PCGSourceDataContainer.h"
#include "Utils/PCGExtraCapture.h"

#include "Components/ActorComponent.h"
#include "Misc/TransactionallySafeCriticalSection.h"

#include "PCGComponentBase.generated.h"

class FObjectInitializer;
class UPCGGraph;
class UPCGGraphInstance;
class UPCGManagedResource;
class UPCGSubsystem;
struct FPCGContext;
struct FPCGStackContext;

/**
 * Actor-component host for PCG execution sources.
 */
UCLASS(Abstract, MinimalAPI)
class UPCGComponentBase : public UActorComponent, public IPCGGraphExecutionSource
{
	GENERATED_BODY()

public:
	/** Subclasses must supply both overloads; the base does not allocate an execution state. */
	virtual IPCGGraphExecutionState& GetExecutionState() override PURE_VIRTUAL(UPCGComponentBase::GetExecutionState, UE_ASSUME(false););
	virtual const IPCGGraphExecutionState& GetExecutionState() const override PURE_VIRTUAL(UPCGComponentBase::GetExecutionState, UE_ASSUME(false););

#if WITH_EDITOR
	static PCG_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
#endif

	/**
	 * Returns the underlying PCG Graph for this component.
	 * Note that this is not the Graph Instance on the PCG Component, but the PCG Graph asset at the top of the instance hierarchy.
	 * If it is needed to set Graph Parameters on the component, use the GraphInstance.
	 */
	PCG_API UPCGGraph* GetGraph() const;

	UPCGGraphInstance* GetGraphInstance() const { return GraphInstance; }

	PCG_API UPCGSubsystem* GetSubsystem() const;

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

#if WITH_EDITOR
	/** Get execution stack information. */
	PCG_API bool GetStackContext(FPCGStackContext& OutStackContext) const;
#endif // WITH_EDITOR

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (DisplayPriority = 600))
	int32 Seed = 42;

	/** Flag to indicate whether this component has run in the editor. Note that for partitionable actors, this will always be false. */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = Debug, NonTransactional, meta = (NoResetToDefault, DisplayPriority=200))
	bool bGenerated = false;

#if PCG_PROFILING_ENABLED
	mutable PCGUtils::FExtraCapture ExtraCapture;
#endif // PCG_PROFILING_ENABLED

protected:
	PCG_API UPCGComponentBase(const FObjectInitializer& InObjectInitializer);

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

#if PCG_PROFILING_ENABLED
	FPCGGraphExecutionInspection ExecutionInspection;
#endif // PCG_PROFILING_ENABLED

	FPCGTaskId CurrentGenerationTask = InvalidPCGTaskId;
	FPCGTaskId CurrentCleanupTask = InvalidPCGTaskId;

	/** Whether this component was already generated when it was loaded. */
	bool bGeneratedOffline = false;

#if WITH_EDITOR
	bool bWasGeneratedThisSession = false;
#endif // WITH_EDITOR
};
