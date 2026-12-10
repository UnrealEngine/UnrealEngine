// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_STATETREE_TRACE_DEBUGGER

#include "Debugger/StateTreeTraceProvider.h"
#include "Debugger/StateTreeDebugger.h"
#include "StateTree.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/UObjectGlobals.h"

namespace TraceServices
{
	thread_local FProviderLock::FThreadLocalState GStateTreeProviderLockState;
}

FName FStateTreeTraceProvider::ProviderName("StateTreeDebuggerProvider");

#define LOCTEXT_NAMESPACE "StateTreeDebuggerProvider"

FStateTreeTraceProvider::FStateTreeTraceProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

bool FStateTreeTraceProvider::ReadTimelines(const FStateTreeInstanceDebugId InstanceId, const TFunctionRef<void(const FStateTreeInstanceDebugId ProcessedInstanceId, const FEventsTimeline&)> Callback) const
{
	ReadAccessCheck();

	// Read specific timeline if specified
	if (InstanceId.IsValid())
	{
		const uint32* IndexPtr = InstanceIdToDebuggerEntryTimelines.Find(InstanceId);
		if (IndexPtr != nullptr && EventsTimelines.IsValidIndex(*IndexPtr))
		{
			Callback(InstanceId, *EventsTimelines[*IndexPtr]);
			return true;
		}
	}
	else
	{
		for(auto It = InstanceIdToDebuggerEntryTimelines.CreateConstIterator(); It; ++It)
		{
			if (EventsTimelines.IsValidIndex(It.Value()))
			{
				Callback(It.Key(), *EventsTimelines[It.Value()]);
			}
		}

		return EventsTimelines.Num() > 0;
	}

	return false;
}

bool FStateTreeTraceProvider::ReadTimelines(const UStateTree& StateTree, TFunctionRef<void(const FStateTreeInstanceDebugId ProcessedInstanceId, const FEventsTimeline&)> Callback) const
{
	ReadAccessCheck();

	for (auto It = InstanceIdToDebuggerEntryTimelines.CreateConstIterator(); It; ++It)
	{
		check(EventsTimelines.IsValidIndex(It.Value()));
		check(Descriptors.Num() == EventsTimelines.Num());

		if (Descriptors[It.Value()].Get().StateTree == &StateTree)
		{
			Callback(Descriptors[It.Value()].Get().Id, *EventsTimelines[It.Value()]);
		}
	}

	return EventsTimelines.Num() > 0;
}

void FStateTreeTraceProvider::AppendEvent(const FStateTreeInstanceDebugId InInstanceId, const double InTime, const FStateTreeTraceEventVariantType& InEvent)
{
	EditAccessCheck();

	// Pending is checked first since an instance held for a linked asset already has a timeline,
	// and its later events have to queue behind the held ones to reach the timeline in order.
	if (PendingInstances.Contains(InInstanceId))
	{
		DeferEvent(InInstanceId, InTime).Payload.Set<FStateTreeTraceEventVariantType>(InEvent);
	}
	else if (const uint32* IndexPtr = InstanceIdToDebuggerEntryTimelines.Find(InInstanceId))
	{
		EventsTimelines[*IndexPtr]->AppendEvent(InTime, InEvent);
	}
	// It is otherwise possible to receive events from an instance without receiving event `EStateTreeTraceEventType::Push` first
	// (i.e. traces were activated after the statetree instance execution was started).
	// We plan to buffer the Instance events (Started/Stopped) to address this but for now we ignore events related to that instance.

	UpdateSessionDuration(InTime);
}

