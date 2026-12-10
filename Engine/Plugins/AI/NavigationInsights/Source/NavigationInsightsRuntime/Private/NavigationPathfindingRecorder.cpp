// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingTrace.h"

#include "Components/ActorComponent.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/Crc.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/NavigationTileDebug.h"
#include "NavMesh/RecastNavMesh.h"

#include "NavigationData.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "ObjectTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#if WITH_NAVIGATION_INSIGHTS_REWIND
#include "RewindDebuggerRuntime/RewindDebuggerRuntime.h"
#endif
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtrTemplates.h"
#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogNavigationPathfindingRecorder, Log, All);

UE_TRACE_MINIMAL_CHANNEL_CUSTOM_DEFINE(NavigationPathfindingChannel, UE::Navigation::FNavigationPathfindingChannel,
	"Records navigation pathfind results, effective filters and path invalidations.", false);

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationPathfinding, QueryResult)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], Payload)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationPathfinding, FilterSnapshot)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Id)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, MaxSearchNodes)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint16, IncludeFlags)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint16, ExcludeFlags)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, RecastFilter)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, VirtualFilter)
	UE_TRACE_MINIMAL_EVENT_FIELD(float[], AreaCosts)
	UE_TRACE_MINIMAL_EVENT_FIELD(float[], EnteringCosts)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationPathfinding, AsyncRequest)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, OwnerId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, AsyncId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Stage)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationPathfinding, AsyncDelivery)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, OwnerId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, AsyncId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Stage)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationPathfinding, PathInvalidated)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, PathId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Revision)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, TileCount)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32[], Coordinates)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationPathfinding, OwnerIdentity)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Id)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, WorldId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, AliasObjectId)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Name)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Kind)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, ClassPath)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, DisplayName)
UE_TRACE_MINIMAL_EVENT_END()

namespace UE::Navigation
{
	static FCriticalSection PathfindingLock;
	static FCriticalSection PathfindingLifecycleLock;
	static std::atomic<bool> bNewRecordingEpochPending{false};
	static std::atomic<uint32> ActiveEpochInvalidations{0};
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	void FNavigationPathfindingChannel::OnToggled(bool bNewState)
	{
		if (!bNewState)
		{
			bNewRecordingEpochPending.store(true, std::memory_order_release);
		}
		FNavigationInsightsChannel::OnToggled(bNewState);
	}
#endif
	static bool bObserverRegistered = false;
	static void StopNavigationPathfindingRecordingLocked();
	static FDelegateHandle WorldClockHandle;
	static FDelegateHandle WorldInitializationClockHandle;
	static FDelegateHandle TraceConnectionHandle;
	static void InvalidateRecordingEpoch(bool bRegisterObserver = true);
	static uint64 NextIdentityId = 1;
	static uint64 NextFilterId = 1;
	static uint64 NextPathId = 1;
#if WITH_DEV_AUTOMATION_TESTS
	static uint64 CollectionAllocations = 0;
	static uint64 TotalQueryEvents = 0;
#endif

	struct FPathfindingClock
	{
		uint64 Cycle = 0;
		uint64 WorldId = 0;
		uint16 FrameIndex = 0;
		double Time = 0.;
		bool bPaused = false;

		double At(uint64) const
		{
			// World elapsed time advances only at world-tick boundaries.
			return Time;
		}
	};

	struct FIdentityEntry
	{
		uint64 Id = 0;
		uint64 WorkerOwnerId = 0;
		FPathfindingClock Clock;
		bool bPublished = false;
		bool bWorkerOwnerPublished = false;
		bool bHasClock = false;
		FPathfindingIdentity Snapshot;
		FPathfindingIdentity WorkerOwnerSnapshot;
	};

	struct FQueryContext
	{
		uint64 CaptureCycle = 0;
		uint64 OwnerId = 0;
		uint64 NavDataId = 0;
		FPathfindingClock Clock;
		TWeakObjectPtr<const UObject> ClockObject;
		TWeakObjectPtr<const UObject> OwnerObject;
		TWeakObjectPtr<const UObject> NavigationObject;
		bool bClockReady = false;
		bool bClockUnavailable = false;
		bool bMetadataReady = false;
		bool bOwnerMetadataReady = false;
		bool bNavDataMetadataReady = false;
		TOptional<double> RecordingTimeWithoutWorld;
	};

	struct FDeferredPublication
	{
		FQueryContext Context;
		TFunction<void(const FPathfindingClock&)> Publish;
	};

	struct FCachedPathfindingTile : FPathfindingChangedTile
	{
		uint64 Ref = 0;
	};

	struct FRecordedPath
	{
		FNavPathWeakPtr WeakPath;
		uint64 Id = 0;
		uint32 Revision = 0;
		TArray<FCachedPathfindingTile> Tiles;
	};

	struct FRecordedFilter
	{
		uint64 Id = 0;
		FPathfindingFilterSnapshot Values;
	};

	struct FWorldClockHistory
	{
		TWeakObjectPtr<const UWorld> World;
		TArray<FPathfindingClock> Samples;
	};

	struct FPathfindingCollectionState
	{
#if WITH_NAVIGATION_INSIGHTS_REWIND
		TSharedPtr<const UE::TraceBasedDebuggers::FRecordingTimeSource, ESPMode::ThreadSafe> RecordingTimeSource;
#endif
		bool bIdentityBaselinePending = true;
		TMap<TWeakObjectPtr<const UObject>, FIdentityEntry> Identities;
		TSet<uint64> PublishedIdentityIds;
		TMap<uint64, FQueryContext> Queries;
		TMap<const FNavigationPath*, FRecordedPath> Paths;
		TMap<uint32, TArray<FRecordedFilter>> Filters;
		TArray<FDeferredPublication> DeferredPublications;
		TMap<uint64, FWorldClockHistory> WorldClocks;
		uint64 RecordedQueries = 0;
		uint64 FilterCount = 0;
		uint32 CachedFilterCount = 0;
#if WITH_DEV_AUTOMATION_TESTS
		TOptional<FPathfindingRecord> LastRecord;
		TOptional<FPathfindingInvalidation> LastInvalidation;
		double LastQueryTime = 0.;
		uint64 LastQueryWorldId = 0;
#endif
	};

	static TUniquePtr<FPathfindingCollectionState> PathfindingState;

