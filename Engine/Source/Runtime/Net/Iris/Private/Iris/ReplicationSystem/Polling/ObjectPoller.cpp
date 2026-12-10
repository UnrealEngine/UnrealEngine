// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectPoller.h"

#include "Async/AsyncWork.h"
#include "Async/TaskGraphInterfaces.h"

#include "Iris/IrisConfigInternal.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationOperations.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationState/ReplicationStateStorage.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/LegacyPushModel.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/Polling/PushModelValidation.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"

#include "Iris/Core/IrisProfiler.h"
#include "Iris/Core/IrisCsv.h"
#include "Iris/Stats/NetStatsContext.h"

#include "Net/Core/DirtyNetObjectTracker/GlobalDirtyNetObjectTracker.h"
#include "Net/Core/Trace/NetTrace.h"
#include "Net/Core/Trace/NetDebugName.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Optional.h"

#include "Tasks/Task.h"

#include "VerseVM/VVMContext.h"

namespace UE::Net::Private
{
namespace CVars
{
	static bool bFilterOutNonDirtyPushBasedObjects = true;
	static FAutoConsoleVariableRef CVarFilterOutNonDirtyPushBasedObjects(
		TEXT("net.Iris.Poll.FilterOutNonDirtyPushBasedObjects"),
		bFilterOutNonDirtyPushBasedObjects,
		TEXT("When true clean objects that only need to be polled when dirty are masked off before the poll loop.")
	);

	static bool bEnableVerbosePollProfiling = false;
	static FAutoConsoleVariableRef CVarEnableVerbosePollProfiling(
		TEXT("net.Iris.Poll.EnableVerboseProfiling"),
		bEnableVerbosePollProfiling,
		TEXT("Enable conditional profiler scopes for polling. Useful to see exactly what properties gets polled in cpu profiler..")
	);

	static int32 GNumPollingTasks = 32;
	static FAutoConsoleVariableRef CvarNumPollingTasks(
		TEXT("net.Iris.NumPollingTasks"),
		GNumPollingTasks,
		TEXT("Number of Tasks that will be created to poll dirty objects in a single frame. Setting to 0 will run Polling Synchronously instead.")
	);

	static int32 GNumWordsPerChunk = 16;
	static FAutoConsoleVariableRef CvarNumWordsToInterleave(
		TEXT("net.Iris.NumWordsToInterleave"),
		GNumWordsPerChunk,
		TEXT("Number of words in a row to interleave before queuing to the next task")
	);

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
	static bool bValidatePushModel = false;
	static FAutoConsoleVariableRef CVarValidatePushModel(
		TEXT("net.Iris.Poll.ValidatePushModel"),
		bValidatePushModel,
		TEXT("When true push based members that are not marked dirty are compared with their last polled value. Modified members are reported once per member and then replicated. Expensive, for debugging only. Requires Iris push model.")
	);
#endif
}

	struct FReplicationPollTaskData
	{
		const FNetBitArrayView ObjectsConsideredForPolling; // Represents the entire set of objects to poll across all tasks, and this Task will Poll a subset of them
		FNetTypeStats* NetTypeStats = nullptr; // Task will use NetTypeStats to get an available ChildNetStatsContext to use for the duration of this Task
		FObjectPoller::FPreUpdateAndPollStats PollStats; // Standalone PollStats object which will be combined with the main instance when tasks are joined
		uint32 CurrentTaskIndex = 0; // Unique index per task, must be contiguous as it is used to define which set of chunks will be processed by this Task
		uint32 BitsPerChunk = 0; // Number of bits are processed in a single chunk, should be at least 1 cache line to avoid false sharing
		uint32 ChunkStride = 0; // When a Chunk has been processed, we move on by ChunkStride which skips over the bits processed by the other tasks
		bool bUsePushModel = false; // Selects between PushModelPollObject and ForcePollObject
		FPushModelValidationCollector PushModelValidationCollector; // Per task collector, reported when tasks are joined

		FReplicationPollTaskData(const FNetBitArrayView& ObjectsConsideredForPollingIn)
		: ObjectsConsideredForPolling(ObjectsConsideredForPollingIn)
		{}
	};

	class FReplicationPollTask
	{
	protected:
		FObjectPoller* Poller = nullptr;
		FReplicationPollTaskData& PollTaskData;
		FReplicationSystemInternal* ReplicationSystemInternal = nullptr;

