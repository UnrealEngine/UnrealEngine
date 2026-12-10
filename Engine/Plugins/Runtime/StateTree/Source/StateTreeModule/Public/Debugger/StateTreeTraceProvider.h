// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_STATETREE_TRACE_DEBUGGER

#include "IStateTreeTraceProvider.h"
#include "Common/ProviderLock.h"
#include "Model/PointTimeline.h"
#include "StateTreeIndexTypes.h"
#include "UObject/StrongObjectPtr.h"

namespace TraceServices
{
	class IAnalysisSession;
	extern thread_local FProviderLock::FThreadLocalState GStateTreeProviderLockState;
}
class UStateTree;
struct FStateTreeInstanceDebugId;
namespace UE::StateTreeDebugger { struct FInstanceDescriptor; }

class FStateTreeTraceProvider : public IStateTreeTraceProvider, public IEditableStateTreeTraceProvider
{
public:
	STATETREEMODULE_API static FName ProviderName;

	/**
	 * Loads the assets the session reports as unresolved and resolves them,
	 * which replays the events held for their instances.
	 * Game thread only, since it loads objects and takes the provider edit lock.
	 * Every consumer that reads this provider on a tick should call it, since held events are only released by a resolve.
	 * @return The provider resolve generation after the attempt, or 0 when the session has no StateTree provider.
	 * A caller compares it with the value it saw last to learn that instances or events older than its last read became readable,
	 * whichever consumer did the resolve.
	 */
	STATETREEMODULE_API static uint32 LoadAndResolveUnresolvedAssets(const TraceServices::IAnalysisSession& InSession);

	explicit FStateTreeTraceProvider(TraceServices::IAnalysisSession& InSession);

	//~ IProvider (read lock)
	virtual void BeginRead() const override
	{
		Lock.BeginRead(TraceServices::GStateTreeProviderLockState);
	}
	virtual void EndRead() const override
	{
		Lock.EndRead(TraceServices::GStateTreeProviderLockState);
	}
	virtual void ReadAccessCheck() const override
	{
		Lock.ReadAccessCheck(TraceServices::GStateTreeProviderLockState);
	}

	//~ IEditableProvider (edit lock)
	virtual void BeginEdit() const override
	{
		Lock.BeginWrite(TraceServices::GStateTreeProviderLockState);
	}
	virtual void EndEdit() const override
	{
		Lock.EndWrite(TraceServices::GStateTreeProviderLockState);
	}
	virtual void EditAccessCheck() const override
	{
		Lock.WriteAccessCheck(TraceServices::GStateTreeProviderLockState);
	}
	
	void AppendEvent(FStateTreeInstanceDebugId InInstanceId, double InTime, const FStateTreeTraceEventVariantType& InEvent);
	void AppendInstanceEvent(
		const FStateTreeIndex16 AssetDebugId,
		const FStateTreeInstanceDebugId InInstanceId,
		const TCHAR* InInstanceName,
		double InTime,
		double InWorldRecordingTime,
		EStateTreeTraceEventType InEventType);

	void AppendAssetDebugId(const UStateTree* InStateTree, const FStateTreeIndex16 AssetDebugId);
	bool GetAssetFromDebugId(const FStateTreeIndex16 AssetDebugId, TWeakObjectPtr<const UStateTree>& WeakStateTree) const;
	bool GetAssetFromInstanceId(const FStateTreeInstanceDebugId InstanceId, TWeakObjectPtr<const UStateTree>& WeakStateTree) const;

	/**
	 * Appends the frame event for an instance, resolving the asset it runs,
	 * or buffers it while the instance waits for its asset.
	 */
	void AppendInstanceFrameEvent(FStateTreeInstanceDebugId InInstanceId, double InTime, double InWorldRecordingTime, FStateTreeIndex16 AssetDebugId);

	/**
	 * Appends the active states event for an instance, resolving each asset the states belong to,
	 * or buffers it while the instance waits for its asset.
	 */
	void AppendActiveStatesEvent(
		FStateTreeInstanceDebugId InInstanceId,
		double InTime,
		double InWorldRecordingTime,
		TArray<FStateTreeStateHandle>&& InActiveStates,
		TArray<uint16>&& InAssetDebugIds);

	/**
	 * Records an asset whose UStateTree was not loaded when its debug-id event was analyzed,
	 * so the game thread can load it and call ResolveAssets.
	 * Instances pushed for that asset in the meantime are held with their events until then.
	 * @return true if the asset is waiting for resolution.
	 */
	bool AppendUnresolvedAsset(FStateTreeIndex16 AssetDebugId, const FString& InObjectPath, uint32 InCompiledDataHash);

	//~ IEditableStateTreeTraceProvider interface
	virtual bool ResolveAssets(TConstArrayView<FStateTreeIndex16> AssetDebugIds) override;

protected:
	//~ IStateTreeDebuggerProvider interface
	virtual TSharedPtr<const UE::StateTreeDebugger::FInstanceDescriptor> GetInstanceDescriptor(const FStateTreeInstanceDebugId InstanceId) const override;
	virtual void GetInstances(TArray<const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>>& OutInstances) const override;
	virtual bool ReadTimelines(const FStateTreeInstanceDebugId InstanceId, TFunctionRef<void(const FStateTreeInstanceDebugId ProcessedInstanceId, const FEventsTimeline&)> Callback) const override;
	virtual bool ReadTimelines(const UStateTree& StateTree, TFunctionRef<void(const FStateTreeInstanceDebugId ProcessedInstanceId, const FEventsTimeline&)> Callback) const override;
	virtual void GetUnresolvedAssets(TArray<UE::StateTreeDebugger::FUnresolvedAsset>& OutUnresolvedAssets) const override;
	virtual uint32 GetResolveGeneration() const override;

private:
	TraceServices::IAnalysisSession& Session;
	mutable TraceServices::FProviderLock Lock;