void FStateTreeTraceProvider::AppendInstanceEvent(
	const FStateTreeIndex16 AssetDebugId,
	const FStateTreeInstanceDebugId InInstanceId,
	const TCHAR* InInstanceName,
	const double InTime,
	const double InWorldRecordingTime,
	const EStateTreeTraceEventType InEventType)
{
	EditAccessCheck();

	if (InEventType == EStateTreeTraceEventType::Push)
	{
		TWeakObjectPtr<const UStateTree> WeakStateTree;
		if (GetAssetFromDebugId(AssetDebugId, WeakStateTree))
		{
			if (const UStateTree* StateTree = WeakStateTree.Get())
			{
				CreateInstance(*StateTree, InInstanceId, InInstanceName, InWorldRecordingTime);
			}
			else
			{
				ReportMissingAsset(AssetDebugId);
			}
		}
		else if (IsAssetUnresolved(AssetDebugId))
		{
			// The game thread has not loaded the asset yet, so hold the instance and its events until ResolveAssets replays them.
			PendingInstances.Add(InInstanceId, AssetDebugId);
			DeferEvent(InInstanceId, InTime).Payload.Set<FDeferredPush>(FDeferredPush{InInstanceName, InWorldRecordingTime, AssetDebugId});
		}
		else
		{
			ReportMissingAsset(AssetDebugId);
		}
	}
	else if (InEventType == EStateTreeTraceEventType::Pop)
	{
		// A held instance keeps its Pop behind its earlier held events.
		if (PendingInstances.Contains(InInstanceId))
		{
			DeferEvent(InInstanceId, InTime).Payload.Set<FDeferredPop>(FDeferredPop{InWorldRecordingTime});
		}
		// Process only if timeline can be found. See details in AppendEvent comment.
		else if (const uint32* Index = InstanceIdToDebuggerEntryTimelines.Find(InInstanceId))
		{
			check(Descriptors.IsValidIndex(*Index));
			Descriptors[*Index].Get().Lifetime.SetUpperBound(InWorldRecordingTime);
		}
	}

	UpdateSessionDuration(InTime);
}

void FStateTreeTraceProvider::CreateInstance(
	const UStateTree& StateTree,
	const FStateTreeInstanceDebugId InInstanceId,
	const FString& InInstanceName,
	const double InWorldRecordingTime)
{
	using namespace UE::StateTreeDebugger;

	// Possible to receive new Push when stopping/starting traces during the same session.
	// In that case we can reuse the existing entries
	if (InstanceIdToDebuggerEntryTimelines.Contains(InInstanceId))
	{
		return;
	}

	TSharedRef<FInstanceDescriptor>& NewDescriptor = Descriptors.Emplace_GetRef(MakeShared<FInstanceDescriptor>(
		&StateTree
		, InInstanceId
		, InInstanceName
		, TRange<double>(InWorldRecordingTime, FInstanceDescriptor::ActiveInstanceEndTime)));

	// Build list of statically linked assets
	// This can then be used when processing events and breakpoints set in linked assets
	auto GatherLinkedStateTrees = [](const auto& Self, const UStateTree* InStateTree, TArray<TWeakObjectPtr<const UStateTree>>& OutAssets)->void
		{
			for (const FCompactStateTreeState& State : InStateTree->GetStates())
			{
				if (State.LinkedAsset)
				{
					OutAssets.Add(State.LinkedAsset);
					Self(Self, State.LinkedAsset, OutAssets);
				}
			}
		};
	GatherLinkedStateTrees(GatherLinkedStateTrees, &StateTree, NewDescriptor.Get().LinkedStateTrees);

	InstanceIdToDebuggerEntryTimelines.Add(InInstanceId, EventsTimelines.Num());

	EventsTimelines.Emplace(MakeShared<TraceServices::TPointTimeline<FStateTreeTraceEventVariantType>>(Session.GetLinearAllocator()));
}