	public:
		

		FReplicationPollTask(
			FObjectPoller* InPoller,
			FReplicationPollTaskData& InPollTaskData,
			FReplicationSystemInternal* InReplicationSystemInternal
		)
			: Poller(InPoller)
			, PollTaskData(InPollTaskData)
			, ReplicationSystemInternal(InReplicationSystemInternal)
		{
		}

		void DoTask() const
		{
			check(ReplicationSystemInternal->IsInParallelPhase());

			IRIS_CSV_PROFILER_SCOPE(Iris, ReplicationPollAndCopyTask);

			IRIS_PROFILER_SCOPE_CONDITIONAL(PollAndCopyPushBased, PollTaskData.bUsePushModel);
			IRIS_PROFILER_SCOPE_CONDITIONAL(ForcePollAndCopy, !PollTaskData.bUsePushModel);

			FNetStatsContext* ChildNetStatsContext = PollTaskData.NetTypeStats->AcquireChildNetStatsContext();
			FPushModelValidationCollector* ValidationCollector = Poller->bValidatePushModel ? &PollTaskData.PushModelValidationCollector : nullptr;

			//Set up the lambda to use for polling, selecting a different one for PushModel or ForcePoll
			auto PushModelPoll = [this, ChildNetStatsContext, ValidationCollector](uint32 ObjectIndex)
				{
					Poller->PushModelPollObject(ObjectIndex, ChildNetStatsContext, PollTaskData.PollStats, ValidationCollector);
				};
			auto ForcePoll = [this, ChildNetStatsContext](uint32 ObjectIndex)
				{
					Poller->ForcePollObject(ObjectIndex, ChildNetStatsContext, PollTaskData.PollStats);
				};

			// Named TFunctionRefs needed to give the ternary a common type
			TFunctionRef<void(uint32 ObjectIndex)> PushModelPollFunc = PushModelPoll;
			TFunctionRef<void(uint32 ObjectIndex)> ForcePollFunc = ForcePoll;
			TFunctionRef<void(uint32 ObjectIndex)> PollingLambdaFunc = PollTaskData.bUsePushModel ? PushModelPollFunc : ForcePollFunc;

			//   For each Task, we want to take the objects list and process it based on
			//Chunks of a specific size, and interleave these Chunks between tasks
			//   This is more balanced than dividing into contiguous chunks as the object bit array
			//ends up with long sets of 0 values that would result in some very short tasks
			uint32 CurrentBit = PollTaskData.CurrentTaskIndex * PollTaskData.BitsPerChunk;

			while (CurrentBit < PollTaskData.ObjectsConsideredForPolling.GetNumBits())
			{
				const uint32 ObjectIndexRangeStart = CurrentBit;
				uint32 ObjectIndexRangeEnd = CurrentBit + PollTaskData.BitsPerChunk - 1;

				if (ObjectIndexRangeEnd >= PollTaskData.ObjectsConsideredForPolling.GetNumBits())
				{
					ObjectIndexRangeEnd = PollTaskData.ObjectsConsideredForPolling.GetNumBits();
				}

				
				PollTaskData.ObjectsConsideredForPolling.ForAllSetBitsInRange(ObjectIndexRangeStart, ObjectIndexRangeEnd, PollingLambdaFunc);
				
				//Move the CurrentBit on by ChunkStride so we access the next part of the array which is designated for this Task to process
				CurrentBit += PollTaskData.ChunkStride;
			}

			PollTaskData.NetTypeStats->ReleaseChildNetStatsContext(ChildNetStatsContext);
		}
	};

FObjectPoller::FObjectPoller(const FInitParams& InitParams)
	: ObjectReplicationBridge(InitParams.ObjectReplicationBridge)
	, ReplicationSystemInternal(InitParams.ReplicationSystemInternal)
	, LocalNetRefHandleManager(ReplicationSystemInternal->GetNetRefHandleManager())
	, NetStatsContext(nullptr)
	, ReplicatedInstances(LocalNetRefHandleManager.GetReplicatedInstances())
	, AccumulatedDirtyObjects(ReplicationSystemInternal->GetDirtyNetObjectTracker().GetAccumulatedDirtyNetObjects())
	, DirtyObjectsToQuantize(LocalNetRefHandleManager.GetDirtyObjectsToQuantize())
{
	GarbageCollectionAffectedObjects = MakeNetBitArrayView(ObjectReplicationBridge->GarbageCollectionAffectedObjects);

	// DirtyObjectsThisFrame is acquired only during polling 
	bUsePerPropertyDirtyTracking = FGlobalDirtyNetObjectTracker::IsUsingPerPropertyDirtyTracking();
}

bool FObjectPoller::ShouldFilterOutNonDirtyPushBasedObjects()
{
#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
	if (CVars::bValidatePushModel)
	{
		return false;
	}
#endif

	return CVars::bFilterOutNonDirtyPushBasedObjects && IsIrisPushModelEnabled();
}

void FObjectPoller::PollAndCopyObjects(const FNetBitArrayView& InObjectsConsideredForPolling)
{
	FDirtyObjectsAccessor DirtyObjectsAccessor(ReplicationSystemInternal->GetDirtyNetObjectTracker());
	DirtyObjectsThisFrame = DirtyObjectsAccessor.GetDirtyNetObjects();

	NetStatsContext = ReplicationSystemInternal->GetNetTypeStats().GetNetStatsContext();

	const bool bIsIrisPushModelEnabled = IsIrisPushModelEnabled();
#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
	bValidatePushModel = CVars::bValidatePushModel && bIsIrisPushModelEnabled;
#endif
	
	FNetBitArray TempObjectsToPoll;
	
	// Prepare bitarray with objects to poll, filtering out clean objects that are only polled when dirty. Push model validation needs to visit all objects.
	const bool bUseFilteredObjectsConsideredForPolling = ShouldFilterOutNonDirtyPushBasedObjects();
	if (bUseFilteredObjectsConsideredForPolling)
	{
		IRIS_PROFILER_SCOPE(FilterObjectsConsideredForPolling);

		using StorageWordType = UE::Net::FNetBitArrayBase::StorageWordType;

		TempObjectsToPoll.Init(InObjectsConsideredForPolling.GetNumBits());

		const FNetBitArrayView ObjectsPolledOnlyWhenDirty = LocalNetRefHandleManager.GetObjectsPolledOnlyWhenDirty();

		const StorageWordType* ObjectsConsideredForPollingData = InObjectsConsideredForPolling.GetData();
		const StorageWordType* ObjectsPolledOnlyWhenDirtyData = ObjectsPolledOnlyWhenDirty.GetData();
		const StorageWordType* DirtyObjectsThisFrameData = DirtyObjectsThisFrame.GetData();
		const StorageWordType* AccumulatedDirtyObjectsData = AccumulatedDirtyObjects.GetData();
		const StorageWordType* GarbageCollectionAffectedObjectsData = GarbageCollectionAffectedObjects.GetData();
		StorageWordType* TempObjectsToPollData = TempObjectsToPoll.GetData();

		// Build a bitarray for all objects that we need to poll, masking off all objects we can skip (fully push based, not dirty, and not affected by GC).
		// Assumes that "new"-objects are properly marked as dirty.
		for (uint32 WordIt = 0U; WordIt < InObjectsConsideredForPolling.GetNumWords(); ++WordIt)
		{
			const FNetBitArrayBase::StorageWordType SkippableObjects = ObjectsPolledOnlyWhenDirtyData[WordIt] & ~(DirtyObjectsThisFrameData[WordIt] | AccumulatedDirtyObjectsData[WordIt] | GarbageCollectionAffectedObjectsData[WordIt]);
			TempObjectsToPollData[WordIt] = ObjectsConsideredForPollingData[WordIt] & ~SkippableObjects;
		}
	}

	// Pick filtered or non-filtered polling list.
	const FNetBitArrayView ObjectsConsideredForPolling = bUseFilteredObjectsConsideredForPolling ? UE::Net::MakeNetBitArrayView(TempObjectsToPoll, FNetBitArrayBase::NoResetNoValidate) : InObjectsConsideredForPolling;

	// We need to split the work somewhat evenly across multiple tasks, so we define a Chunk as
	// a number of contiguous words (each 32-bit word represents 32 objects), so 16 words per chunk 
	// is 64-bytes and should fill out a whole cache line on standard platforms.
	// The Chunk size must be small enough to result in at least one chunk per task, otherwise fall back to synchronous
	const uint32 NumPollingTasks = CVars::GNumPollingTasks;
	const uint32 BitsPerChunk = CVars::GNumWordsPerChunk * FNetBitArray::WordBitCount;
	const bool bEachTaskHasAChunkOfWork = (BitsPerChunk * NumPollingTasks) < ObjectsConsideredForPolling.GetNumBits();
	
	if (ReplicationSystemInternal->AreParallelTasksAllowed() && bEachTaskHasAChunkOfWork && NumPollingTasks > 0)
	{
		ReplicationSystemInternal->StartParallelPhase();

		TArray<UE::Tasks::TTask<void>> TasksToComplete;
		TArray<FReplicationPollTaskData> TaskData;
		TaskData.Init(FReplicationPollTaskData(ObjectsConsideredForPolling), NumPollingTasks);

		for (uint32 CurrentTaskIndex = 0; CurrentTaskIndex < NumPollingTasks; CurrentTaskIndex++)
		{
			IRIS_PROFILER_SCOPE(PrepareAndDispatchTask);
			
			FReplicationPollTaskData& Data = TaskData[CurrentTaskIndex];
			Data.bUsePushModel = bIsIrisPushModelEnabled;//If pushmodel is disabled, call ForcePollObject instead
			Data.NetTypeStats = &ReplicationSystemInternal->GetNetTypeStats();
			Data.CurrentTaskIndex = CurrentTaskIndex;
			Data.BitsPerChunk = BitsPerChunk;
			Data.ChunkStride = NumPollingTasks * BitsPerChunk;//How many bits should the task skip to get to the next Chunk it owns?
#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
			Data.PushModelValidationCollector = FPushModelValidationCollector(ReplicationSystemInternal->GetPushModelValidationReportedMembers());
#endif

			{
				IRIS_PROFILER_SCOPE(UObjectPoller_DispatchTask); 
				
				TasksToComplete.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, &Data]()
					{
						FReplicationPollTask NewTask = FReplicationPollTask(this, Data, ReplicationSystemInternal);
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
						// Acquire Verse heap access in case the property data to be copied includes VCell references.
						// Copying references may need to run the write barrier, which requires a context with access.
						AutoRTFM::UnreachableIfClosed();
						if (IsInGameThread())
						{
							Verse::FIOContext Context = Verse::FIOContextPromise{};
							Verse::FRunningContext RunningContext = Context.AcquireAccessForManualStackScanning();

							NewTask.DoTask();

							RunningContext.RelinquishAccessForManualStackScanning();
						}
						else
						{
							Verse::FRunningContext::Create([&NewTask](Verse::FRunningContext Context) { NewTask.DoTask(); });
						}
#else
						NewTask.DoTask();
#endif
					}
				));
			}
		}
	
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		// Relinquish heap access while blocked, to prevent deadlock when the GC thread tries to handshake.
		// If the game thread runs one of the tasks, it will re-acquire access.
		AutoRTFM::UnreachableIfClosed();
		Verse::FRunningContext RunningContext = Verse::FRunningContextPromise{};
		Verse::FIOContext Context = RunningContext.RelinquishAccessForManualStackScanning();