	TMap<FStateTreeInstanceDebugId, uint32> InstanceIdToDebuggerEntryTimelines;

	/**
	 * Asset debug ids already reported as missing,
	 * so a recording referencing an unloaded asset warns once per asset instead of once per instance event.
	 */
	TSet<FStateTreeIndex16> ReportedMissingAssetDebugIds;
	TArray<TSharedRef<UE::StateTreeDebugger::FInstanceDescriptor>> Descriptors;
	TArray<TSharedRef<TraceServices::TPointTimeline<FStateTreeTraceEventVariantType>>> EventsTimelines;

	struct FStateTreeDebugIdPair
	{
		FStateTreeDebugIdPair(const TWeakObjectPtr<const UStateTree>& WeakStateTree, const FStateTreeIndex16 Id)
			: WeakStateTree(WeakStateTree)
			, Id(Id)
		{
		}

		TWeakObjectPtr<const UStateTree> WeakStateTree;
		FStateTreeIndex16 Id;
	};

	TArray<FStateTreeDebugIdPair> StateTreeAssets;

	TArray<UE::StateTreeDebugger::FUnresolvedAsset> UnresolvedAssets;

	/** Assets resolved on demand, referenced so garbage collection keeps them while the session uses them. */
	TArray<TStrongObjectPtr<const UStateTree>> ResolvedAssets;

	/**
	 * Instances waiting for an unresolved asset, mapped to that asset, so their events are held rather than dropped.
	 * Either the Push arrived while the instance's own asset was unresolved,
	 * or an event of an instance with a timeline referred to an unresolved linked asset.
	 */
	TMap<FStateTreeInstanceDebugId, FStateTreeIndex16> PendingInstances;

	/** Incremented each time held events are replayed, so consumers know to read the trace again. */
	uint32 ResolveGeneration = 0;

	/** Set during ReplayDeferredEvents, so the replayed events do not update the session duration a second time. */
	bool bReplayingDeferredEvents = false;

	/** Push of an instance held until its asset resolves, carrying what CreateInstance needs to build the descriptor. */
	struct FDeferredPush
	{
		FString InstanceName;
		double WorldRecordingTime = 0.0;
		FStateTreeIndex16 AssetDebugId;
	};

	/** Pop held behind the earlier held events of its instance, so the replay closes the descriptor lifetime after them. */
	struct FDeferredPop
	{
		double WorldRecordingTime = 0.0;
	};

	/** Instance frame event held in the form the analyzer received it, since the asset it refers to is only resolved on replay. */
	struct FDeferredInstanceFrame
	{
		double WorldRecordingTime = 0.0;
		FStateTreeIndex16 AssetDebugId;
	};

	/** Active states event held in the form the analyzer received it, since each asset it refers to is only resolved on replay. */
	struct FDeferredActiveStates
	{
		double WorldRecordingTime = 0.0;
		TArray<FStateTreeStateHandle> ActiveStates;
		TArray<uint16> AssetDebugIds;
	};

	/**
	 * One event held for a pending instance, kept in the form the analyzer received it
	 * so it can be re-appended once the asset resolves.
	 */
	struct FDeferredEvent
	{
		FStateTreeInstanceDebugId InstanceId;
		double Time = 0.0;
		TVariant<FDeferredPush, FDeferredPop, FDeferredInstanceFrame, FDeferredActiveStates, FStateTreeTraceEventVariantType> Payload;
	};

	/** Events of pending instances in arrival order, so a replay appends them to their timelines chronologically. */
	TArray<FDeferredEvent> DeferredEvents;

	/**
	 * Logs once per asset debug id that its events are dropped,
	 * since a crowd recording emits such events per instance per frame.
	 */
	void ReportMissingAsset(FStateTreeIndex16 AssetDebugId);
	bool IsAssetUnresolved(FStateTreeIndex16 AssetDebugId) const;

	/**
	 * Adds the asset for its debug id, unless already known, and removes it from the unresolved list.
	 * @return true if the asset was added.
	 */
	bool RegisterAsset(const UStateTree* InStateTree, FStateTreeIndex16 AssetDebugId);

	/**
	 * Holds an instance that already has a timeline when the asset an event refers to is still unresolved.
	 * @return true if the instance is now pending, so the caller holds the event.
	 */
	bool TryHoldInstanceForAsset(FStateTreeInstanceDebugId InInstanceId, FStateTreeIndex16 AssetDebugId);
	void CreateInstance(const UStateTree& StateTree, FStateTreeInstanceDebugId InInstanceId, const FString& InInstanceName, double InWorldRecordingTime);
	FDeferredEvent& DeferEvent(FStateTreeInstanceDebugId InInstanceId, double InTime);
	void ReplayDeferredEvents();
	void UpdateSessionDuration(double InTime);
};
#endif // WITH_STATETREE_TRACE_DEBUGGER