void FStateTreeTraceProvider::AppendInstanceFrameEvent(
	const FStateTreeInstanceDebugId InInstanceId,
	const double InTime,
	const double InWorldRecordingTime,
	const FStateTreeIndex16 AssetDebugId)
{
	EditAccessCheck();

	if (PendingInstances.Contains(InInstanceId) || TryHoldInstanceForAsset(InInstanceId, AssetDebugId))
	{
		DeferEvent(InInstanceId, InTime).Payload.Set<FDeferredInstanceFrame>(FDeferredInstanceFrame{InWorldRecordingTime, AssetDebugId});
		UpdateSessionDuration(InTime);
		return;
	}

	TWeakObjectPtr<const UStateTree> WeakStateTree;
	if (GetAssetFromDebugId(AssetDebugId, WeakStateTree))
	{
		const FStateTreeTraceInstanceFrameEvent Event(InWorldRecordingTime, EStateTreeTraceEventType::Push, WeakStateTree.Get());
		AppendEvent(InInstanceId, InTime, FStateTreeTraceEventVariantType(TInPlaceType<FStateTreeTraceInstanceFrameEvent>(), Event));
	}
	else if (!IsAssetUnresolved(AssetDebugId))
	{
		ReportMissingAsset(AssetDebugId);
	}
}

void FStateTreeTraceProvider::AppendActiveStatesEvent(
	const FStateTreeInstanceDebugId InInstanceId,
	const double InTime,
	const double InWorldRecordingTime,
	TArray<FStateTreeStateHandle>&& InActiveStates,
	TArray<uint16>&& InAssetDebugIds)
{
	EditAccessCheck();
	check(InActiveStates.Num() == InAssetDebugIds.Num());

	bool bHoldEvent = PendingInstances.Contains(InInstanceId);
	for (int32 Index = 0; !bHoldEvent && !UnresolvedAssets.IsEmpty() && Index < InAssetDebugIds.Num(); ++Index)
	{
		bHoldEvent = TryHoldInstanceForAsset(InInstanceId, FStateTreeIndex16(InAssetDebugIds[Index]));
	}

	if (bHoldEvent)
	{
		DeferEvent(InInstanceId, InTime).Payload.Set<FDeferredActiveStates>(FDeferredActiveStates{InWorldRecordingTime, MoveTemp(InActiveStates), MoveTemp(InAssetDebugIds)});
		UpdateSessionDuration(InTime);
		return;
	}

	FStateTreeTraceActiveStatesEvent Event(InWorldRecordingTime);
	TWeakObjectPtr<const UStateTree> WeakStateTree;

	// If empty, we create the event with an empty list of states for the main StateTree.
	if (InActiveStates.IsEmpty())
	{
		if (GetAssetFromInstanceId(InInstanceId, WeakStateTree))
		{
			FStateTreeTraceActiveStates::FAssetActiveStates& NewPair = Event.ActiveStates.PerAssetStates.Emplace_GetRef();
			NewPair.WeakStateTree = WeakStateTree;
		}
	}
	else
	{
		FStateTreeIndex16 LastAssetDebugId;
		FStateTreeTraceActiveStates::FAssetActiveStates* AssetActiveStates = nullptr;
		for (int32 Index = 0; Index < InActiveStates.Num(); ++Index)
		{
			const FStateTreeIndex16 AssetDebugId(InAssetDebugIds[Index]);
			if (AssetDebugId != LastAssetDebugId)
			{
				LastAssetDebugId = AssetDebugId;
				if (GetAssetFromDebugId(AssetDebugId, WeakStateTree))
				{
					FStateTreeTraceActiveStates::FAssetActiveStates& NewPair = Event.ActiveStates.PerAssetStates.Emplace_GetRef();
					NewPair.WeakStateTree = WeakStateTree;
					AssetActiveStates = &NewPair;
				}
				else
				{
					// States of an asset that never resolved are skipped as a group,
					// so the run below sees a null target rather than the previous asset's.
					if (!IsAssetUnresolved(AssetDebugId))
					{
						ReportMissingAsset(AssetDebugId);
					}
					AssetActiveStates = nullptr;
				}
			}

			if (AssetActiveStates != nullptr)
			{
				AssetActiveStates->ActiveStates.Push(InActiveStates[Index]);
			}
		}
	}

	AppendEvent(InInstanceId, InTime, FStateTreeTraceEventVariantType(TInPlaceType<FStateTreeTraceActiveStatesEvent>(), Event));
}