#endif

		//This can also run some of the task list on the current thread (GameThread), but only ones from TaskToComplete
		UE::Tasks::Wait(TasksToComplete);

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		Context.AcquireAccessForManualStackScanning();
#endif

		ReplicationSystemInternal->StopParallelPhase();
	
		//Combine the PollStats from individual tasks into the shared one
		for (const FReplicationPollTaskData& ThisTaskData : TaskData)
		{
			PollStats.Accumulate(ThisTaskData.PollStats);
		} 

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
		if (bValidatePushModel)
		{
			for (const FReplicationPollTaskData& ThisTaskData : TaskData)
			{
				ReportUnmarkedPushBasedMembers(*ReplicationSystemInternal, ThisTaskData.PushModelValidationCollector);
			}
		}
#endif
	}
	else
	{
		//Synchronous, non-task based polling of all objects considered for polling
		if (IsIrisPushModelEnabled())
		{
			IRIS_PROFILER_SCOPE(PollAndCopyPushBased);

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
			FPushModelValidationCollector PushModelValidationCollector(ReplicationSystemInternal->GetPushModelValidationReportedMembers());
			FPushModelValidationCollector* ValidationCollector = bValidatePushModel ? &PushModelValidationCollector : nullptr;
#else
			FPushModelValidationCollector* ValidationCollector = nullptr;
#endif

			ObjectsConsideredForPolling.ForAllSetBits([this, ValidationCollector](FInternalNetRefIndex Objectindex)
			{
				PushModelPollObject(Objectindex, NetStatsContext, PollStats, ValidationCollector);
			});

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
			if (ValidationCollector != nullptr)
			{
				ReportUnmarkedPushBasedMembers(*ReplicationSystemInternal, *ValidationCollector);
			}
#endif
		}
		else
		{
			IRIS_PROFILER_SCOPE(ForcePollAndCopy);

			ObjectsConsideredForPolling.ForAllSetBits([this](FInternalNetRefIndex Objectindex)
			{
				ForcePollObject(Objectindex, NetStatsContext, PollStats);
			});
		}
	}

	NetStatsContext = nullptr;
}

