// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneData.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Async/UniqueLock.h"
#include "Misc/Timespan.h"
#include "Tasks/Task.h"
#include <atomic>

namespace SceneData
{
#if SCENE_DATA_DEBUG_ACCESS_RACES_DYNAMIC

template <typename TransformFunc>
void FBaseDataArray::TransitionState(TransformFunc&& Transform) const
{
	uint64 Current = AccessState.load(std::memory_order_acquire);
	for (;;)
	{
		const uint32 WriterId    = UnpackWriter(Current);
		const uint32 ReaderId    = UnpackReaderContext(Current);
		const uint32 WriterCount = UnpackWriterCount(Current);
		const uint32 ReaderCount = UnpackReaderCount(Current);
		const uint64 Desired = Transform(WriterId, ReaderId, WriterCount, ReaderCount);
		if (AccessState.compare_exchange_weak(Current, Desired,
				std::memory_order_acq_rel /* publish on success */,
				std::memory_order_acquire /* reload on failure */))
		{
			return;
		}
	}
}

void FBaseDataArray::BeginRead(uint32 DebugId) const
{
	check(DebugId != 0);
	TransitionState([DebugId](uint32 WriterId, uint32 ReaderId, uint32 WriterCount, uint32 ReaderCount) -> uint64
	{
		check(ReaderCount < CountMask);                           // overflow guard
		if (WriterCount == 0)
		{
			// No writer: track ReaderId iff all current readers share one id.
			const uint32 NewReaderId =
				(ReaderCount == 0)       ? DebugId :              // first reader
				(ReaderId    == DebugId) ? DebugId :              // still all same
					                        0;                     // now mixed
			return Pack(0, NewReaderId, 0, ReaderCount + 1);
		}
		// Writer active: any same-id reader allowed (no other id can BeginRead here).
		checkf(WriterId == DebugId, TEXT("WriterId=%d, DebugId=%d"), WriterId, DebugId);
		checkf(ReaderCount == 0 || ReaderId == DebugId, TEXT("ReaderCount=%d,ReaderId=%dDebugId=%d"),ReaderCount,ReaderId,DebugId);
		return Pack(WriterId, DebugId, WriterCount, ReaderCount + 1);
	});
}

void FBaseDataArray::EndRead(uint32 DebugId) const
{
	check(DebugId != 0);
	TransitionState([DebugId](uint32 WriterId, uint32 ReaderId, uint32 WriterCount, uint32 ReaderCount) -> uint64
	{
		check(ReaderCount > 0);
		if (WriterCount > 0)
		{
			checkf(WriterId == DebugId, TEXT("WriterId=%d, DebugId=%d"), WriterId, DebugId);
			checkf(ReaderId == DebugId, TEXT("ReaderId=%d, DebugId=%d"), ReaderId, DebugId); // writer-active ⇒ readers are all `DebugId`
		}
		// Clear ReaderId only when the last reader leaves; otherwise keep as-is
		// (all-same stays all-same; mixed stays mixed — we don't try to recover from mixed).
		const uint32 NewReaderId = (ReaderCount == 1) ? 0 : ReaderId;
		return Pack(WriterId, NewReaderId, WriterCount, ReaderCount - 1);
	});
}

void FBaseDataArray::BeginWrite(uint32 DebugId)
{
	check(DebugId != 0);
	TransitionState([DebugId](uint32 WriterId, uint32 ReaderId, uint32 WriterCount, uint32 ReaderCount) -> uint64
	{
		check(WriterCount < CountMask);                           // overflow guard
		if (WriterCount > 0)
		{
			// Nested write — same id.
			check(WriterId == DebugId);
			return Pack(WriterId, ReaderId, WriterCount + 1, ReaderCount);
		}
		// First write: writer slot must be free; promotion allowed across any number of same-id readers.
		checkf(WriterId    == 0, TEXT("WriterId=%d"), WriterId);
		checkf(ReaderCount == 0 || ReaderId == DebugId, TEXT("ReaderCount=%d,ReaderId=%dDebugId=%d"),ReaderCount,ReaderId,DebugId);
		return Pack(DebugId, ReaderId, 1, ReaderCount);
	});
}

void FBaseDataArray::EndWrite(uint32 DebugId)
{
	check(DebugId != 0);
	TransitionState([DebugId](uint32 WriterId, uint32 ReaderId, uint32 WriterCount, uint32 ReaderCount) -> uint64
	{
		check(WriterCount > 0);
		check(WriterId == DebugId);                               // matching writer
		if (WriterCount > 1)
		{
			// Inner end — keep writer slot held.
			return Pack(WriterId, ReaderId, WriterCount - 1, ReaderCount);
		}
		// Outermost end — release writer slot; any remaining readers must be same id.
		checkf(ReaderCount == 0 || ReaderId == DebugId, TEXT("ReaderCount=%d,ReaderId=%dDebugId=%d"),ReaderCount,ReaderId,DebugId);
		return Pack(0, ReaderId, 0, ReaderCount);
	});
}
#endif

#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT

static bool GSceneDataEnsureAlways = false;
static FAutoConsoleVariableRef CVarSceneDataEnsureAlways(
	TEXT("r.SceneData.EnsureAlways"),
	GSceneDataEnsureAlways,
	TEXT("When enabled, SceneData access-validation ensures fire on every violation instead of once per call site."));

// Need to suppress these because DO_ENSURE && !USING_CODE_ANALYSIS makes the to sides of the ? identical causing incorrect analysis errors
//-V:SCENE_DATA_ENSURE_MSGF:583
// Access-validation ensure: once per call site by default, every violation with r.SceneData.EnsureAlways.
#define SCENE_DATA_ENSURE_MSGF(Cond, Format, ...) \
	(GSceneDataEnsureAlways ? ensureAlwaysMsgf(Cond, Format, ##__VA_ARGS__) : ensureMsgf(Cond, Format, ##__VA_ARGS__))

#endif // SCENE_DATA_VALIDATE_ACCESS_CONTEXT

FBaseAccessContext::FBaseAccessContext(FDependencyManager& InDependencyManager)
	: DependencyManager(InDependencyManager)
	, ContextId(1u)
{
}

FBaseAccessContext::FBaseAccessContext(FDependencyManager& InDependencyManager, FTaskAccessRights& InAccessRights)
	: DependencyManager(InDependencyManager)
	, AccessRights(&InAccessRights)
	, ContextId(++InDependencyManager.CurrentContextId)
{
}


void FBaseAccessContext::BeginReadAccess(int32 ResourceId, ESyncMode SyncMode)
{
	if (IsRoot())
	{
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
		if (IsParallelAccess())
		{
			// A parallel body must never synchronize: workers cannot wait (deadlock-prone, and the wait path
			// is render-thread-only), and the launching thread synced before going wide. Validate only.
			SCENE_DATA_ENSURE_MSGF(!DependencyManager.IsWaitRequiredForRead(ResourceId),
				TEXT("SceneData: Read from a parallel body while a task is still pending on %s; the launching thread must sync (e.g. take the view) before the parallel loop."),
				*DependencyManager.GetResourceDebugString(ResourceId));
			return;
		}

		const bool bWaited = DependencyManager.WaitForResoureRead(ResourceId);

		// A validate-only access must never need synchronization; the caller is missing an explicit Wait.
		SCENE_DATA_ENSURE_MSGF(SyncMode == ESyncMode::SyncAndValidate || !bWaited,
			TEXT("SceneData: unsynchronized (validate-only) Read had to wait on a pending task; missing explicit Wait for %s."),
			*DependencyManager.GetResourceDebugString(ResourceId));
#else
		DependencyManager.WaitForResoureRead(ResourceId);
#endif
	}
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
	else
	{
		SCENE_DATA_ENSURE_MSGF(AccessRights->EnabledReaders[ResourceId] || AccessRights->EnabledWriters[ResourceId],
			TEXT("%s"), *DependencyManager.BuildAccessViolationMessage(ResourceId, /*bWriteAccess*/ false, *AccessRights));
	}
#endif
}

void FBaseAccessContext::BeginWriteAccess(int32 ResourceId, ESyncMode SyncMode)
{
	if (IsRoot())
	{
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
		if (IsParallelAccess())
		{
			// See BeginReadAccess: parallel bodies validate instead of waiting.
			SCENE_DATA_ENSURE_MSGF(!DependencyManager.IsWaitRequiredForWrite(ResourceId),
				TEXT("SceneData: Write from a parallel body while a task is still pending on %s; the launching thread must sync (e.g. take the write view) before the parallel loop."),
				*DependencyManager.GetResourceDebugString(ResourceId));
			return;
		}

		const bool bWaited = DependencyManager.WaitForResoureWrite(ResourceId);

		// A validate-only access must never need synchronization; the caller is missing an explicit Wait.
		SCENE_DATA_ENSURE_MSGF(SyncMode == ESyncMode::SyncAndValidate || !bWaited,
			TEXT("SceneData: unsynchronized (validate-only) Write had to wait on a pending task; missing explicit Wait for %s."),
			*DependencyManager.GetResourceDebugString(ResourceId));
#else
		DependencyManager.WaitForResoureWrite(ResourceId);
#endif
	}
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
	else
	{
		SCENE_DATA_ENSURE_MSGF(AccessRights->EnabledWriters[ResourceId],
			TEXT("%s"), *DependencyManager.BuildAccessViolationMessage(ResourceId, /*bWriteAccess*/ true, *AccessRights));
	}
#endif
}

#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT

FString FDependencyManager::GetResourceDebugString(int32 ResourceId) const
{
	UE::TUniqueLock Lock(ResourceIdLock);
	if (!ResourceDebugInfos.IsValidIndex(ResourceId))
	{
		return FString::Printf(TEXT("<unknown> [resource %d]"), ResourceId);
	}
	const FResourceDebugInfo& Info = ResourceDebugInfos[ResourceId];
	if (Info.SlotInOwner == INDEX_NONE)
	{
		return FString::Printf(TEXT("%s<%s> [resource %d]"), Info.OwnerTypeName, Info.DataTypeName, ResourceId);
	}
	return FString::Printf(TEXT("%s / %s [resource %d, slot %d]"), Info.OwnerTypeName, Info.DataTypeName, ResourceId, Info.SlotInOwner);
}

FString FDependencyManager::BuildAccessViolationMessage(int32 ResourceId, bool bWriteAccess, const FTaskAccessRights& AccessRights) const
{
	TStringBuilder<1024> Message;
	Message.Append(TEXT("SceneData: task accessed a resource its parameters do not declare (continuing unsynchronized).\n"));
	Message.Appendf(TEXT("  Attempted       : %s %s\n"), bWriteAccess ? TEXT("Write") : TEXT("Read"), *GetResourceDebugString(ResourceId));
	if (bWriteAccess && AccessRights.EnabledReaders.IsValidIndex(ResourceId) && AccessRights.EnabledReaders[ResourceId])
	{
		Message.Append(TEXT("                    (declared Read-only by this task; change .Read() to .Write() in the parameter declaration)\n"));
	}

	auto AppendDeclared = [&Message, this](const TCHAR* Label, const TBitArray<TInlineAllocator<8>>& Mask)
	{
		Message.Appendf(TEXT("  %s :"), Label);
		bool bAny = false;
		for (TConstSetBitIterator<TInlineAllocator<8>> It(Mask); It; ++It)
		{
			Message.Appendf(TEXT("%s %s"), bAny ? TEXT(",") : TEXT(""), *GetResourceDebugString(It.GetIndex()));
			bAny = true;
		}
		if (!bAny)
		{
			Message.Append(TEXT(" (none)"));
		}
		Message.Append(TEXT("\n"));
	};
	AppendDeclared(TEXT("Declared reads "), AccessRights.EnabledReaders);
	AppendDeclared(TEXT("Declared writes"), AccessRights.EnabledWriters);

	Message.Appendf(TEXT("  Parameters from : %hs(%u)\n"), AccessRights.DeclarationFile, AccessRights.DeclarationLine);
	Message.Appendf(TEXT("  Task            : %s"), AccessRights.TaskDebugName ? AccessRights.TaskDebugName : TEXT("<unnamed>"));
	return FString(Message);
}

#endif // SCENE_DATA_VALIDATE_ACCESS_CONTEXT

namespace
{
	thread_local const FExternalAccessContextContainer* GExternalAccessContexts = nullptr;
}

const FExternalAccessContextContainer*& GetExternalAccessContextsRef()
{
	return GExternalAccessContexts;
}

#if SCENE_DATA_DEBUG_ACCESS_RACES_DYNAMIC

namespace
{
	thread_local uint16 GDebugId          = 0;   // scope-pushed value (0 = unset)
	thread_local uint16 GThreadDebugIndex = 0;   // lazy per-thread index (0 = unassigned)
	std::atomic<uint16> GThreadDebugIndexCounter{ 1 };   // first thread gets 1; 0 reserved
}

uint16& GetDebugIdRef()
{
	return GDebugId;
}

uint16 GetEffectiveDebugId()
{
	if (GDebugId != 0)
	{
		return GDebugId;
	}
	if (GThreadDebugIndex == 0)
	{
		const uint16 NewIndex = GThreadDebugIndexCounter.fetch_add(1, std::memory_order_relaxed);
		checkf(NewIndex != 0,
			TEXT("SceneData thread-local debug-id counter exhausted (>65534 threads); widen the field"));
		GThreadDebugIndex = NewIndex;
	}
	return GThreadDebugIndex;
}

UE::FInheritedContextExtension& GetDebugIdExtension()
{
	static UE::FInheritedContextExtension Ext = UE::MakeInheritedContextExtension(&GetDebugIdRef);
	return Ext;
}

// Always-active so every UE::Tasks::Launch / ParallelFor captures GDebugId via inherited-context.
static UE::FInheritedContextExtensionScope GDebugIdGlobalScope(GetDebugIdExtension());

#endif

uint32 FExternalAccessContextContainer::AllocateManagerTypeIndex(const TCHAR* ManagerTypeName)
{
	static FCriticalSection IndexLock;
	static TMap<FString, uint32> NameToIndex;
	static uint32 NextIndex = 0;

	FScopeLock Lock(&IndexLock);
	const FString Key(ManagerTypeName);
	if (const uint32* Found = NameToIndex.Find(Key))
	{
		return *Found;
	}
	const uint32 Index = NextIndex++;
	checkf(Index < (uint32)MaxManagerTypes, TEXT("Raise SceneData::MaxManagerTypes (current=%d, type=%s)"), MaxManagerTypes, ManagerTypeName);
	NameToIndex.Emplace(Key, Index);
	return Index;
}

FDependencyManager& FDependencyManager::GetGlobal()
{
	static FDependencyManager GlobalDependencyManager;
	return GlobalDependencyManager;
}

FSyncScope::FSyncScope(FDependencyManager& InDependencyManager)
	: DependencyManager(InDependencyManager)
	, Outer(InDependencyManager.CurrentSyncScope)
	, FirstTaskIndex(InDependencyManager.Tasks.Num())
{
	check(IsInRenderingThread());
	DependencyManager.CurrentSyncScope = this;
}

FSyncScope::~FSyncScope()
{
	check(IsInRenderingThread());
	check(DependencyManager.CurrentSyncScope == this);
	// The outermost close resets the tracking state, whose precondition is that every task in the list is complete;
	// waiting from 0 rather than FirstTaskIndex enforces that even for a launch that slipped past the scope check.
	const int32 WaitFromIndex = Outer != nullptr ? FirstTaskIndex : 0;
	if (WaitFromIndex < DependencyManager.Tasks.Num())
	{
		UE::Tasks::Wait(MakeArrayView(DependencyManager.Tasks).RightChop(WaitFromIndex));
	}
	DependencyManager.CurrentSyncScope = Outer;
	if (Outer == nullptr)
	{
		DependencyManager.ResetTrackingState();
	}
}

FDependencyManager::~FDependencyManager()
{
	CheckIdle();
}

void FDependencyManager::CheckIdle() const
{
	checkf(CurrentSyncScope == nullptr, TEXT("SceneData: a sync scope is still open."));
	checkf(Tasks.IsEmpty() && ResourceEvents.IsEmpty(), TEXT("SceneData: %d tasks and %d events still tracked."), Tasks.Num(), ResourceEvents.Num());
	checkf(AllocatedResourceIds.Find(true) == INDEX_NONE, TEXT("SceneData: %d resource IDs still allocated; a lifetime domain outlived shutdown."), AllocatedResourceIds.CountSetBits());
}

int32 FDependencyManager::AllocateResourceId(const TCHAR* OwnerTypeName, const TCHAR* DataTypeName, int32 SlotInOwner)
{
	UE::TUniqueLock Lock(ResourceIdLock);
	int32 ResourceId = AllocatedResourceIds.FindAndSetFirstZeroBit();
	if (ResourceId == INDEX_NONE)
	{
		ResourceId = AllocatedResourceIds.Add(true);
		NumResourceIds.store(AllocatedResourceIds.Num(), std::memory_order_relaxed);
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
		ResourceDebugInfos.SetNum(AllocatedResourceIds.Num());
#endif
	}
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
	ResourceDebugInfos[ResourceId] = FResourceDebugInfo{ OwnerTypeName, DataTypeName, SlotInOwner };
#endif
	return ResourceId;
}

void FDependencyManager::FreeResourceId(int32 ResourceId)
{
	check(IsInRenderingThread());
	checkf(CurrentSyncScope == nullptr, TEXT("Releasing a SceneData resource ID inside an FSyncScope; tasks launched in the scope could still refer to it."));
	UE::TUniqueLock Lock(ResourceIdLock);
	check(AllocatedResourceIds[ResourceId]);
	AllocatedResourceIds[ResourceId] = false;
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
	ResourceDebugInfos[ResourceId] = FResourceDebugInfo{};
#endif
}

void FDependencyManager::WaitAndClear(const FResourceEvent& Event)
{
	check(IsInRenderingThread());
	UE::Tasks::FTask& Task = Tasks[Event.TaskId];
	if (Task.IsValid())
	{
		Task.Wait();
		Task = UE::Tasks::FTask();
	}
}

void FDependencyManager::ResetTrackingState()
{
	check(IsInRenderingThread());
	// Only the outermost scope close resets, after waiting every task in Tasks, so no live task holds pointers into ChildContextStorage.
	check(CurrentSyncScope == nullptr);
	ChildContextStorage.BulkDelete();

	ResourceEvents.Reset();
	// Resource IDs are stable across frames; re-establish defaulted head state for all allocated IDs.
	ResourceHeadState.Reset();
	ResourceHeadState.SetNum(GetNumResourceIds());
	Tasks.Reset();
	CurrentContextId = 1u;
}

bool FDependencyManager::bSuppressRootContextValidation = true;
bool FDependencyManager::bForceParallelTasks = false;
bool FBaseDataManager::bLogRootContextWaits = false;
bool FBaseDataManager::bLogOutsideUpdateWrites = false;

static float GSceneDataInlineWaitTimeout = 10.0f;
static FAutoConsoleVariableRef CVarSceneDataInlineWaitTimeout(
	TEXT("r.SceneData.InlineWaitTimeout"),
	GSceneDataInlineWaitTimeout,
	TEXT("Seconds a SceneData task running inline waits on its prerequisites before reporting a likely deadlock. 0 disables the report."));

void Detail::WaitForInlinePrerequisites(const TArray<UE::Tasks::FTask>& Prerequisites, const TCHAR* TaskDebugName)
{
	if (Prerequisites.IsEmpty())
	{
		return;
	}

	const float TimeoutSeconds = GSceneDataInlineWaitTimeout;
	if (TimeoutSeconds > 0.0f)
	{
		const bool bCompleted = UE::Tasks::Wait(Prerequisites, FTimespan::FromSeconds(TimeoutSeconds));
		ensureMsgf(bCompleted, TEXT("SceneData: inline task '%s' waited over %.1fs on its prerequisites. Without parallel renderer tasks it runs on the launching thread, so a prerequisite that thread completes later deadlocks it."), TaskDebugName ? TaskDebugName : TEXT("<unnamed>"), TimeoutSeconds);
		if (bCompleted)
		{
			return;
		}
	}

	UE::Tasks::Wait(Prerequisites);
}

bool FDependencyManager::WaitForResoureRead(int32 ResourceId)
{
	// Off-RT call to root context (only path that leads to this function), suppress checks to allow legacy tasks to access data unsafely.
	if (bSuppressRootContextValidation && !IsInRenderingThread())
	{
		return false;
	}

	check(IsInRenderingThread());

	// Allocated since the head state last caught up (ProcessDependencies / ResetTrackingState): no events yet, nothing to wait for.
	if (!ResourceHeadState.IsValidIndex(ResourceId))
	{
		return false;
	}

	if (UNLIKELY(FBaseDataManager::bLogRootContextWaits))
	{
		FDebug::DumpStackTraceToLog(TEXT("Root context wait-on-demand triggered (read)"), ELogVerbosity::Warning);
	}

	FResourceState& State = ResourceHeadState[ResourceId];
	check(State.WaitState != EWaitState::Write || State.LastWriteEventId != INDEX_NONE);

	// Only need to wait if there's a write event, reads are allowed to run in parallel.
	if (State.WaitState == EWaitState::None || State.LastWriteEventId == INDEX_NONE)
	{
		return false;
	}

	FResourceEvent& LastWriteEvent = ResourceEvents[State.LastWriteEventId];
	check(!LastWriteEvent.bReadEvent);

	// Async readers launched after the last writer leave the state Read while that writer may still run.
	// The state stays Read, so the next writer still finds the pending readers.
	if (State.WaitState == EWaitState::Read)
	{
		const UE::Tasks::FTask& WriterTask = Tasks[LastWriteEvent.TaskId];
		const bool bWriterPending = WriterTask.IsValid() && !WriterTask.IsCompleted();
		WaitAndClear(LastWriteEvent);
		return bWriterPending;
	}

	WaitAndClear(LastWriteEvent);
	State.WaitState = EWaitState::None;
	return true;
}


#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT

bool FDependencyManager::IsWaitRequiredForRead(int32 ResourceId) const
{
	// Allocated since the head state last caught up (ProcessDependencies / ResetTrackingState): no events yet, nothing to wait for.
	if (!ResourceHeadState.IsValidIndex(ResourceId))
	{
		return false;
	}
	const FResourceState& State = ResourceHeadState[ResourceId];
	// Reads only ever wait on a pending write, which the Read state can still have (see WaitForResoureRead).
	if (State.WaitState == EWaitState::None || State.LastWriteEventId == INDEX_NONE)
	{
		return false;
	}
	const UE::Tasks::FTask& Task = Tasks[ResourceEvents[State.LastWriteEventId].TaskId];
	return Task.IsValid() && !Task.IsCompleted();
}

bool FDependencyManager::IsWaitRequiredForWrite(int32 ResourceId) const
{
	// Allocated since the head state last caught up (ProcessDependencies / ResetTrackingState): no events yet, nothing to wait for.
	if (!ResourceHeadState.IsValidIndex(ResourceId))
	{
		return false;
	}
	const FResourceState& State = ResourceHeadState[ResourceId];
	if (State.WaitState == EWaitState::Read)
	{
		for (int32 EventId = State.LastReadEventId; EventId > State.LastWriteEventId; )
		{
			const FResourceEvent& Event = ResourceEvents[EventId];
			const UE::Tasks::FTask& Task = Tasks[Event.TaskId];
			if (Task.IsValid() && !Task.IsCompleted())
			{
				return true;
			}
			EventId = Event.PreviousEventId;
		}
		return false;
	}
	if (State.WaitState == EWaitState::Write)
	{
		const UE::Tasks::FTask& Task = Tasks[ResourceEvents[State.LastWriteEventId].TaskId];
		return Task.IsValid() && !Task.IsCompleted();
	}
	return false;
}

#endif // SCENE_DATA_VALIDATE_ACCESS_CONTEXT

bool FDependencyManager::WaitForResoureWrite(int32 ResourceId)
{
	if (!IsInRenderingThread())
	{
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
		// Writes always require a valid access context: a declared task context, or the root context on the render thread. 
		// The return keeps unchecked builds on the previous suppression behavior rather than racing the head state below.
		SCENE_DATA_ENSURE_MSGF(false, TEXT("SceneData: root-context write access off the render thread; writes require a declared task access context."));
#endif // 
		return false;
	}

	// Allocated since the head state last caught up (ProcessDependencies / ResetTrackingState): no events yet, nothing to wait for.
	if (!ResourceHeadState.IsValidIndex(ResourceId))
	{
		return false;
	}

	if (UNLIKELY(FBaseDataManager::bLogRootContextWaits))
	{
		FDebug::DumpStackTraceToLog(TEXT("Root context wait-on-demand triggered (write)"), ELogVerbosity::Warning);
	}

	FResourceState& State = ResourceHeadState[ResourceId];
	if (State.WaitState == EWaitState::None)
	{
		return false;
	}

	if (State.WaitState == EWaitState::Read)
	{
		check(State.LastReadEventId > State.LastWriteEventId);

		// Relies on the readers having waited for the last writer, which holds only for readers declared with EAccessFlags::Dependency.
		for (int32 EventId = State.LastReadEventId; EventId > State.LastWriteEventId; )
		{
			const FResourceEvent& Event = ResourceEvents[EventId];
			check(Event.bReadEvent);
			WaitAndClear(Event);
			EventId = Event.PreviousEventId;
		}
	}
	else if (State.WaitState == EWaitState::Write)
	{
		check(State.LastWriteEventId != INDEX_NONE);
		WaitAndClear(ResourceEvents[State.LastWriteEventId]);
	}
	// Waited for all the events for this resource.
	State.WaitState = EWaitState::None;

	return true;
}

void FDependencyManager::ProcessDependencies(
	FBaseAccessContext& ChildDepCtx,
	TArray<UE::Tasks::FTask>& Prerequisites,
	int32 TaskId,
	TConstArrayView<FParameter> ReadDeps,
	TConstArrayView<FParameter> WriteDeps,
	bool bIsRunningAsync)
{
	check(IsInRenderingThread());

	// Resources registered since the last reset (scene construction is off the render thread) get their head state here.
	ResourceHeadState.PadToNumDefaulted(GetNumResourceIds());
	ResourceEvents.Reserve(ResourceEvents.Num() + ReadDeps.Num() + WriteDeps.Num());

	auto AddPrereq = [&](UE::Tasks::FTask Task, int32 ResourceId, EAccessFlags Flags)
	{
		if (EnumHasAnyFlags(Flags, EAccessFlags::Dependency))
		{
			Prerequisites.AddUnique(Task);
		}
	};

	// Reads — depend on the latest writer (parallel readers don't see each other). The edge to the
	// last writer must be added regardless of whether the head state is Write or Read: earlier readers
	// flip the state to Read, but later readers still race the same in-flight writer.
	for (FParameter Parameter : ReadDeps)
	{
		const FResourceState& State = ResourceHeadState[Parameter.ResourceId];

		if (State.WaitState != EWaitState::None && State.LastWriteEventId != INDEX_NONE)
		{
			const FResourceEvent& LastWriteEvent = ResourceEvents[State.LastWriteEventId];
			check(!LastWriteEvent.bReadEvent);
			AddPrereq(Tasks[LastWriteEvent.TaskId], Parameter.ResourceId, Parameter.AccessFlags);
		}
	}

	// Writes — depend on every reader since the last writer, OR on the last writer if there
	// have been no readers since.
	for (FParameter Parameter : WriteDeps)
	{
		const FResourceState& State = ResourceHeadState[Parameter.ResourceId];
		if (State.WaitState == EWaitState::Read)
		{
			check(State.LastReadEventId > State.LastWriteEventId);

			for (int32 EventId = State.LastReadEventId; EventId > State.LastWriteEventId; )
			{
				const FResourceEvent& Event = ResourceEvents[EventId];
				check(Event.bReadEvent);
				AddPrereq(Tasks[Event.TaskId], Parameter.ResourceId, Parameter.AccessFlags);
				EventId = Event.PreviousEventId;
			}
		}
		else if (State.WaitState == EWaitState::Write)
		{
			check(State.LastWriteEventId != INDEX_NONE);

			const FResourceEvent& LastWriteEvent = ResourceEvents[State.LastWriteEventId];
			check(!LastWriteEvent.bReadEvent);
			AddPrereq(Tasks[LastWriteEvent.TaskId], Parameter.ResourceId, Parameter.AccessFlags);
		}
	}

	auto AppendReadEvent = [&](int32 ResourceId)
	{
		FResourceState& State = ResourceHeadState[ResourceId];
		int32 NewEventId = ResourceEvents.Add(FResourceEvent{TaskId, State.LastReadEventId, true});
		State.LastReadEventId = NewEventId;
		// An inline read only waits for the last writer; async readers after it may still be running.
		State.WaitState = bIsRunningAsync ? EWaitState::Read : (State.WaitState == EWaitState::Write ? EWaitState::None : State.WaitState);
	};

	// Append new events (after gathering, so a task doesn't depend on itself).
	for (FParameter Parameter : ReadDeps)
	{
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
		ChildDepCtx.AccessRights->EnabledReaders[Parameter.ResourceId] = true;
#endif
		AppendReadEvent(Parameter.ResourceId);
	}

	for (FParameter Parameter : WriteDeps)
	{
#if SCENE_DATA_VALIDATE_ACCESS_CONTEXT
		ChildDepCtx.AccessRights->EnabledWriters[Parameter.ResourceId] = true;
#endif

		// Add as a read event (to make it _not_ a barrier to subsequent reads)
		if (EnumHasAnyFlags(Parameter.AccessFlags, EAccessFlags::RecordAsReadEvent))
		{
			AppendReadEvent(Parameter.ResourceId);
		}
		else
		{
			FResourceState& State = ResourceHeadState[Parameter.ResourceId];
			int32 NewEventId = ResourceEvents.Add(FResourceEvent{TaskId, State.LastWriteEventId, false});
			State.LastWriteEventId = NewEventId;
			State.WaitState = bIsRunningAsync ? EWaitState::Write : EWaitState::None;
		}
	}
}

void FDependencyManager::OnTaskLaunched(int32 TaskId, const UE::Tasks::FTask& Task)
{
	check(IsInRenderingThread());
	check(TaskId == Tasks.Num());
	const bool bIsPending = Task.IsValid() && !Task.IsCompleted();

	if (CurrentSyncScope == nullptr)
	{
		check(!bIsPending);
		ResetTrackingState();
		return;
	}
	// Completed tasks keep their slot so task ids stay aligned with the recorded events.
	Tasks.Emplace(bIsPending ? Task : UE::Tasks::FTask());
}

} // namespace SceneData