void FStateTreeTraceProvider::ReportMissingAsset(const FStateTreeIndex16 AssetDebugId)
{
	bool bAlreadyReported = false;
	ReportedMissingAssetDebugIds.Add(AssetDebugId, &bAlreadyReported);
	if (!bAlreadyReported)
	{
		UE_LOGF(LogStateTree, Warning,
			"StateTree trace references asset debug id %d with no resident asset (not loaded, unloaded since analysis, or compiled data differs). Its events are ignored.",
			AssetDebugId.AsInt32());
	}
}

bool FStateTreeTraceProvider::TryHoldInstanceForAsset(const FStateTreeInstanceDebugId InInstanceId, const FStateTreeIndex16 AssetDebugId)
{
	// Only an instance that already has a timeline is held here,
	// since without a Push its events are ignored anyway (see AppendEvent).
	// A registered asset is never unresolved, and the unresolved list is usually empty, so test it first.
	if (!AssetDebugId.IsValid()
		|| !IsAssetUnresolved(AssetDebugId)
		|| !InstanceIdToDebuggerEntryTimelines.Contains(InInstanceId))
	{
		return false;
	}

	// The event refers to a linked asset the game thread has not loaded yet,
	// so hold this event and every later one of the instance until ResolveAssets replays them.
	PendingInstances.Add(InInstanceId, AssetDebugId);
	return true;
}

FStateTreeTraceProvider::FDeferredEvent& FStateTreeTraceProvider::DeferEvent(const FStateTreeInstanceDebugId InInstanceId, const double InTime)
{
	FDeferredEvent& Deferred = DeferredEvents.AddDefaulted_GetRef();
	Deferred.InstanceId = InInstanceId;
	Deferred.Time = InTime;
	return Deferred;
}

void FStateTreeTraceProvider::UpdateSessionDuration(const double InTime)
{
	// Held events already extended the duration when they were deferred.
	if (bReplayingDeferredEvents)
	{
		return;
	}

	TraceServices::FAnalysisSessionEditScope SessionEditScope(Session);
	Session.UpdateDurationSeconds(InTime);
}

void FStateTreeTraceProvider::AppendAssetDebugId(const UStateTree* InStateTree, const FStateTreeIndex16 AssetDebugId)
{
	EditAccessCheck();
	if (ensureMsgf(AssetDebugId.IsValid(), TEXT("Expecting valid asset debug Id."))
		&& RegisterAsset(InStateTree, AssetDebugId)
		&& PendingInstances.FindKey(AssetDebugId) != nullptr)
	{
		// The debug-id event was emitted again (traces restarted) after the asset became resident,
		// so release the instances held for it now instead of waiting for the game thread.
		ReplayDeferredEvents();
		++ResolveGeneration;
	}
}

bool FStateTreeTraceProvider::RegisterAsset(const UStateTree* InStateTree, const FStateTreeIndex16 AssetDebugId)
{
	UnresolvedAssets.RemoveAll([AssetDebugId](const UE::StateTreeDebugger::FUnresolvedAsset& Entry)
	{
		return Entry.AssetDebugId == AssetDebugId;
	});

	TWeakObjectPtr<const UStateTree> WeakStateTree;
	if (GetAssetFromDebugId(AssetDebugId, WeakStateTree))
	{
		return false;
	}

	StateTreeAssets.Emplace(FStateTreeDebugIdPair(InStateTree, AssetDebugId));
	return true;
}

bool FStateTreeTraceProvider::GetAssetFromDebugId(const FStateTreeIndex16 AssetDebugId, TWeakObjectPtr<const UStateTree>& WeakStateTree) const
{
	ReadAccessCheck();
	verifyf(AssetDebugId.IsValid(), TEXT("Expecting valid asset debug Id."));
	const FStateTreeDebugIdPair* ExistingPair = StateTreeAssets.FindByPredicate([AssetDebugId](const FStateTreeDebugIdPair& Pair)
	{
		return Pair.Id == AssetDebugId;
	});

	WeakStateTree = ExistingPair ? ExistingPair->WeakStateTree : nullptr; 

	return ExistingPair != nullptr;
}