void FObjectPoller::PollAndCopySingleObject(FInternalNetRefIndex ObjectIndex)
{
	FDirtyObjectsAccessor DirtyObjectsAccessor(ReplicationSystemInternal->GetDirtyNetObjectTracker());
	DirtyObjectsThisFrame = DirtyObjectsAccessor.GetDirtyNetObjects();

	//We don't run this PollAndCopySingleObject during the parallel Poll phase, so we can use the parent context NetStatsContext and PollStats
	check(!ReplicationSystemInternal->IsInParallelPhase());

	IRIS_PROFILER_SCOPE_VERBOSE(ForcePollAndCopy);
	ForcePollObject(ObjectIndex, NetStatsContext, PollStats);

	// Clear ref to locked dirty bit array
	DirtyObjectsThisFrame = FNetBitArrayView();
	NetStatsContext = nullptr;
}

void FObjectPoller::ForcePollObject(FInternalNetRefIndex ObjectIndex, FNetStatsContext* InNetStatsContext, FPreUpdateAndPollStats& InPollStats)
{
	FNetRefHandleManager::FReplicatedObjectData& ObjectData = LocalNetRefHandleManager.GetReplicatedObjectDataNoCheck(ObjectIndex);
	if (UNLIKELY(ObjectData.InstanceProtocol == nullptr))
	{
		return;
	}

	// We always poll all states here.
	ObjectData.bWantsFullPoll = 0U;

	// Poll properties if the instance protocol requires it
	if (EnumHasAnyFlags(ObjectData.InstanceProtocol->InstanceTraits, EReplicationInstanceProtocolTraits::NeedsPoll))
	{
		IRIS_PROFILER_PROTOCOL_NAME_CONDITIONAL(ObjectData.Protocol->DebugName->Name, CVars::bEnableVerbosePollProfiling);
		UE_NET_IRIS_STATS_TIMER(Timer, InNetStatsContext);
		UE_NET_TRACE_POLL_OBJECT_SCOPE(ObjectData.RefHandle, Timer);

		const bool bIsGCAffectedObject = GarbageCollectionAffectedObjects.GetBit(ObjectIndex);
		GarbageCollectionAffectedObjects.ClearBit(ObjectIndex);

		// If this object has been around for a garbage collect and it has object references we must make sure that we update all cached object references
		EReplicationFragmentPollFlags PollOptions = EReplicationFragmentPollFlags::PollAllState;
		PollOptions |= CVars::bEnableVerbosePollProfiling ? EReplicationFragmentPollFlags::EnableVerboseProfiling : EReplicationFragmentPollFlags::None;
		PollOptions |= bIsGCAffectedObject ? EReplicationFragmentPollFlags::ForceRefreshCachedObjectReferencesAfterGC : EReplicationFragmentPollFlags::None;

		FReplicationStatePollContext PollContext{.PollFlags = PollOptions, .PropertyPollStats = ReplicationSystemInternal->GetNetTypeStats().IsRecordingPropertyPollStats() ? FNetStatsContext::GetPropertyPollStatsForObject(InNetStatsContext, ObjectIndex) : nullptr};
		const bool bPollFoundDirty = FReplicationInstanceOperations::PollAndCopyPropertyData(ObjectData.InstanceProtocol, EReplicationFragmentTraits::None, PollContext);
		const bool bWasAlreadyDirty = !bPollFoundDirty && (AccumulatedDirtyObjects.GetBit(ObjectIndex) || DirtyObjectsThisFrame.GetBit(ObjectIndex));
		if (bWasAlreadyDirty || bPollFoundDirty)
		{
			UE_NET_IRIS_STATS_ADD_TIME_AND_COUNT_FOR_OBJECT(Timer, Poll, ObjectIndex);

			DirtyObjectsToQuantize.SetBit(ObjectIndex);
			DirtyObjectsThisFrame.SetBit(ObjectIndex);
		}
		else
		{
			UE_NET_IRIS_STATS_ADD_TIME_AND_COUNT_FOR_OBJECT_AS_WASTE(Timer, Poll, ObjectIndex);
			UE_NET_TRACE_POLL_OBJECT_IS_WASTE();
		}
		++InPollStats.PolledObjectCount;
	}
	else
	{
		DirtyObjectsToQuantize.SetBit(ObjectIndex);
		DirtyObjectsThisFrame.SetBit(ObjectIndex);
	}
}

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
/** Validates and polls the fully push based fragments that were not polled. Returns true if a polled state is dirty. */
static bool ValidateFullPushBasedFragments(const FReplicationInstanceProtocol* InstanceProtocol, FReplicationStatePushValidationContext& PushValidationContext)
{
	IRIS_PROFILER_SCOPE_VERBOSE(ValidateFullPushBasedFragments);

	bool bIsStateDirty = false;
	FReplicationStatePollContext PollContext{.PollFlags = EReplicationFragmentPollFlags::PollDirtyState, .PushValidationContext = &PushValidationContext};
	const EReplicationFragmentTraits ExpectedTraits = EReplicationFragmentTraits::NeedsPoll | EReplicationFragmentTraits::HasFullPushBasedDirtiness;
	for (uint32 StateIt = 0; StateIt < InstanceProtocol->FragmentCount; ++StateIt)
	{
		if (EnumHasAllFlags(InstanceProtocol->FragmentData[StateIt].Traits, ExpectedTraits))
		{
			bIsStateDirty |= InstanceProtocol->Fragments[StateIt]->PollReplicatedState(PollContext);
		}
	}

	return bIsStateDirty;
}
#endif