	static bool ResolveCapturedClock(FQueryContext& Context)
	{
		if (Context.bClockReady)
		{
			return true;
		}

		const FIdentityEntry* const Identity = PathfindingState->Identities.Find(Context.ClockObject);
		if (Identity && Identity->bPublished && Identity->bHasClock && !Identity->Clock.WorldId)
		{
			Context.Clock = FPathfindingClock();
			Context.Clock.Cycle = Context.CaptureCycle;
			Context.Clock.Time = Context.RecordingTimeWithoutWorld.Get(0.);
			Context.Clock.bPaused = true;
			Context.bClockReady = true;
			return true;
		}
		const FWorldClockHistory* const History = Identity && Identity->bHasClock ?
			PathfindingState->WorldClocks.Find(Identity->Clock.WorldId) : nullptr;
		if (History)
		{
			for (int32 Index = History->Samples.Num() - 1; Index >= 0; --Index)
			{
				if (History->Samples[Index].Cycle <= Context.CaptureCycle)
				{
					Context.Clock = History->Samples[Index];
					Context.bClockReady = true;
					return true;
				}
			}
			if (!History->Samples.IsEmpty() && History->Samples[0].Time == 0.)
			{
				Context.Clock = History->Samples[0];
				Context.bClockReady = true;
				return true;
			}
			if (!History->Samples.IsEmpty() && History->Samples[0].Cycle > Context.CaptureCycle)
			{
				Context.bClockUnavailable = true;
			}
		}

		return false;
	}

	static void SampleWorldClock(const UWorld* World, bool bTickStart = false,
		ELevelTick TickType = LEVELTICK_TimeOnly, float TickDelta = 0.f)
	{
#if OBJECT_TRACE_ENABLED
		FPathfindingClock Clock;
		Clock.WorldId = FObjectTrace::GetObjectId(World);
		Clock.Time = FObjectTrace::GetWorldElapsedTime(World);
		Clock.Cycle = FPlatformTime::Cycles64();
		Clock.bPaused = World->IsPaused();
		TArray<FPathfindingClock> PreviousSamples;
		for (auto Previous = PathfindingState->WorldClocks.CreateIterator(); Previous; ++Previous)
		{
			if (Previous.Key() != Clock.WorldId && Previous.Value().World == World)
			{
				if (!Previous.Value().Samples.IsEmpty() && Previous.Value().Samples.Last().Time <= Clock.Time)
				{
					PreviousSamples = MoveTemp(Previous.Value().Samples);
					for (FPathfindingClock& Sample : PreviousSamples)
					{
						Sample.WorldId = Clock.WorldId;
					}
				}
				Previous.RemoveCurrent();
				break;
			}
		}
		FWorldClockHistory& History = PathfindingState->WorldClocks.FindOrAdd(Clock.WorldId);
		if (History.Samples.IsEmpty())
		{
			// ObjectTrace reset changes the ID without restarting an existing world's clock.
			History.Samples = MoveTemp(PreviousSamples);
		}
		const UObjectTraceWorldSubsystem* const Subsystem = World->GetSubsystem<UObjectTraceWorldSubsystem>();
		Clock.FrameIndex = Subsystem ? Subsystem->FrameIndex : 0;
		if (bTickStart && Subsystem && !Clock.bPaused
			&& (TickType == LEVELTICK_All || TickType == LEVELTICK_ViewportsOnly)
			&& (History.Samples.IsEmpty() || History.Samples.Last().FrameIndex == Clock.FrameIndex))
		{
			// Multicast delegates run in reverse registration order; ObjectTrace can advance after this callback.
			Clock.Time += TickDelta;
			Clock.FrameIndex = static_cast<uint16>(Clock.FrameIndex + 1);
		}
		History.World = World;
		History.Samples.Add(Clock);
		for (TPair<uint64, FQueryContext>& Query : PathfindingState->Queries)
		{
			ResolveCapturedClock(Query.Value);
		}

		for (FDeferredPublication& Deferred : PathfindingState->DeferredPublications)
		{
			ResolveCapturedClock(Deferred.Context);
		}

		constexpr int32 MaxClockSamples = 256;
		if (History.Samples.Num() > MaxClockSamples)
		{
			History.Samples.RemoveAt(0, History.Samples.Num() - MaxClockSamples, EAllowShrinking::No);
		}
#endif
	}

	bool IsNavigationPathfindingEnabled()
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		return UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(NavigationPathfindingChannel);
#else
		return false;
#endif
	}

	void ToggleNavigationPathfindingChannel(bool bEnabled)
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		FScopeLock LifecycleLock(&PathfindingLifecycleLock);
		if (bEnabled && (bNewRecordingEpochPending.exchange(false, std::memory_order_acq_rel) || !IsNavigationPathfindingEnabled()))
		{
			InvalidateRecordingEpoch(IsInGameThread());
		}

		UE::Trace::ToggleChannel(TEXT("NavigationPathfinding"), bEnabled);
		RequestNavigationInsightsGateUpdate();