bool FStateTreeTraceProvider::AppendUnresolvedAsset(const FStateTreeIndex16 AssetDebugId, const FString& InObjectPath, const uint32 InCompiledDataHash)
{
	EditAccessCheck();

	// Only the editor has the content to load the asset and a game-thread consumer to resolve it,
	// so other hosts (e.g. programs) drop the instance events instead of holding them for the whole session.
	TWeakObjectPtr<const UStateTree> WeakStateTree;
	if (!GIsEditor || !AssetDebugId.IsValid() || GetAssetFromDebugId(AssetDebugId, WeakStateTree))
	{
		return false;
	}

	if (!IsAssetUnresolved(AssetDebugId))
	{
		UE_LOGF(LogStateTree, Warning, "StateTree asset %ls is not resolved yet, holding its traced instances until it is.", *InObjectPath);
		UE::StateTreeDebugger::FUnresolvedAsset& Entry = UnresolvedAssets.AddDefaulted_GetRef();
		Entry.ObjectPath = InObjectPath;
		Entry.CompiledDataHash = InCompiledDataHash;
		Entry.AssetDebugId = AssetDebugId;
	}
	return true;
}

bool FStateTreeTraceProvider::IsAssetUnresolved(const FStateTreeIndex16 AssetDebugId) const
{
	return UnresolvedAssets.ContainsByPredicate([AssetDebugId](const UE::StateTreeDebugger::FUnresolvedAsset& Entry)
	{
		return Entry.AssetDebugId == AssetDebugId;
	});
}

void FStateTreeTraceProvider::GetUnresolvedAssets(TArray<UE::StateTreeDebugger::FUnresolvedAsset>& OutUnresolvedAssets) const
{
	ReadAccessCheck();
	OutUnresolvedAssets = UnresolvedAssets;
}

uint32 FStateTreeTraceProvider::GetResolveGeneration() const
{
	ReadAccessCheck();
	return ResolveGeneration;
}

uint32 FStateTreeTraceProvider::LoadAndResolveUnresolvedAssets(const TraceServices::IAnalysisSession& InSession)
{
	const IStateTreeTraceProvider* Provider = InSession.ReadProvider<IStateTreeTraceProvider>(ProviderName);
	if (Provider == nullptr)
	{
		return 0;
	}

	TArray<UE::StateTreeDebugger::FUnresolvedAsset> AssetsToLoad;
	uint32 Generation = 0;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		Provider->GetUnresolvedAssets(AssetsToLoad);
		Generation = Provider->GetResolveGeneration();
	}

	if (AssetsToLoad.IsEmpty())
	{
		return Generation;
	}

	// Consumers receive the session as const, but resolving mutates the provider,
	// so take the editable interface the way Insights does for its module provider.
	IEditableStateTreeTraceProvider* EditableProvider = const_cast<TraceServices::IAnalysisSession&>(InSession).EditProvider<IEditableStateTreeTraceProvider>(ProviderName);
	if (EditableProvider == nullptr)
	{
		return Generation;
	}

	// Every reported asset goes back for resolution, loaded or not,
	// so the provider can give up on the ones that stay missing instead of holding their events forever.
	TArray<FStateTreeIndex16> AttemptedAssetDebugIds;
	AttemptedAssetDebugIds.Reserve(AssetsToLoad.Num());
	for (const UE::StateTreeDebugger::FUnresolvedAsset& Asset : AssetsToLoad)
	{
		AttemptedAssetDebugIds.Add(Asset.AssetDebugId);
		if (const UStateTree* LoadedStateTree = LoadObject<UStateTree>(nullptr, *Asset.ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			// Runs a compilation still queued after the load here, outside the provider lock the analysis thread waits on.
			(void)LoadedStateTree->IsReadyToRun();
		}
	}

	{
		TraceServices::FProviderEditScopeLock EditScope(*EditableProvider);
		EditableProvider->ResolveAssets(AttemptedAssetDebugIds);
	}

	TraceServices::FProviderReadScopeLock ReadScope(*Provider);
	return Provider->GetResolveGeneration();
}