void FObjectPoller::PushModelPollObject(FInternalNetRefIndex ObjectIndex, FNetStatsContext* InNetStatsContext, FPreUpdateAndPollStats& InPollStats, FPushModelValidationCollector* ValidationCollector)
{
	FNetRefHandleManager::FReplicatedObjectData& ObjectData = LocalNetRefHandleManager.GetReplicatedObjectDataNoCheck(ObjectIndex);
	const FReplicationInstanceProtocol* InstanceProtocol = ObjectData.InstanceProtocol;
	if (UNLIKELY(InstanceProtocol == nullptr))
	{
		return;
	}

	const EReplicationInstanceProtocolTraits InstanceTraits = InstanceProtocol->InstanceTraits;
	const bool bNeedsPoll = EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::NeedsPoll);

	bool bIsDirtyObject = AccumulatedDirtyObjects.GetBit(ObjectIndex) || DirtyObjectsThisFrame.GetBit(ObjectIndex);

	if (bIsDirtyObject)
	{
		DirtyObjectsToQuantize.SetBit(ObjectIndex);
		DirtyObjectsThisFrame.SetBit(ObjectIndex);
	}

	const bool bIsGCAffectedObject = GarbageCollectionAffectedObjects.GetBit(ObjectIndex);
	GarbageCollectionAffectedObjects.ClearBit(ObjectIndex);

	// Early out if the instance does not require polling
	if (!bNeedsPoll)
	{
		++InPollStats.SkippedObjectCount;
		return;
	}

	// Does the object need to poll all states once.
	const bool bWantsFullPoll = ObjectData.bWantsFullPoll;
	ObjectData.bWantsFullPoll = 0U;

	FNetPropertyPollStats* PropertyPollStats = ReplicationSystemInternal->GetNetTypeStats().IsRecordingPropertyPollStats() ? FNetStatsContext::GetPropertyPollStatsForObject(InNetStatsContext, ObjectIndex) : nullptr;

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
	// Objects that poll all state have nothing to validate.
	const bool bPollsAllState = bWantsFullPoll || (bIsDirtyObject && !bUsePerPropertyDirtyTracking);
	TOptional<FReplicationStatePushValidationContext> OptionalPushValidationContext;
	if (ValidationCollector != nullptr && !bPollsAllState && EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness))
	{
		OptionalPushValidationContext.Emplace(*ValidationCollector, ObjectIndex);
	}
	FReplicationStatePushValidationContext* PushValidationContext = OptionalPushValidationContext.GetPtrOrNull();
	bool bValidateFullPushBasedFragments = false;