#endif
	}

	void ResetNavigationPathfindingRecordingEpoch()
	{
		FScopeLock LifecycleLock(&PathfindingLifecycleLock);
		bNewRecordingEpochPending.store(true, std::memory_order_release);
	}

	static bool EmitIdentity(const FPathfindingIdentity& Identity)
	{
		bool bEmitted = false;
		UE_TRACE_MINIMAL_LOG(NavigationPathfinding, OwnerIdentity, NavigationPathfindingChannel)
			<< OwnerIdentity.PayloadVersion((bEmitted = true, PathfindingPayloadVersion))
			<< OwnerIdentity.Id(Identity.Id) << OwnerIdentity.ObjectId(Identity.ObjectId)
			<< OwnerIdentity.WorldId(Identity.WorldId) << OwnerIdentity.AliasObjectId(Identity.AliasObjectId)
			<< OwnerIdentity.Name(*Identity.Name)
			<< OwnerIdentity.Kind(static_cast<uint8>(Identity.Kind))
			<< OwnerIdentity.ClassPath(*Identity.ClassPath) << OwnerIdentity.DisplayName(*Identity.DisplayName);
		return bEmitted;
	}

	static void PublishWorkerOwnerIdentity(FIdentityEntry& Entry)
	{
		if (Entry.WorkerOwnerId && Entry.bPublished && !Entry.bWorkerOwnerPublished)
		{
			FPathfindingIdentity Identity = Entry.Snapshot;
			Identity.Id = Entry.WorkerOwnerId;
			// Workers cannot safely read possession or component ownership while the game thread changes it.
			Identity.AliasObjectId = 0;
			Entry.bWorkerOwnerPublished = EmitIdentity(Identity);
			if (Entry.bWorkerOwnerPublished)
			{
				Entry.WorkerOwnerSnapshot = MoveTemp(Identity);
				PathfindingState->PublishedIdentityIds.Add(Entry.WorkerOwnerId);
			}
		}
	}

	static void PublishIdentity(const TWeakObjectPtr<const UObject>& WeakObject, FIdentityEntry& Entry)
	{
		Entry.bPublished = false;
		Entry.bHasClock = false;
		const TStrongObjectPtr<const UObject> Object = WeakObject.Pin();
		FPathfindingIdentity Identity;
		Identity.Id = Entry.Id;
		Identity.Name = TEXT("destroyed owner");
		Identity.DisplayName = Identity.Name;
		if (Object)
		{
			Identity.Name = Object->GetName();
			const UClass* const ObjectClass = Object->GetClass();
			Identity.ClassPath = ObjectClass->GetPathName();
			const AActor* const Actor = Cast<AActor>(Object.Get());
			Identity.DisplayName = Actor ? Actor->GetActorNameOrLabel() : Identity.Name;
			Identity.Kind = Cast<ANavigationData>(Object.Get()) ? EPathfindingOwnerKind::NavigationData :
				Cast<AController>(Object.Get()) ? EPathfindingOwnerKind::Controller :
				Actor ? EPathfindingOwnerKind::Actor :
				Cast<UActorComponent>(Object.Get()) ? EPathfindingOwnerKind::Component :
				Cast<UBaseVerseSubobject>(Object.Get()) ? EPathfindingOwnerKind::VerseSubobject : EPathfindingOwnerKind::Object;
#if OBJECT_TRACE_ENABLED
			TRACE_OBJECT(Object.Get());
			Identity.ObjectId = FObjectTrace::GetObjectId(Object.Get());
			const UWorld* const World = Object->GetWorld();
			Identity.WorldId = FObjectTrace::GetObjectId(World);
			Entry.Clock.WorldId = Identity.WorldId;
			Entry.Clock.Cycle = FPlatformTime::Cycles64();
			Entry.Clock.Time = FObjectTrace::GetObjectWorldElapsedTime(Object.Get());
			Entry.Clock.bPaused = World && World->IsPaused();
			const AController* const Controller = Cast<AController>(Object.Get());
			const UActorComponent* const Component = Cast<UActorComponent>(Object.Get());
			const UObject* const Alias = Controller ? static_cast<const UObject*>(Controller->GetPawn()) :
				Component ? static_cast<const UObject*>(Component->GetOwner()) : nullptr;
			if (Alias)
			{
				TRACE_OBJECT(Alias);
				Identity.AliasObjectId = FObjectTrace::GetObjectId(Alias);
			}
#endif
			Entry.bHasClock = true;
		}
		if (EmitIdentity(Identity))
		{
			Entry.Snapshot = MoveTemp(Identity);
			Entry.bPublished = true;
			PathfindingState->PublishedIdentityIds.Add(Entry.Id);
			PublishWorkerOwnerIdentity(Entry);
		}
	}

	static void RefreshIdentity(const TWeakObjectPtr<const UObject>& Object, FIdentityEntry& Entry)
	{
		if (!Entry.bPublished)
		{
			PublishIdentity(Object, Entry);
			return;
		}

#if OBJECT_TRACE_ENABLED
		const TStrongObjectPtr<const UObject> StrongObject = Object.Pin();
		if (StrongObject)
		{
			const AController* const Controller = Cast<AController>(StrongObject.Get());
			const UActorComponent* const Component = Cast<UActorComponent>(StrongObject.Get());
			const UObject* const Alias = Controller ? static_cast<const UObject*>(Controller->GetPawn()) :
				Component ? static_cast<const UObject*>(Component->GetOwner()) : nullptr;
			const uint64 AliasId = Alias ? FObjectTrace::GetObjectId(Alias) : 0;
			const UWorld* const World = StrongObject->GetWorld();
			const uint64 WorldId = FObjectTrace::GetObjectId(World);
			const uint64 ObjectId = FObjectTrace::GetObjectId(StrongObject.Get());
			if (ObjectId != Entry.Snapshot.ObjectId || AliasId != Entry.Snapshot.AliasObjectId
				|| WorldId != Entry.Snapshot.WorldId)
			{
				PublishWorkerOwnerIdentity(Entry);
				// A new recorder ID preserves the object and alias used by earlier query records.
				Entry.Id = NextIdentityId++;
				Entry.WorkerOwnerId = 0;
				Entry.bWorkerOwnerPublished = false;
				Entry.WorkerOwnerSnapshot = FPathfindingIdentity();
				PublishIdentity(Object, Entry);
				return;
			}

			Entry.Clock.Cycle = FPlatformTime::Cycles64();
			Entry.Clock.Time = FObjectTrace::GetObjectWorldElapsedTime(StrongObject.Get());
			Entry.Clock.bPaused = World && World->IsPaused();
			Entry.Clock.WorldId = WorldId;
		}
#endif
	}

	static FIdentityEntry& FindIdentity(const TWeakObjectPtr<const UObject>& Object)
	{
		FIdentityEntry& Entry = PathfindingState->Identities.FindOrAdd(Object);
		if (!Entry.Id)
		{
			Entry.Id = Object.IsExplicitlyNull() ? 0 : NextIdentityId++;
			Entry.Clock.Cycle = FPlatformTime::Cycles64();
		}

		if (IsInGameThread() && !Object.IsExplicitlyNull())
		{
			RefreshIdentity(Object, Entry);
		}
		PublishWorkerOwnerIdentity(Entry);

		return Entry;
	}

	static FQueryContext CaptureQueryContext(const FPathFindingQuery& Query,
		const UObject* ContextObject = nullptr, uint64 CaptureCycle = 0)
	{
		FQueryContext Context;
		Context.CaptureCycle = CaptureCycle ? CaptureCycle : FPlatformTime::Cycles64();
		Context.OwnerObject = Query.Owner;
		FIdentityEntry& OwnerIdentity = FindIdentity(Query.Owner);
		if (!IsInGameThread() && !Query.Owner.IsExplicitlyNull())
		{
			if (!OwnerIdentity.WorkerOwnerId)
			{
				OwnerIdentity.WorkerOwnerId = NextIdentityId++;
			}
			PublishWorkerOwnerIdentity(OwnerIdentity);
			Context.OwnerId = OwnerIdentity.WorkerOwnerId;
		}
		else
		{
			Context.OwnerId = OwnerIdentity.Id;
		}
		const bool bOwnerReady = Query.Owner.IsExplicitlyNull()
			|| PathfindingState->PublishedIdentityIds.Contains(Context.OwnerId);
		const TWeakObjectPtr<const UObject> NavigationObject(Query.NavData);
		const FIdentityEntry& NavIdentity = FindIdentity(NavigationObject);
		Context.NavDataId = NavIdentity.Id;
		Context.NavigationObject = NavigationObject;
		const bool bNavDataReady = NavIdentity.bPublished || NavigationObject.IsExplicitlyNull();
		const bool bHasNavigationObject = NavigationObject.IsValid(false, true);
		Context.ClockObject = ContextObject ? TWeakObjectPtr<const UObject>(ContextObject) :
			bHasNavigationObject ? NavigationObject : Query.Owner;
		const FIdentityEntry& ClockIdentity = !ContextObject && bHasNavigationObject ? NavIdentity : FindIdentity(Context.ClockObject);
		Context.Clock = ClockIdentity.Clock;
		Context.bClockReady = Context.ClockObject.IsExplicitlyNull();
		ResolveCapturedClock(Context);
		if (!Context.bClockReady && IsInGameThread() && ClockIdentity.bHasClock)
		{
			Context.Clock = ClockIdentity.Clock;
			Context.bClockReady = true;
		}
		Context.bOwnerMetadataReady = bOwnerReady;
		Context.bNavDataMetadataReady = bNavDataReady;
		Context.bMetadataReady = bOwnerReady && bNavDataReady;

		return Context;
	}

	template <typename PublicationType>
	static void PublishWithClock(const FQueryContext& Context, PublicationType&& Publication)
	{
		if (Context.bClockReady && Context.bMetadataReady)
		{
			Publication(Context.Clock);
		}
		else
		{
			// PollNavigationPathfindingIdentities supplies the world clock without dereferencing UObjects on query workers.
			PathfindingState->DeferredPublications.Add({Context, Forward<PublicationType>(Publication)});
		}
	}

	static void PublishQuery(FPathfindingRecord& Record, const FPathfindingClock& Clock, uint64 Cycle)
	{
		Record.WorldId = Clock.WorldId;
		Record.RecordingTime = Clock.At(Cycle);
		TArray<uint8> Bytes;
		EncodePathfindingRecord(Record, Bytes);
		constexpr int32 MaxPayloadBytes = 1 << 19;
		if (Bytes.Num() >= MaxPayloadBytes)
		{
			UE_LOGF(LogNavigationPathfindingRecorder, Warning, "Query %llu omitted: payload has %d bytes; limit is %d.",
				Record.Id, Bytes.Num(), MaxPayloadBytes - 1);
			return;
		}
		UE_TRACE_MINIMAL_LOG(NavigationPathfinding, QueryResult, NavigationPathfindingChannel)
			<< QueryResult.PayloadVersion(PathfindingPayloadVersion) << QueryResult.Payload(Bytes.GetData(), Bytes.Num());
		++PathfindingState->RecordedQueries;
#if WITH_DEV_AUTOMATION_TESTS
		++TotalQueryEvents;
		PathfindingState->LastRecord = Record;
		PathfindingState->LastQueryTime = Record.RecordingTime;
		PathfindingState->LastQueryWorldId = Record.WorldId;
#endif
	}

	static uint64 FindFilter(const FNavigationPathfindingDiagnostics& Values)
	{
		if (!Values.bHasFilter)
		{
			return 0;
		}

		if (PathfindingState->CachedFilterCount >= 4096)
		{
			PathfindingState->Filters.Reset();
			PathfindingState->CachedFilterCount = 0;
		}
		uint32 Hash = FCrc::MemCrc32(Values.AreaCosts, sizeof(Values.AreaCosts));
		Hash = FCrc::MemCrc32(Values.EnteringCosts, sizeof(Values.EnteringCosts), Hash);
		TArray<FRecordedFilter>& Candidates = PathfindingState->Filters.FindOrAdd(Hash);
		for (const FRecordedFilter& Candidate : Candidates)
		{
			const FPathfindingFilterSnapshot& Filter = Candidate.Values;
			if (Filter.MaxSearchNodes == Values.MaxSearchNodes && Filter.IncludeFlags == Values.IncludeFlags
				&& Filter.ExcludeFlags == Values.ExcludeFlags
				&& Filter.bHasRecastFilter == Values.bHasRecastFilter && Filter.bIsVirtualFilter == Values.bIsVirtualFilter
				&& FMemory::Memcmp(Filter.AreaCosts, Values.AreaCosts, sizeof(Values.AreaCosts)) == 0
				&& FMemory::Memcmp(Filter.EnteringCosts, Values.EnteringCosts, sizeof(Values.EnteringCosts)) == 0)
			{
				return Candidate.Id;
			}
		}

		FRecordedFilter& Filter = Candidates.AddDefaulted_GetRef();
		Filter.Id = NextFilterId++;
		Filter.Values.MaxSearchNodes = Values.MaxSearchNodes;
		Filter.Values.IncludeFlags = Values.IncludeFlags;
		Filter.Values.ExcludeFlags = Values.ExcludeFlags;
		Filter.Values.bHasRecastFilter = Values.bHasRecastFilter;
		Filter.Values.bIsVirtualFilter = Values.bIsVirtualFilter;
		FMemory::Memcpy(Filter.Values.AreaCosts, Values.AreaCosts, sizeof(Values.AreaCosts));
		FMemory::Memcpy(Filter.Values.EnteringCosts, Values.EnteringCosts, sizeof(Values.EnteringCosts));
		bool bEmitted = false;
		UE_TRACE_MINIMAL_LOG(NavigationPathfinding, FilterSnapshot, NavigationPathfindingChannel)
			<< FilterSnapshot.PayloadVersion((bEmitted = true, PathfindingPayloadVersion)) << FilterSnapshot.Id(Filter.Id)
			<< FilterSnapshot.MaxSearchNodes(Values.MaxSearchNodes)
			<< FilterSnapshot.IncludeFlags(Values.IncludeFlags) << FilterSnapshot.ExcludeFlags(Values.ExcludeFlags)
			<< FilterSnapshot.RecastFilter(Values.bHasRecastFilter) << FilterSnapshot.VirtualFilter(Values.bIsVirtualFilter)
			<< FilterSnapshot.AreaCosts(Values.AreaCosts, 64) << FilterSnapshot.EnteringCosts(Values.EnteringCosts, 64);
		if (!bEmitted)
		{
			Candidates.Pop(EAllowShrinking::No);
			return 0;
		}
		++PathfindingState->FilterCount;
		++PathfindingState->CachedFilterCount;
		return Filter.Id;
	}

	static void CapturePathCorridor(TConstArrayView<NavNodeRef> Corridor,
		TConstArrayView<FVector::FReal> Costs,
		TConstArrayView<FNavigationPathfindingCorridorMetadata> Metadata,
		FPathfindingRecordedDiagnostics& Diagnostics, TArray<FCachedPathfindingTile>& OutTiles)
	{
		TSet<NavNodeRef> RecordedTiles;
		for (int32 PolygonIndex = 0; PolygonIndex < Corridor.Num(); ++PolygonIndex)
		{
			const NavNodeRef Ref = Corridor[PolygonIndex];
			FCachedPathfindingTile Identity;
			uint8 Area = 0;
			uint16 Flags = 0;
			if (Metadata.IsValidIndex(PolygonIndex))
			{
				const FNavigationPathfindingCorridorMetadata& Captured = Metadata[PolygonIndex];
				Identity.Ref = Captured.TileRef;
				Identity.Coordinates = Captured.Coordinates;
				Identity.bHasCoordinates = Captured.bHasCoordinates;
				Area = Captured.Area;
				Flags = Captured.Flags;
			}

			Diagnostics.Corridor.Add(Ref);
			Diagnostics.CorridorAreas.Add(Area);
			Diagnostics.CorridorFlags.Add(Flags);
			Diagnostics.CorridorCosts.Add(Costs.IsValidIndex(PolygonIndex) ? Costs[PolygonIndex] : 0.);
			if (Identity.Ref && !RecordedTiles.Contains(Identity.Ref))
			{
				RecordedTiles.Add(Identity.Ref);
				OutTiles.Add(Identity);
			}
		}
	}

	/** One entry per tile column the corridor crosses, with the sorted refs of every layer of the column it crosses. */
	static FNavigationPathTileRequest MakePathTileRequest(const TWeakObjectPtr<const UObject>& NavData,
		TConstArrayView<FNavigationPathfindingCorridorMetadata> Metadata)
	{
		FNavigationPathTileRequest Request;
		if (!IsNavigationPathTileCaptureEnabled())
		{
			return Request;
		}

		Request.NavData = NavData;
		TMap<FIntPoint, int32> ColumnIndices;
		for (const FNavigationPathfindingCorridorMetadata& Polygon : Metadata)
		{
			if (!Polygon.bHasCoordinates || !Polygon.TileRef)
			{
				continue;
			}

			const int32* const ColumnIndex = ColumnIndices.Find(Polygon.Coordinates);
			if (!ColumnIndex)
			{
				ColumnIndices.Add(Polygon.Coordinates, Request.Tiles.Num());
				Request.Tiles.Add({Polygon.Coordinates, {Polygon.TileRef}});
			}
			else
			{
				Request.Tiles[*ColumnIndex].TileRefs.AddUnique(Polygon.TileRef);
			}
		}

		for (FNavigationPathTileRequest::FTile& Tile : Request.Tiles)
		{
			Tile.TileRefs.Sort();
		}

		return Request;
	}

	class FPathfindingRecorder final : public INavigationPathfindingObserver
	{
	public:
		virtual bool ShouldCaptureCorridorMetadata() const override
		{
			return IsNavigationPathfindingEnabled()
				&& !bNewRecordingEpochPending.load(std::memory_order_acquire);
		}

		virtual void OnEpochInvalidated() override
		{
			FScopeLock Lock(&PathfindingLock);
			if (PathfindingState)
			{
				TMap<uint64, FWorldClockHistory> WorldClocks = MoveTemp(PathfindingState->WorldClocks);
				*PathfindingState = FPathfindingCollectionState();
				PathfindingState->WorldClocks = MoveTemp(WorldClocks);
			}
		}

		virtual void OnQueryStarted(FNavigationPathfindingObservation& Observation) override
		{
			if (bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			FScopeLock Lock(&PathfindingLock);
			if (ActiveEpochInvalidations.load(std::memory_order_acquire) != 0
				|| bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			if (PathfindingState)
			{
				PathfindingState->Queries.Add(Observation.Id,
					CaptureQueryContext(*Observation.Query, Observation.ContextObject, Observation.StartCycle));
			}
		}

		virtual void OnQueryFinished(const FNavigationPathfindingObservation& Observation,
			const FPathFindingResult& Result) override
		{
			FScopeLock Lock(&PathfindingLock);
			FQueryContext Context;
			if (!PathfindingState || !PathfindingState->Queries.RemoveAndCopyValue(Observation.Id, Context)
				|| ActiveEpochInvalidations.load(std::memory_order_acquire) != 0
				|| bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			const FPathFindingQuery& Query = *Observation.Query;
			FPathfindingRecord Record;
			Record.Id = Observation.Id;
			Record.OwnerId = Context.OwnerId;
			Record.NavDataId = Context.NavDataId;
			Record.WorldId = Context.Clock.WorldId;
			Record.RecordingTime = Context.Clock.At(Observation.StartCycle);
			const uint64 SolveStartCycle = Observation.SolveStartCycle ?
				Observation.SolveStartCycle : Observation.StartCycle;
			Record.DurationSeconds = static_cast<double>(Observation.EndCycle > SolveStartCycle ?
				Observation.EndCycle - SolveStartCycle : 0)
				* FPlatformTime::GetSecondsPerCycle64();
			Record.Start = Query.StartLocation;
			Record.End = Query.EndLocation;
			Record.AgentRadius = Observation.Agent->AgentRadius;
			Record.AgentHeight = Observation.Agent->AgentHeight;
			Record.CostLimit = Observation.Diagnostics.CostLimit;
			Record.bAllowPartial = Query.bAllowPartialPaths;
			Record.bRequireNavigableEnd = Query.bRequireNavigableEndLocation;
			Record.AsyncId = Observation.AsyncId;
			Record.RepathReason = Observation.RepathReason.IsSet() ?
				static_cast<uint8>(Observation.RepathReason.GetValue()) : MAX_uint8;
			Record.Purpose = static_cast<uint8>(Observation.Purpose);
			Record.Result = static_cast<uint8>(Result.Result);
			Record.Diagnostics.Extent = Observation.Diagnostics.Extent;
			Record.Diagnostics.ProjectedStart = Observation.Diagnostics.ProjectedStart;
			Record.Diagnostics.ProjectedEnd = Observation.Diagnostics.ProjectedEnd;
			Record.Diagnostics.StartPoly = Observation.Diagnostics.StartPoly;
			Record.Diagnostics.EndPoly = Observation.Diagnostics.EndPoly;
			Record.Diagnostics.Status = Observation.Diagnostics.Status;
			Record.Diagnostics.NodePoolCount = Observation.Diagnostics.NodePoolCount;
			Record.Diagnostics.QueryNodes = Observation.Diagnostics.QueryNodes;
			Record.Diagnostics.Stage = Observation.Diagnostics.Stage;
			Record.Diagnostics.bOutOfNodes = Observation.Diagnostics.bOutOfNodes;
			Record.Diagnostics.bHasStartProjection = Observation.Diagnostics.bHasStartProjection;
			Record.Diagnostics.bHasEndProjection = Observation.Diagnostics.bHasEndProjection;
			Record.FilterId = FindFilter(Observation.Diagnostics);
			FNavigationPathTileRequest TileRequest;
			if (Result.Path)
			{
				FRecordedPath& Path = PathfindingState->Paths.FindOrAdd(Result.Path.Get());
				if (!Path.WeakPath.IsValid())
				{
					Path.WeakPath = Result.Path;
					Path.Id = NextPathId++;
					Path.Revision = 0;
				}

				Path.Tiles.Reset();
				Record.PathId = Path.Id;
				Record.Revision = ++Path.Revision;
				const FNavigationPathfindingPathSnapshot* const Snapshot = Observation.PathSnapshot.IsSet() ?
					&Observation.PathSnapshot.GetValue() : nullptr;
				Record.Cost = Snapshot ? Snapshot->Cost : Result.Path->GetCost();
				Record.Length = Snapshot ? Snapshot->Length : Result.Path->GetLength();
				const bool bHasRoutePoints = Snapshot ? Snapshot->bHasRoutePoints : HasPathfindingRoutePoints(*Result.Path);
#if WITH_RECAST
				if (const FNavMeshPath* const MeshPath = Result.Path->CastPath<FNavMeshPath>())
				{
					const double MeshLength = Snapshot ? Snapshot->Length : MeshPath->GetTotalPathLength();
					if (MeshLength > 0. || Record.Length == 0.)
					{
						Record.Length = MeshLength;
					}
					CapturePathCorridor(Snapshot ? Snapshot->Corridor : MeshPath->PathCorridor,
						Snapshot ? Snapshot->CorridorCosts : MeshPath->PathCorridorCost,
						Observation.CorridorMetadata, Record.Diagnostics, Path.Tiles);
					TileRequest = MakePathTileRequest(Context.NavigationObject, Observation.CorridorMetadata);
				}
#endif

				Record.bPartial = Snapshot ? Snapshot->bPartial : Result.Path->IsPartial();
				Record.bStartNotNavigable = Snapshot ? Snapshot->bStartNotNavigable : Result.Path->IsErrorStartLocationNonNavigable();
				Record.bEndNotNavigable = Snapshot ? Snapshot->bEndNotNavigable : Result.Path->IsErrorEndLocationNonNavigable();
				const TArray<FNavPathPoint>& Points = Snapshot ? Snapshot->Points : Result.Path->GetPathPoints();
				if (bHasRoutePoints)
				{
					for (const FNavPathPoint& Point : Points)
					{
						Record.Points.Add({Point.Location, Point.NodeRef, Point.CustomNavLinkId.GetId(), Point.Flags});
					}
				}
			}

			PublishWithClock(Context, [Record = MoveTemp(Record), Cycle = Observation.StartCycle,
				TileRequest = MoveTemp(TileRequest)](const FPathfindingClock& Clock) mutable
			{
				PublishQuery(Record, Clock, Cycle);
				// The tile recorder drains the request on the game thread; this publication may run on a query thread.
				TileRequest.RecordingTime = Record.RecordingTime;
				EnqueueNavigationPathTileRequest(MoveTemp(TileRequest));
			});
		}

		virtual TOptional<double> CaptureRejectedAttemptTime() const override
		{
#if WITH_NAVIGATION_INSIGHTS_REWIND
			FScopeLock Lock(&PathfindingLock);
			if (PathfindingState && PathfindingState->RecordingTimeSource
				&& IsNavigationPathfindingEnabled() && !bNewRecordingEpochPending.load(std::memory_order_acquire))
			{
				const TOptional<float> Time = PathfindingState->RecordingTimeSource->ReadTime();
				if (Time.IsSet())
				{
					return Time.GetValue();
				}
			}
#endif

			return {};
		}

		virtual void OnAttemptRejected(uint64 Id, uint64 Cycle,
			const FNavigationPathfindingRejectedAttempt& Attempt) override
		{
			if (bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			FScopeLock Lock(&PathfindingLock);
			if (ActiveEpochInvalidations.load(std::memory_order_acquire) != 0
				|| bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			const FIdentityEntry& Owner = FindIdentity(Attempt.Owner);
			FQueryContext Context;
			Context.ClockObject = Attempt.Owner;
			Context.CaptureCycle = Cycle;
			Context.OwnerObject = Attempt.Owner;
			Context.OwnerId = Owner.Id;
			Context.Clock = Owner.Clock;
			Context.RecordingTimeWithoutWorld = Attempt.RecordingTime;
			Context.bClockReady = Attempt.Owner == nullptr;
			if (Context.bClockReady)
			{
				Context.Clock.Time = Attempt.RecordingTime.Get(0.);
			}
			ResolveCapturedClock(Context);
			if (!Context.bClockReady && IsInGameThread() && Owner.bHasClock)
			{
				Context.Clock = Owner.Clock;
				Context.bClockReady = true;
			}
			Context.bMetadataReady = Owner.bPublished || Attempt.Owner == nullptr;
			FPathfindingRecord Record;
			Record.Id = Id;
			Record.Kind = EPathfindingRecordKind::RejectedAttempt;
			Record.OwnerId = Owner.Id;
			Record.WorldId = Owner.Clock.WorldId;
			Record.RecordingTime = Owner.Clock.At(Cycle);
			Record.Start = Attempt.Start;
			Record.End = Attempt.End;
			Record.RejectionReason = Attempt.Reason;
			Record.CallerResultLabel = Attempt.CallerResultLabel;
			Record.Result = static_cast<uint8>(ENavigationQueryResult::Error);
			PublishWithClock(Context, [Record = MoveTemp(Record), Cycle](const FPathfindingClock& Clock) mutable
			{
				PublishQuery(Record, Clock, Cycle);
			});
		}

		virtual void OnAsyncQuery(const FAsyncPathFindingQuery& Query,
			ENavigationPathfindingAsyncStage Stage, uint64 Cycle) override
		{
			if (bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			FScopeLock Lock(&PathfindingLock);
			if (ActiveEpochInvalidations.load(std::memory_order_acquire) != 0
				|| bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			const FQueryContext Context = CaptureQueryContext(Query, nullptr, Cycle);
			PublishWithClock(Context, [Context, Cycle, AsyncId = Query.QueryID, Stage](const FPathfindingClock& Clock)
			{
				const double Time = Clock.At(Cycle);
				if (Stage == ENavigationPathfindingAsyncStage::Queued || Stage == ENavigationPathfindingAsyncStage::Solve)
				{
					UE_TRACE_MINIMAL_LOG(NavigationPathfinding, AsyncRequest, NavigationPathfindingChannel)
						<< AsyncRequest.PayloadVersion(PathfindingPayloadVersion) << AsyncRequest.OwnerId(Context.OwnerId)
						<< AsyncRequest.NavDataId(Context.NavDataId) << AsyncRequest.Cycle(Cycle)
						<< AsyncRequest.RecordingTime(Time) << AsyncRequest.AsyncId(AsyncId) << AsyncRequest.Stage(static_cast<uint8>(Stage));
				}
				else
				{
					UE_TRACE_MINIMAL_LOG(NavigationPathfinding, AsyncDelivery, NavigationPathfindingChannel)
						<< AsyncDelivery.PayloadVersion(PathfindingPayloadVersion) << AsyncDelivery.OwnerId(Context.OwnerId)
						<< AsyncDelivery.NavDataId(Context.NavDataId) << AsyncDelivery.Cycle(Cycle)
						<< AsyncDelivery.RecordingTime(Time) << AsyncDelivery.AsyncId(AsyncId) << AsyncDelivery.Stage(static_cast<uint8>(Stage));
				}
			});
		}

#if WITH_RECAST
		virtual void OnPathInvalidated(const ANavigationData& NavData, const FNavigationPath& Path,
			TConstArrayView<FNavTileRef> ChangedTiles) override
		{
			if (bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			FScopeLock Lock(&PathfindingLock);
			if (ActiveEpochInvalidations.load(std::memory_order_acquire) != 0
				|| bNewRecordingEpochPending.load(std::memory_order_acquire) || !IsNavigationPathfindingEnabled())
			{
				return;
			}

			const FRecordedPath* const RecordedPath = PathfindingState->Paths.Find(&Path);
			if (!RecordedPath || !RecordedPath->WeakPath.IsValid())
			{
				return;
			}

			const FIdentityEntry& Identity = FindIdentity(&NavData);
			FQueryContext Context;
			Context.CaptureCycle = FPlatformTime::Cycles64();
			Context.ClockObject = &NavData;
			Context.NavigationObject = &NavData;
			Context.NavDataId = Identity.Id;
			Context.Clock = Identity.Clock;
			Context.bClockReady = Identity.bPublished && Identity.bHasClock;
			Context.bMetadataReady = Identity.bPublished;
			const uint64 Cycle = FPlatformTime::Cycles64();
			const uint64 NavDataId = Identity.Id;
			const uint64 PathId = RecordedPath->Id;
			const uint32 Revision = RecordedPath->Revision;
			FPathfindingInvalidation Invalidation;
			Invalidation.NavDataId = NavDataId;
			Invalidation.PathId = PathId;
			Invalidation.Revision = Revision;
			for (const FCachedPathfindingTile& Tile : RecordedPath->Tiles)
			{
				if (ChangedTiles.Contains(FNavTileRef(Tile.Ref)))
				{
					Invalidation.Tiles.Add(Tile);
				}
			}

			PublishWithClock(Context, [Cycle, Invalidation = MoveTemp(Invalidation)](const FPathfindingClock& Clock) mutable
			{
				Invalidation.RecordingTime = Clock.At(Cycle);
#if WITH_DEV_AUTOMATION_TESTS
				PathfindingState->LastInvalidation = Invalidation;
#endif
				TArray<int32> Coordinates;
				for (const FPathfindingChangedTile& Tile : Invalidation.Tiles)
				{
					Coordinates.Append({Tile.Coordinates.X, Tile.Coordinates.Y, Tile.bHasCoordinates ? 1 : 0});
				}

				UE_TRACE_MINIMAL_LOG(NavigationPathfinding, PathInvalidated, NavigationPathfindingChannel)
					<< PathInvalidated.PayloadVersion(PathfindingPayloadVersion) << PathInvalidated.NavDataId(Invalidation.NavDataId)
					<< PathInvalidated.PathId(Invalidation.PathId) << PathInvalidated.Revision(Invalidation.Revision)
					<< PathInvalidated.RecordingTime(Invalidation.RecordingTime) << PathInvalidated.TileCount(Invalidation.Tiles.Num())
					<< PathInvalidated.Coordinates(Coordinates.GetData(), Coordinates.Num());
			});
		}
#endif
	};

	static FPathfindingRecorder PathfindingRecorder;

	static void InvalidateRecordingEpoch(bool bRegisterObserver)
	{
		// Callbacks already inside the observer read scope must stop publishing before its writer can drain them.
		ActiveEpochInvalidations.fetch_add(1, std::memory_order_acq_rel);
		if (bRegisterObserver)
		{
			FScopeLock Lock(&PathfindingLock);
			if (!PathfindingState)
			{
				PathfindingState = MakeUnique<FPathfindingCollectionState>();
#if WITH_DEV_AUTOMATION_TESTS
				++CollectionAllocations;
#endif
				if (IsInGameThread())
				{
					for (TObjectIterator<UWorld> World; World; ++World)
					{
						if (!World->HasAnyFlags(RF_ClassDefaultObject))
						{
							SampleWorldClock(*World);
						}
					}
				}
			}
		}

		InvalidatePathfindingObserverEpoch(PathfindingRecorder);
		ClearNavigationPathTileRequests();
		if (bRegisterObserver && !bObserverRegistered)
		{
			bObserverRegistered = RegisterPathfindingObserver(PathfindingRecorder);
			if (!bObserverRegistered)
			{
				FScopeLock Lock(&PathfindingLock);
				PathfindingState.Reset();
			}
		}
		ActiveEpochInvalidations.fetch_sub(1, std::memory_order_release);
	}

	static void RefreshWorldClock(UWorld* World, ELevelTick TickType, float TickDelta)
	{
#if OBJECT_TRACE_ENABLED
		const uint64 WorldId = FObjectTrace::GetObjectId(World);
		FScopeLock Lock(&PathfindingLock);
		if (PathfindingState)
		{
			SampleWorldClock(World, true, TickType, TickDelta);
			const FPathfindingClock Clock = PathfindingState->WorldClocks.FindChecked(WorldId).Samples.Last();
			for (TPair<TWeakObjectPtr<const UObject>, FIdentityEntry>& Identity : PathfindingState->Identities)
			{
				if (Identity.Value.bHasClock && Identity.Value.Clock.WorldId == WorldId)
				{
					Identity.Value.Clock = Clock;
				}
			}
		}
#endif
	}

	void PollNavigationPathfindingRecording()
	{
		FScopeLock LifecycleLock(&PathfindingLifecycleLock);
		if (!IsNavigationInsightsEnabled() || !IsNavigationPathfindingEnabled())
		{
			StopNavigationPathfindingRecordingLocked();
			return;
		}

		if (bNewRecordingEpochPending.exchange(false, std::memory_order_acq_rel))
		{
			InvalidateRecordingEpoch();
		}
		if (!TraceConnectionHandle.IsValid())
		{
			TraceConnectionHandle = FTraceAuxiliary::OnTraceStarted.AddLambda(
				[](FTraceAuxiliary::EConnectionType, const FString&)
			{
				// Delegate removal holds the lifecycle lock, so callbacks must not acquire it or register an observer.
				InvalidateRecordingEpoch(false);
			});
		}
		{
			FScopeLock Lock(&PathfindingLock);
			if (!PathfindingState)
			{
				PathfindingState = MakeUnique<FPathfindingCollectionState>();
#if WITH_DEV_AUTOMATION_TESTS
				++CollectionAllocations;
#endif
			}
			if (PathfindingState->bIdentityBaselinePending)
			{
#if WITH_NAVIGATION_INSIGHTS_REWIND
				const ::RewindDebugger::FRewindDebuggerRuntime* const Runtime =
					::RewindDebugger::FRewindDebuggerRuntime::Instance();
				PathfindingState->RecordingTimeSource = Runtime ? Runtime->GetRecordingTimeSource().ToSharedPtr() : nullptr;
#endif
				for (TObjectIterator<UWorld> World; World; ++World)
				{
					if (!World->HasAnyFlags(RF_ClassDefaultObject))
					{
						SampleWorldClock(*World);
					}
				}

				for (TObjectIterator<ANavigationData> NavData; NavData; ++NavData)
				{
					if (!NavData->HasAnyFlags(RF_ClassDefaultObject))
					{
						FindIdentity(*NavData);
					}
				}
				PathfindingState->bIdentityBaselinePending = false;
			}
		}
		if (!bObserverRegistered)
		{
			bObserverRegistered = RegisterPathfindingObserver(PathfindingRecorder);
		}

		if (!bObserverRegistered)
		{
			FScopeLock Lock(&PathfindingLock);
			PathfindingState.Reset();
		}
		else if (!WorldClockHandle.IsValid())
		{
			WorldClockHandle = FWorldDelegates::OnWorldTickStart.AddStatic(&RefreshWorldClock);
			WorldInitializationClockHandle = FWorldDelegates::OnPostWorldInitialization.AddLambda(
				[](UWorld* World, const UWorld::InitializationValues)
				{
					RefreshWorldClock(World, LEVELTICK_TimeOnly, 0.f);
				});
		}
	}

	void PollNavigationPathfindingIdentities()
	{
		FScopeLock Lock(&PathfindingLock);
		if (!PathfindingState)
		{
			return;
		}

#if OBJECT_TRACE_ENABLED
		TArray<TStrongObjectPtr<const UWorld>> WorldsToRefresh;
		for (const TPair<uint64, FWorldClockHistory>& History : PathfindingState->WorldClocks)
		{
			TStrongObjectPtr<const UWorld> World = History.Value.World.Pin();
			if (World && History.Key != FObjectTrace::GetObjectId(World.Get()))
			{
				WorldsToRefresh.Add(MoveTemp(World));
			}
		}
		for (const TStrongObjectPtr<const UWorld>& World : WorldsToRefresh)
		{
			SampleWorldClock(World.Get());
		}
#endif

		for (auto Identity = PathfindingState->Identities.CreateIterator(); Identity; ++Identity)
		{
			if (Identity.Key().IsExplicitlyNull())
			{
				continue;
			}
			if (!Identity.Key().IsValid())
			{
				if (!Identity.Value().bPublished)
				{
					PublishIdentity(Identity.Key(), Identity.Value());
				}
			}
			else
			{
				RefreshIdentity(Identity.Key(), Identity.Value());
			}
		}

		const auto HasMetadata = [](const TWeakObjectPtr<const UObject>& Object, uint64 Id)
		{
			return Object.IsExplicitlyNull() || PathfindingState->PublishedIdentityIds.Contains(Id);
		};
		const auto RefreshMetadata = [&HasMetadata](FQueryContext& Context)
		{
			Context.bOwnerMetadataReady |= HasMetadata(Context.OwnerObject, Context.OwnerId);
			Context.bNavDataMetadataReady |= HasMetadata(Context.NavigationObject, Context.NavDataId);
			Context.bMetadataReady = Context.bOwnerMetadataReady && Context.bNavDataMetadataReady;
		};
		for (TPair<uint64, FQueryContext>& Query : PathfindingState->Queries)
		{
			RefreshMetadata(Query.Value);
		}
		for (FDeferredPublication& Deferred : PathfindingState->DeferredPublications)
		{
			RefreshMetadata(Deferred.Context);
		}

		PathfindingState->DeferredPublications.RemoveAll([&HasMetadata](FDeferredPublication& Deferred)
		{
			FQueryContext& Context = Deferred.Context;
			ResolveCapturedClock(Context);
			if (Context.bClockUnavailable)
			{
				UE_LOGF(LogNavigationPathfindingRecorder, Log, "Discarding a pathfinding publication captured before its first world clock sample.");
				return true;
			}
			if ((Context.bOwnerMetadataReady || HasMetadata(Context.OwnerObject, Context.OwnerId))
				&& (Context.bNavDataMetadataReady || HasMetadata(Context.NavigationObject, Context.NavDataId)))
			{
				if (Context.bClockReady)
				{
					Deferred.Publish(Context.Clock);
					return true;
				}
			}
			// A clock object destroyed before its first publication has no recoverable world clock.
			return Context.bClockUnavailable || (!Context.bClockReady && !Context.ClockObject.IsValid());
		});
		for (auto History = PathfindingState->WorldClocks.CreateIterator(); History; ++History)
		{
			const UWorld* const World = History.Value().World.Get();
			bool bObsolete = !World;
#if OBJECT_TRACE_ENABLED
			bObsolete |= World && History.Key() != FObjectTrace::GetObjectId(World);
#endif
			if (bObsolete)
			{
				History.RemoveCurrent();
			}
		}
		for (auto Identity = PathfindingState->Identities.CreateIterator(); Identity; ++Identity)
		{
			if (!Identity.Key().IsExplicitlyNull() && !Identity.Key().IsValid())
			{
				Identity.RemoveCurrent();
			}
		}

		TSet<uint64> ReferencedIdentityIds;
		for (const TPair<TWeakObjectPtr<const UObject>, FIdentityEntry>& Identity : PathfindingState->Identities)
		{
			if (Identity.Value.bPublished)
			{
				ReferencedIdentityIds.Add(Identity.Value.Id);
			}
			if (Identity.Value.bWorkerOwnerPublished)
			{
				ReferencedIdentityIds.Add(Identity.Value.WorkerOwnerId);
			}
		}
		const auto KeepContextIdentities = [&ReferencedIdentityIds](const FQueryContext& Context)
		{
			ReferencedIdentityIds.Add(Context.OwnerId);
			ReferencedIdentityIds.Add(Context.NavDataId);
		};
		for (const TPair<uint64, FQueryContext>& Query : PathfindingState->Queries)
		{
			KeepContextIdentities(Query.Value);
		}
		for (const FDeferredPublication& Deferred : PathfindingState->DeferredPublications)
		{
			KeepContextIdentities(Deferred.Context);
		}
		for (auto IdentityId = PathfindingState->PublishedIdentityIds.CreateIterator(); IdentityId; ++IdentityId)
		{
			if (!ReferencedIdentityIds.Contains(*IdentityId))
			{
				IdentityId.RemoveCurrent();
			}
		}

		for (auto Path = PathfindingState->Paths.CreateIterator(); Path; ++Path)
		{
			if (!Path.Value().WeakPath.IsValid())
			{
				Path.RemoveCurrent();
			}
		}
	}

	void StopNavigationPathfindingRecording()
	{
		FScopeLock LifecycleLock(&PathfindingLifecycleLock);
		StopNavigationPathfindingRecordingLocked();
	}

	static void StopNavigationPathfindingRecordingLocked()
	{
		UnregisterPathfindingObserver(PathfindingRecorder);
		bObserverRegistered = false;
		FWorldDelegates::OnWorldTickStart.Remove(WorldClockHandle);
		WorldClockHandle.Reset();
		FWorldDelegates::OnPostWorldInitialization.Remove(WorldInitializationClockHandle);
		WorldInitializationClockHandle.Reset();
		FTraceAuxiliary::OnTraceStarted.Remove(TraceConnectionHandle);
		TraceConnectionHandle.Reset();
		FScopeLock Lock(&PathfindingLock);
		// DeferredPublications without a published world clock cannot be recovered after recording stops.
		PathfindingState.Reset();
	}

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationPathfindingRecorderTestAccess.inl"
#endif
}