bool FStateTreeTraceProvider::ResolveAssets(const TConstArrayView<FStateTreeIndex16> AssetDebugIds)
{
	EditAccessCheck();

	bool bReplay = false;
	TSet<FStateTreeInstanceDebugId> AbandonedInstances;
	for (const FStateTreeIndex16 AssetDebugId : AssetDebugIds)
	{
		const int32 EntryIndex = UnresolvedAssets.IndexOfByPredicate([AssetDebugId](const UE::StateTreeDebugger::FUnresolvedAsset& Entry)
		{
			return Entry.AssetDebugId == AssetDebugId;
		});
		if (EntryIndex == INDEX_NONE)
		{
			// The analyzer may have registered the asset while the caller was loading it, so keep it alive as well.
			TWeakObjectPtr<const UStateTree> WeakStateTree;
			if (GetAssetFromDebugId(AssetDebugId, WeakStateTree) && WeakStateTree.IsValid())
			{
				ResolvedAssets.Emplace(WeakStateTree.Get());
			}
			continue;
		}

		const UE::StateTreeDebugger::FUnresolvedAsset Entry = UnresolvedAssets[EntryIndex];
		UnresolvedAssets.RemoveAt(EntryIndex);

		// Runs on the game thread, so no GC guard is needed around the lookup.
		// The recorded path may now hold a redirector, which the load followed.
		const UObject* FoundObject = FindObject<UObject>(nullptr, *Entry.ObjectPath);
		if (const UObjectRedirector* Redirector = Cast<UObjectRedirector>(FoundObject))
		{
			FoundObject = Redirector->DestinationObject;
		}
		const UStateTree* StateTree = Cast<UStateTree>(FoundObject);
		// IsReadyToRun runs a compilation still queued after the load, which sets the hash compared below.
		if (StateTree != nullptr && StateTree->IsReadyToRun() && StateTree->LastCompiledEditorDataHash == Entry.CompiledDataHash)
		{
			if (RegisterAsset(StateTree, AssetDebugId))
			{
				// Nothing else may reference an asset loaded for the debugger, so keep it alive for the session.
				ResolvedAssets.Emplace(StateTree);
				bReplay |= PendingInstances.FindKey(AssetDebugId) != nullptr;
			}
		}
		else
		{
			// The caller already tried to load it, so stop holding events for its instances.
			UE_LOGF(LogStateTree, Warning, "StateTree asset %ls referenced by the trace %ls. Events for its instances are ignored.",
				*Entry.ObjectPath, StateTree == nullptr ? TEXT("could not be loaded") : TEXT("does not match the recorded compiled data"));
			ReportedMissingAssetDebugIds.Add(AssetDebugId);
			for (auto It = PendingInstances.CreateIterator(); It; ++It)
			{
				if (It.Value() == AssetDebugId)
				{
					// An instance held for a linked asset keeps its events, which replay below without that asset's states.
					if (InstanceIdToDebuggerEntryTimelines.Contains(It.Key()))
					{
						bReplay = true;
					}
					else
					{
						AbandonedInstances.Add(It.Key());
					}
					It.RemoveCurrent();
				}
			}
		}
	}

	if (!AbandonedInstances.IsEmpty())
	{
		DeferredEvents.RemoveAll([&AbandonedInstances](const FDeferredEvent& Deferred)
		{
			return AbandonedInstances.Contains(Deferred.InstanceId);
		});
	}

	if (bReplay)
	{
		ReplayDeferredEvents();
		++ResolveGeneration;
	}

	return bReplay;
}