#else
	FReplicationStatePushValidationContext* PushValidationContext = nullptr;
#endif

	// If the object is fully push model we only need to poll it if it's dirty, unless it's a new object or was garbage collected.
	bool bPollFoundDirty = false;
	if (EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness))
	{
		if (bIsDirtyObject || bWantsFullPoll)
		{
			IRIS_PROFILER_PROTOCOL_NAME_CONDITIONAL(ObjectData.Protocol->DebugName->Name, CVars::bEnableVerbosePollProfiling);
			UE_NET_IRIS_STATS_TIMER(Timer, InNetStatsContext);
			UE_NET_TRACE_POLL_OBJECT_SCOPE(ObjectData.RefHandle, Timer);

			// We need to do a poll if object is marked as dirty
			EReplicationFragmentPollFlags PollOptions = bUsePerPropertyDirtyTracking && !bWantsFullPoll ? EReplicationFragmentPollFlags::PollDirtyState : EReplicationFragmentPollFlags::PollAllState;
			PollOptions |= CVars::bEnableVerbosePollProfiling ? EReplicationFragmentPollFlags::EnableVerboseProfiling : EReplicationFragmentPollFlags::None;
			PollOptions |= bIsGCAffectedObject ? EReplicationFragmentPollFlags::ForceRefreshCachedObjectReferencesAfterGC : EReplicationFragmentPollFlags::None;
			FReplicationStatePollContext PollContext{.PollFlags = PollOptions, .PushValidationContext = PushValidationContext, .PropertyPollStats = PropertyPollStats};
			bPollFoundDirty = FReplicationInstanceOperations::PollAndCopyPropertyData(InstanceProtocol, EReplicationFragmentTraits::None, PollContext);
			++InPollStats.PolledObjectCount;

			UE_NET_IRIS_STATS_ADD_TIME_AND_COUNT_FOR_OBJECT(Timer, Poll, ObjectIndex);
		}
		else if (bIsGCAffectedObject)
		{
			IRIS_PROFILER_PROTOCOL_NAME_CONDITIONAL(ObjectData.Protocol->DebugName->Name, CVars::bEnableVerbosePollProfiling);
			UE_NET_IRIS_STATS_TIMER(Timer, InNetStatsContext);
			UE_NET_TRACE_POLL_OBJECT_SCOPE(ObjectData.RefHandle, Timer);

			// If this object might have been affected by GC, only refresh cached references
			FReplicationStatePollContext PollContext{.PollFlags = EReplicationFragmentPollFlags::None};
			bPollFoundDirty = FReplicationInstanceOperations::PollAndCopyObjectReferences(InstanceProtocol, EReplicationFragmentTraits::None, PollContext);
			++InPollStats.PolledReferencesObjectCount;

			UE_NET_IRIS_STATS_ADD_TIME_AND_COUNT_FOR_OBJECT(Timer, Poll, ObjectIndex);
		}
		else
		{
			++InPollStats.SkippedObjectCount;
		}

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
		bValidateFullPushBasedFragments = !(bIsDirtyObject || bWantsFullPoll);
#endif

		if (bPollFoundDirty)
		{
			DirtyObjectsToQuantize.SetBit(ObjectIndex);
			DirtyObjectsThisFrame.SetBit(ObjectIndex);
		}
	}
	else
	{
		IRIS_PROFILER_PROTOCOL_NAME_CONDITIONAL(ObjectData.Protocol->DebugName->Name, CVars::bEnableVerbosePollProfiling);
		UE_NET_IRIS_STATS_TIMER(Timer, InNetStatsContext);
		UE_NET_TRACE_POLL_OBJECT_SCOPE(ObjectData.RefHandle, Timer);

		// If the object has fragments with pushed based properties, and is not marked dirty and object is affected by GC we need to make sure that we refresh cached references for all fragments with push based properties
		const bool bHasPushBasedFragments = EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness);
		const bool bHasObjectReferences = EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasObjectReference);
		const bool bNeedsRefreshOfCachedObjectReferences = ((!(bWantsFullPoll | bIsDirtyObject)) & bIsGCAffectedObject & bHasPushBasedFragments & bHasObjectReferences);
		if (bNeedsRefreshOfCachedObjectReferences)
		{
			// Only states which has full push based dirtiness need to be updated as the other states will be at least partially polled anyway.
			const EReplicationFragmentTraits RequiredTraits = EReplicationFragmentTraits::HasFullPushBasedDirtiness;
			FReplicationStatePollContext PollContext{.PollFlags = EReplicationFragmentPollFlags::None};
			bPollFoundDirty = FReplicationInstanceOperations::PollAndCopyObjectReferences(InstanceProtocol, RequiredTraits, PollContext);
			++InPollStats.PolledReferencesObjectCount;
		}

		// Multi-owner instances only have push based dirtiness with the slot dirty tracker's multi-owner push model. Without it the changemask can't be trusted, so we need to poll.
		const bool bIsMultiOwnerInstance = !bHasPushBasedFragments && EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance);

		// If this object has been around for a garbage collect and it has object references we must make sure that we update all cached object references 
		EReplicationFragmentPollFlags PollOptions = bUsePerPropertyDirtyTracking && !bWantsFullPoll && !bIsMultiOwnerInstance ? EReplicationFragmentPollFlags::PollDirtyState : EReplicationFragmentPollFlags::PollAllState;
		PollOptions |= CVars::bEnableVerbosePollProfiling ? EReplicationFragmentPollFlags::EnableVerboseProfiling : EReplicationFragmentPollFlags::None;
		PollOptions |= bIsGCAffectedObject ? EReplicationFragmentPollFlags::ForceRefreshCachedObjectReferencesAfterGC : EReplicationFragmentPollFlags::None;

		// If the object is not new or dirty at this point we only need to poll non-fully push based fragments as we know that fully pushed based states have not been modified or have already had their 
		const EReplicationFragmentTraits ExcludeTraits = (bIsDirtyObject || bWantsFullPoll || bIsMultiOwnerInstance) ? EReplicationFragmentTraits::None : EReplicationFragmentTraits::HasFullPushBasedDirtiness;
		FReplicationStatePollContext PollContext{.PollFlags = PollOptions, .PushValidationContext = PushValidationContext, .PropertyPollStats = PropertyPollStats};
		bPollFoundDirty |= FReplicationInstanceOperations::PollAndCopyPropertyData(InstanceProtocol, ExcludeTraits, PollContext);
		++InPollStats.PolledObjectCount;

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
		bValidateFullPushBasedFragments = ExcludeTraits != EReplicationFragmentTraits::None;
