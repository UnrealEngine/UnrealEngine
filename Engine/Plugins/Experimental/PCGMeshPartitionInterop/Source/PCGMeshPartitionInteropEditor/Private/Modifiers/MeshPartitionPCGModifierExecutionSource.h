// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGData.h"
#include "PCGGraphExecutionInspection.h"
#include "PCGGraphExecutionStateInterface.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

#include "MeshPartitionPCGModifierExecutionSource.generated.h"

class UPCGGraph;
class UPCGGraphInstance;
class UPCGGraphInterface;

namespace UE::MeshPartition
{
class UPCGModifierExecutionSource;

/** Execution state of a UPCGModifierExecutionSource. */
class FPCGModifierExecutionState : public IPCGGraphExecutionState
{
public:
	explicit FPCGModifierExecutionState(UPCGModifierExecutionSource* InSource) : Source(InSource) {}

	//~ Begin IPCGGraphExecutionState
	virtual UPCGData* GetSelfData() const override { return nullptr; }
	virtual int32 GetSeed() const override;
	virtual FString GetDebugName() const override;
	virtual UWorld* GetWorld() const override { return nullptr; }
	virtual bool HasAuthority() const override { return false; }
	virtual FTransform GetTransform() const override { return FTransform::Identity; }
	virtual FBox GetBounds() const override { return FBox(-FVector::One(), FVector::One()); }
	virtual UPCGGraph* GetGraph() const override;
	virtual UPCGGraphInstance* GetGraphInstance() const override;
	virtual void Cancel() override;
	virtual void OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources) override;
	virtual bool IsGenerating() const override;
	virtual bool IsGenerated() const override;
	virtual FPCGTaskId Generate(const FGenerateParams& InGenerateParams) override;
	virtual IPCGGraphExecutionSource* GetOriginalSource() const override;

#if PCG_PROFILING_ENABLED
	virtual const PCGUtils::FExtraCapture& GetExtraCapture() const override;
	virtual PCGUtils::FExtraCapture& GetExtraCapture() override;
	virtual const FPCGGraphExecutionInspection& GetInspection() const override;
	virtual FPCGGraphExecutionInspection& GetInspection() override;
#endif // PCG_PROFILING_ENABLED

#if WITH_EDITOR
	// No dynamic tracking, the modifier handles its own change tracking.
	virtual void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling) override {}
	virtual void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings) override {}
	virtual FPCGDynamicTrackingPriority GetDynamicTrackingPriority() const override { return FPCGDynamicTrackingPriority(); }
	virtual bool IsRefreshInProgress() const override { return IsGenerating(); }
	virtual bool WasGeneratedThisSession() const override;
#endif // WITH_EDITOR
	//~ End IPCGGraphExecutionState

private:
	UPCGModifierExecutionSource* Source = nullptr;
};

struct FPCGModifierExecutionParams
{
	int32 Seed = 42;

	/** Data forwarded to the graph input node. */
	FPCGDataCollection InputData;

	/** Called on the game thread with the graph output, before OnExecutionDone. Only called on successful completion. */
	TFunction<void(const FPCGDataCollection&)> OnOutput;

	/** Called exactly once on the game thread when the execution completes, is aborted, or fails to start. */
	TFunction<void(EPCGGenerationStatus)> OnExecutionDone;
};

/**
 * Execution source owned by a mesh partition modifier, used to run the modifier's PCG graph on provided input data and
 *  retrieve its output, without a PCG component or world. Multiple executions (e.g. one per section) can be in flight at
 *  the same time.
 */
UCLASS(Transient)
class UPCGModifierExecutionSource : public UObject, public IPCGGraphExecutionSource
{
	GENERATED_BODY()

	friend FPCGModifierExecutionState;

public:
	UPCGModifierExecutionSource();

	//~ Begin UObject
	virtual void BeginDestroy() override;
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	//~ End UObject

	//~ Begin IPCGGraphExecutionSource
	virtual IPCGGraphExecutionState& GetExecutionState() override { return *State; }
	virtual const IPCGGraphExecutionState& GetExecutionState() const override { return *State; }
	//~ End IPCGGraphExecutionSource

	void SetGraphInterface(UPCGGraphInterface* InGraphInterface);

	/**
	 * Schedules an execution of the graph on the PCG engine subsystem. Must be called on the game thread.
	 * Returns false if the execution could not be started, in which case OnExecutionDone has already been called.
	 */
	bool Execute(FPCGModifierExecutionParams&& InParams);

	/** Called when the PCG editor requests a regeneration, e.g. when this source is selected for inspection. */
	FSimpleDelegate OnRegenerateRequested;

private:
	struct FExecution
	{
		FPCGDataCollection InputData;
		TFunction<void(const FPCGDataCollection&)> OnOutput;
		TFunction<void(EPCGGenerationStatus)> OnExecutionDone;
		/** Whether inspection was enabled when the execution was scheduled, i.e. whether it records inspection data. */
		bool bInspected = false;
	};

	void FinishExecution(int32 InExecutionId, EPCGGenerationStatus InStatus, const FPCGDataCollection* InOutput, bool bNotifySubsystem = true);
	void FinishAllExecutions(EPCGGenerationStatus InStatus, bool bNotifySubsystem = true);

	TWeakObjectPtr<UPCGGraphInterface> GraphInterface;

	/** In-flight executions, only accessed on the game thread. */
	TMap<int32, FExecution> Executions;
	int32 NextExecutionId = 0;

	// #todo: There's a very narrow potential race condition with the seed here, since the modifier component
	// owns exactly one execution source. If there are pending executions, and the seed changes, the new
	// seed will immediately be pulled into those executions while still having the old modifier
	// cache keys which means potential non-determinism or cache poisoning. The solution to this problem
	// is tricky, because the intention behind having one execution source per component is for the debug
	// object inspector to treat each modifier as a single object (and to be able to more easily manage the
	// lifetimes of the debug inspection state), but single execution sources share these properties
	// which cannot be latched at the time the graph is scheduled.
	// Another example where this could break is if we would introduce a bounds property to feed GetBounds.
	// if the modifier bounds would change in the same way as the seed we could read the wrong value.
	// In normal flows, changes to the modifier seed would cause all pending _preview_ builds to be completely
	// thrown away and new executions would have a new cache key. However, if this would happen exactly while
	// a user is starting up a tool target, or a pcg mesh partition query was building, it could see half the result
	// with seed A and half the graph with seed B.
	std::atomic<int32> Seed = 42;

	std::atomic<int32> NumExecutions = 0;
	std::atomic<bool> bGenerated = false;

	/**
	 * Whether the last completed execution recorded inspection data, which the PCG editor queries (through WasGeneratedThisSession)
	 *  to decide whether it needs to enable inspection and request a regeneration. Only accessed on the game thread.
	 */
	bool bLastCompletedExecutionInspected = false;

	TUniquePtr<FPCGModifierExecutionState> State;

#if PCG_PROFILING_ENABLED
	PCGUtils::FExtraCapture ExtraCapture;
	FPCGGraphExecutionInspection Inspection;
#endif // PCG_PROFILING_ENABLED
};
}