void FStateTreeTraceProvider::ReplayDeferredEvents()
{
	EditAccessCheck();

	TGuardValue<bool> ReplayingGuard(bReplayingDeferredEvents, true);
	TArray<FDeferredEvent> Events = MoveTemp(DeferredEvents);

	for (FDeferredEvent& Deferred : Events)
	{
		if (const FStateTreeIndex16* PendingAssetDebugId = PendingInstances.Find(Deferred.InstanceId))
		{
			TWeakObjectPtr<const UStateTree> WeakStateTree;
			if (!GetAssetFromDebugId(*PendingAssetDebugId, WeakStateTree))
			{
				// Still waiting for its asset, so keep it and preserve arrival order.
				DeferredEvents.Add(MoveTemp(Deferred));
				continue;
			}

			// The first held event of an instance is either its Push, which re-appended below creates the timeline,
			// or, for an instance held for a linked asset, an event for the timeline it already has.
			// Either way the rest of its events follow in order,
			// and one may hold the instance again for another unresolved asset.
			PendingInstances.Remove(Deferred.InstanceId);
		}

		if (const FDeferredPush* Push = Deferred.Payload.TryGet<FDeferredPush>())
		{
			AppendInstanceEvent(Push->AssetDebugId, Deferred.InstanceId, *Push->InstanceName, Deferred.Time, Push->WorldRecordingTime, EStateTreeTraceEventType::Push);
		}
		else if (const FDeferredPop* Pop = Deferred.Payload.TryGet<FDeferredPop>())
		{
			AppendInstanceEvent(FStateTreeIndex16(), Deferred.InstanceId, TEXT(""), Deferred.Time, Pop->WorldRecordingTime, EStateTreeTraceEventType::Pop);
		}
		else if (const FDeferredInstanceFrame* Frame = Deferred.Payload.TryGet<FDeferredInstanceFrame>())
		{
			AppendInstanceFrameEvent(Deferred.InstanceId, Deferred.Time, Frame->WorldRecordingTime, Frame->AssetDebugId);
		}
		else if (FDeferredActiveStates* States = Deferred.Payload.TryGet<FDeferredActiveStates>())
		{
			AppendActiveStatesEvent(Deferred.InstanceId, Deferred.Time, States->WorldRecordingTime, MoveTemp(States->ActiveStates), MoveTemp(States->AssetDebugIds));
		}
		else
		{
			AppendEvent(Deferred.InstanceId, Deferred.Time, Deferred.Payload.Get<FStateTreeTraceEventVariantType>());
		}
	}
}

bool FStateTreeTraceProvider::GetAssetFromInstanceId(const FStateTreeInstanceDebugId InstanceId, TWeakObjectPtr<const UStateTree>& WeakStateTree) const
{
	ReadAccessCheck();
	if (const uint32* IndexPtr = InstanceIdToDebuggerEntryTimelines.Find(InstanceId))
	{
		check(Descriptors.Num() == EventsTimelines.Num());
		WeakStateTree = Descriptors[*IndexPtr].Get().StateTree;
		return true;
	}

	return false;
}

TSharedPtr<const UE::StateTreeDebugger::FInstanceDescriptor> FStateTreeTraceProvider::GetInstanceDescriptor(const FStateTreeInstanceDebugId InstanceId) const
{
	ReadAccessCheck();
	if (const uint32* IndexPtr = InstanceIdToDebuggerEntryTimelines.Find(InstanceId))
	{
		check(Descriptors.IsValidIndex(*IndexPtr));
		return Descriptors[*IndexPtr];
	}

	return nullptr;
}

void FStateTreeTraceProvider::GetInstances(TArray<const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>>& OutInstances) const
{
	ReadAccessCheck();
	OutInstances.Reserve(Descriptors.Num());
	Algo::Transform(Descriptors, OutInstances, [](const TSharedRef<UE::StateTreeDebugger::FInstanceDescriptor>& Descriptor)
	{
		return Descriptor;
	});
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_STATETREE_TRACE_DEBUGGER