#endif

		if (bPollFoundDirty)
		{
			UE_NET_IRIS_STATS_ADD_TIME_AND_COUNT_FOR_OBJECT(Timer, Poll, ObjectIndex);

			DirtyObjectsToQuantize.SetBit(ObjectIndex);
			DirtyObjectsThisFrame.SetBit(ObjectIndex);
		}
		else
		{
			UE_NET_IRIS_STATS_ADD_TIME_AND_COUNT_FOR_OBJECT_AS_WASTE(Timer, Poll, ObjectIndex);
			UE_NET_TRACE_POLL_OBJECT_IS_WASTE();
		}
	}

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
	if (PushValidationContext != nullptr)
	{
		const bool bValidationFoundDirty = bValidateFullPushBasedFragments && ValidateFullPushBasedFragments(InstanceProtocol, *PushValidationContext);

		++InPollStats.PushModelValidatedObjectCount;
		const bool bHasUnmarkedMembers = PushValidationContext->HasUnmarkedMembers();
		if (bHasUnmarkedMembers)
		{
			++InPollStats.PushModelRepairedObjectCount;
		}

		if (bValidationFoundDirty || bHasUnmarkedMembers)
		{
			DirtyObjectsToQuantize.SetBit(ObjectIndex);
			DirtyObjectsThisFrame.SetBit(ObjectIndex);
		}
	}
#endif
}

} // end namespace UE::Net::Private
