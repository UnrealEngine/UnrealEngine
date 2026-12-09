// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderTraceProvider.h"
#include "RenderTraceModule.h"

namespace UE
{
namespace RenderTraceInsights
{

thread_local TraceServices::FProviderLock::FThreadLocalState GRenderTraceProviderLockState;
FName FRenderTraceProvider::ProviderName("RenderTraceProvider");

FName GetRenderTraceProviderName()
{
	return FRenderTraceProvider::ProviderName;
}

const IRenderTraceProvider* ReadRenderTraceProvider(const TraceServices::IAnalysisSession& Session)
{
	return Session.ReadProvider<IRenderTraceProvider>(FRenderTraceProvider::ProviderName);
}

IEditableRenderTraceProvider* EditRenderTraceProvider(TraceServices::IAnalysisSession& Session)
{
	return Session.EditProvider<IEditableRenderTraceProvider>(FRenderTraceProvider::ProviderName);
}

FRenderTraceProvider::FRenderTraceProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
	RTSubmissionTimeline = MakeUnique<TEventTimeline>(Session.GetLinearAllocator());
	RHISubmissionTimeline = MakeUnique<TEventTimeline>(Session.GetLinearAllocator());
	SubmissionQueueTimeline = MakeUnique<TEventTimeline>(Session.GetLinearAllocator());
	InterruptTimeline = MakeUnique<TEventTimeline>(Session.GetLinearAllocator());
}

int32 FRenderTraceProvider::GetNumCommandLists() const
{
	ReadAccessCheck();
	return CommandLists.Num();
}

const FCommandListInstance& FRenderTraceProvider::GetCommandList(uint32 ID) const
{
	ReadAccessCheck();
	return CommandLists[ID];
}

int32 FRenderTraceProvider::GetNumCommandListTimelines() const
{
	ReadAccessCheck();
	return CommandListTimelines.Num();
}

void FRenderTraceProvider::ReadCommandListTimelines(TFunctionRef<void(uint32, const TEventTimeline&)> Callback) const
{
	ReadAccessCheck();
	for (uint32 i = 0; i < (uint32)CommandListTimelines.Num(); ++i)
	{
		Callback(i, *CommandListTimelines[i]);
	}
}

TPair<uint32, FCommandListInstance&> FRenderTraceProvider::AddCommandList(uint64 AppID, double Timestamp, ECommandListType Type)
{
	EditAccessCheck();
	const uint32 ID = CommandLists.Num();
	FCommandListInstance& NewCmdList = CommandLists.Emplace_GetRef(AppID, Timestamp, Type);
	return TPair<uint32, FCommandListInstance&>(ID, NewCmdList);
}

FCommandListInstance& FRenderTraceProvider::EditCommandList(uint32 ID)
{
	EditAccessCheck();
	return CommandLists[ID];
}

void FRenderTraceProvider::EnumerateCommandListsForEdit(TFunctionRef<void(uint32, FCommandListInstance&)> Callback)
{
	EditAccessCheck();
	for (uint32 i = 0; i < (uint32)CommandLists.Num(); ++i)
	{
		Callback(i, CommandLists[i]);
	}
}

TPair<uint32, FRenderTraceProvider::TEventTimeline&> FRenderTraceProvider::AddCommandListTimeline()
{
	EditAccessCheck();
	++TimelinesModCount;
	uint32 Index = CommandListTimelines.Num();
	TUniquePtr<TEventTimeline>& Timeline = CommandListTimelines.Emplace_GetRef(MakeUnique<TEventTimeline>(Session.GetLinearAllocator()));
	return TPair<uint32, TEventTimeline&>(Index, *Timeline);
}

FRenderTraceProvider::TEventTimeline& FRenderTraceProvider::EditCommandListTimeline(uint32 Index)
{
	EditAccessCheck();
	return *CommandListTimelines[Index];
}

int32 FRenderTraceProvider::GetNumRDGPasses() const
{
	ReadAccessCheck();
	return RDGPasses.Num();
}

const FRDGPassInstance& FRenderTraceProvider::GetRDGPass(uint32 ID) const
{
	ReadAccessCheck();
	return RDGPasses[ID];
}

void FRenderTraceProvider::ReadRDGTimelines(TFunctionRef<void(uint32, uint32, const TEventTimeline&)> Callback) const
{
	ReadAccessCheck();
	for (uint32 i = 0; i < (uint32)RDGTimelines.Num(); ++i)
	{
		Callback(i, RDGTimelines[i].ThreadID, *RDGTimelines[i].Timeline);
	}
}

const FRenderTraceProvider::TEventTimeline* FRenderTraceProvider::GetRenderThreadSubmissionTimeline() const
{
	ReadAccessCheck();
	return RTSubmissionTimeline.Get();
}

TPair<uint32, FRDGPassInstance&> FRenderTraceProvider::AddRDGPass(const TCHAR* Name, uint32 ThreadID, double Timestamp, ERDGPassType Type)
{
	EditAccessCheck();
	const uint32 ID = RDGPasses.Num();
	FRDGPassInstance& NewPass = RDGPasses.Emplace_GetRef(Name, ThreadID, Timestamp, Type);
	return TPair<uint32, FRDGPassInstance&>(ID, NewPass);
}

FRDGPassInstance& FRenderTraceProvider::EditRDGPass(uint32 ID)
{
	EditAccessCheck();
	return RDGPasses[ID];
}

FRenderTraceProvider::TEventTimeline& FRenderTraceProvider::EditRDGThreadTimeline(uint32 ThreadID)
{
	EditAccessCheck();

	uint32* ExistingIndex = RDGThreadToTimeline.Find(ThreadID);
	if (ExistingIndex)
	{
		return *RDGTimelines[*ExistingIndex].Timeline;
	}

	FThreadTimeline& NewTimeline = RDGTimelines.Emplace_GetRef(ThreadID, Session.GetLinearAllocator());
	RDGThreadToTimeline.Add(ThreadID, RDGTimelines.Num() - 1);
	++TimelinesModCount;
	return *NewTimeline.Timeline;
}

FRenderTraceProvider::TEventTimeline& FRenderTraceProvider::EditRenderThreadSubmissionTimeline()
{
	EditAccessCheck();
	return *RTSubmissionTimeline;
}

int32 FRenderTraceProvider::GetNumRHITranslateTasks() const
{
	ReadAccessCheck();
	return RHITranslateTasks.Num();
}

const FRHITranslateTask& FRenderTraceProvider::GetRHITranslateTask(uint32 ID) const
{
	ReadAccessCheck();
	return RHITranslateTasks[ID];
}

uint32 FRenderTraceProvider::FindRHITaskByPredicate(uint32 StartAtTaskID, double TimeRange, TFunctionRef<int(const FRHITranslateTask&)> Pred) const
{
	ReadAccessCheck();

	if (StartAtTaskID >= (uint32)RHITranslateTasks.Num())
	{
		return INVALID_EVENT_ID;
	}

	const double StartTaskTime = RHITranslateTasks[StartAtTaskID].StartTime;
	const double MinTime = StartTaskTime - TimeRange;
	const double MaxTime = StartTaskTime + TimeRange;
	int32 LeftIdx = (int32)StartAtTaskID - 1;
	int32 RightIdx = (int32)StartAtTaskID + 1;
	bool bLeftStop = false, bRightStop = false;

	while (!bLeftStop || !bRightStop)
	{
		if (!bLeftStop && LeftIdx >= 0 && RHITranslateTasks[LeftIdx].StartTime >= MinTime)
		{
			switch (Pred(RHITranslateTasks[LeftIdx]))
			{
			case -1: bLeftStop = true; break;
			case 0: --LeftIdx; break;
			case 1: return LeftIdx;
			}
		}
		else
		{
			bLeftStop = true;
		}

		if (!bRightStop && RightIdx < RHITranslateTasks.Num() && RHITranslateTasks[RightIdx].StartTime <= MaxTime)
		{
			switch (Pred(RHITranslateTasks[RightIdx]))
			{
			case -1: bRightStop = true; break;
			case 0: ++RightIdx; break;
			case 1: return RightIdx;
			}
		}
		else
		{
			bRightStop = true;
		}
	}

	return INVALID_EVENT_ID;
}

void FRenderTraceProvider::EnumerateRHITranslateTimelines(TFunctionRef<void(uint32, uint32, const TEventTimeline&)> Callback) const
{
	ReadAccessCheck();
	for (uint32 i = 0; i < (uint32)RHITranslateTimelines.Num(); ++i)
	{
		Callback(i, RHITranslateTimelines[i].ThreadID, *RHITranslateTimelines[i].Timeline);
	}
}

const FRenderTraceProvider::TEventTimeline* FRenderTraceProvider::GetRHISubmissionTimeline() const
{
	ReadAccessCheck();
	return RHISubmissionTimeline.Get();
}

TPair<uint32, FRHITranslateTask&> FRenderTraceProvider::AddRHITranslateTask(uint64 AppID, ERHITranslateTaskType Type, uint32 ThreadID, double Timestamp)
{
	EditAccessCheck();
	const uint32 ID = RHITranslateTasks.Num();
	FRHITranslateTask& NewTask = RHITranslateTasks.Emplace_GetRef(AppID, Type, ThreadID, Timestamp);
	return TPair<uint32, FRHITranslateTask&>(ID, NewTask);
}

FRHITranslateTask& FRenderTraceProvider::EditRHITranslateTask(uint32 ID)
{
	EditAccessCheck();
	return RHITranslateTasks[ID];
}

FRenderTraceProvider::TEventTimeline& FRenderTraceProvider::EditRHITranslateThreadTimeline(uint32 ThreadID)
{
	EditAccessCheck();

	uint32* ExistingIndex = RHIThreadToTimeline.Find(ThreadID);
	if (ExistingIndex)
	{
		return *RHITranslateTimelines[*ExistingIndex].Timeline;
	}

	FThreadTimeline& NewTimeline = RHITranslateTimelines.Emplace_GetRef(ThreadID, Session.GetLinearAllocator());
	RHIThreadToTimeline.Add(ThreadID, RHITranslateTimelines.Num() - 1);
	++TimelinesModCount;
	return *NewTimeline.Timeline;
}

FRenderTraceProvider::TEventTimeline& FRenderTraceProvider::EditRHISubmissionTimeline()
{
	EditAccessCheck();
	return *RHISubmissionTimeline;
}

int32 FRenderTraceProvider::GetNumPlatformPayloads() const
{
	ReadAccessCheck();
	return PlatformPayloads.Num();
}

const FPlatformPayload& FRenderTraceProvider::GetPlatformPayload(uint32 ID) const
{
	ReadAccessCheck();
	return PlatformPayloads[ID];
}

TPair<uint32, FPlatformPayload&> FRenderTraceProvider::AddPlatformPayload(uint64 InAppID, double InStartTime, uint8 InPipeIdx)
{
	EditAccessCheck();
	const uint32 ID = PlatformPayloads.Num();
	FPlatformPayload& NewPayload = PlatformPayloads.Emplace_GetRef(InAppID, InStartTime, InPipeIdx);
	return TPair<uint32, FPlatformPayload&>(ID, NewPayload);
}

FPlatformPayload& FRenderTraceProvider::EditPlatformPayload(uint32 ID)
{
	EditAccessCheck();
	return PlatformPayloads[ID];
}

int32 FRenderTraceProvider::GetNumSyncPoints() const
{
	ReadAccessCheck();
	return SyncPoints.Num();
}

const FSyncPoint& FRenderTraceProvider::GetSyncPoint(uint32 ID) const
{
	ReadAccessCheck();
	return SyncPoints[ID];
}

TPair<uint32, FSyncPoint&> FRenderTraceProvider::AddSyncPoint(uint64 InAppID, ESyncPointType InType)
{
	EditAccessCheck();
	const uint32 ID = SyncPoints.Num();
	FSyncPoint& NewSyncPoint = SyncPoints.Emplace_GetRef(InAppID, InType);
	return TPair<uint32, FSyncPoint&>(ID, NewSyncPoint);
}

FSyncPoint& FRenderTraceProvider::EditSyncPoint(uint32 ID)
{
	EditAccessCheck();
	return SyncPoints[ID];
}

int32 FRenderTraceProvider::GetNumSubmissionBatches() const
{
	ReadAccessCheck();
	return SubmissionBatches.Num();
}

const FSubmissionBatch& FRenderTraceProvider::GetSubmissionBatch(uint32 ID) const
{
	ReadAccessCheck();
	return SubmissionBatches[ID];
}

const FRenderTraceProvider::TEventTimeline* FRenderTraceProvider::GetSubmissionQueueTimeline() const
{
	ReadAccessCheck();
	return SubmissionQueueTimeline.Get();
}

TPair<uint32, FSubmissionBatch&> FRenderTraceProvider::AddSubmissionBatch(uint32 ThreadID, double Timestamp)
{
	EditAccessCheck();
	const uint32 ID = SubmissionBatches.Num();
	FSubmissionBatch& NewBatch = SubmissionBatches.Emplace_GetRef(ThreadID, Timestamp);
	return TPair<uint32, FSubmissionBatch&>(ID, NewBatch);
}

FSubmissionBatch& FRenderTraceProvider::EditSubmissionBatch(uint32 ID)
{
	EditAccessCheck();
	return SubmissionBatches[ID];
}

FRenderTraceProvider::TEventTimeline& FRenderTraceProvider::EditSubmissionQueueTimeline()
{
	EditAccessCheck();
	return *SubmissionQueueTimeline;
}

int32 FRenderTraceProvider::GetNumInterruptWakeUps() const
{
	ReadAccessCheck();
	return InterruptWakeUps.Num();
}

const FInterruptWakeUp& FRenderTraceProvider::GetInterruptWakeUp(uint32 ID) const
{
	ReadAccessCheck();
	return InterruptWakeUps[ID];
}

const FRenderTraceProvider::TEventTimeline* FRenderTraceProvider::GetInterruptTimeline() const
{
	ReadAccessCheck();
	return InterruptTimeline.Get();
}

TPair<uint32, FInterruptWakeUp&> FRenderTraceProvider::AddInterruptWakeUp(uint32 ThreadID, double Timestamp)
{
	EditAccessCheck();
	const uint32 ID = InterruptWakeUps.Num();
	FInterruptWakeUp& NewWakeUp = InterruptWakeUps.Emplace_GetRef(ThreadID, Timestamp);
	return TPair<uint32, FInterruptWakeUp&>(ID, NewWakeUp);
}

FInterruptWakeUp& FRenderTraceProvider::EditInterruptWakeUp(uint32 ID)
{
	EditAccessCheck();
	return InterruptWakeUps[ID];
}

FRenderTraceProvider::TEventTimeline& FRenderTraceProvider::EditInterruptTimeline()
{
	EditAccessCheck();
	return *InterruptTimeline;
}

uint64 FRenderTraceProvider::GetMaterialCacheModCount() const
{
	ReadAccessCheck();
	return MaterialCacheModCount;
}

int32 FRenderTraceProvider::GetNumMaterialCacheEvents() const
{
	ReadAccessCheck();
	return MaterialCacheEvents.Num();
}

const FMaterialCacheEvent& FRenderTraceProvider::GetMaterialCacheEvent(uint32 ID) const
{
	ReadAccessCheck();
	return MaterialCacheEvents[ID];
}

int32 FRenderTraceProvider::GetNumUniformBuffers() const
{
	ReadAccessCheck();
	return UniformBuffers.Num();
}

const FUniformBufferInstance& FRenderTraceProvider::GetUniformBuffer(uint32 ID) const
{
	ReadAccessCheck();
	return UniformBuffers[ID];
}

TConstArrayView<uint32> FRenderTraceProvider::GetUniformBuffersAtAddress(uint64 Address) const
{
	ReadAccessCheck();
	const TArray<uint32>* Instances = UniformBuffersByAddress.Find(Address);
	return Instances ? TConstArrayView<uint32>(*Instances) : TConstArrayView<uint32>();
}

int32 FRenderTraceProvider::GetNumMaterialProxies() const
{
	ReadAccessCheck();
	return MaterialProxies.Num();
}

const FMaterialProxyInstance& FRenderTraceProvider::GetMaterialProxy(uint32 ID) const
{
	ReadAccessCheck();
	return MaterialProxies[ID];
}

TConstArrayView<uint32> FRenderTraceProvider::GetMaterialProxiesAtAddress(uint64 Address) const
{
	ReadAccessCheck();
	const TArray<uint32>* Instances = MaterialProxiesByAddress.Find(Address);
	return Instances ? TConstArrayView<uint32>(*Instances) : TConstArrayView<uint32>();
}

int32 FRenderTraceProvider::GetNumPrimitiveSceneInfos() const
{
	ReadAccessCheck();
	return PrimitiveSceneInfos.Num();
}

const FPrimitiveSceneInfoRecord& FRenderTraceProvider::GetPrimitiveSceneInfo(uint32 ID) const
{
	ReadAccessCheck();
	return PrimitiveSceneInfos[ID];
}

TPair<uint32, FMaterialCacheEvent&> FRenderTraceProvider::AddMaterialCacheEvent(EMaterialCacheEventType Type, uint32 ThreadID, double Timestamp)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	const uint32 ID = MaterialCacheEvents.Num();
	FMaterialCacheEvent& NewEvent = MaterialCacheEvents.Emplace_GetRef(Type, ThreadID, Timestamp);
	return TPair<uint32, FMaterialCacheEvent&>(ID, NewEvent);
}

FMaterialCacheEvent& FRenderTraceProvider::EditMaterialCacheEvent(uint32 ID)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	return MaterialCacheEvents[ID];
}

TPair<uint32, FUniformBufferInstance&> FRenderTraceProvider::AddUniformBuffer(uint64 Address, double Timestamp, bool bCreateObserved)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	const uint32 ID = UniformBuffers.Num();
	TArray<uint32>& AddressInstances = UniformBuffersByAddress.FindOrAdd(Address);
	FUniformBufferInstance& NewBuffer = UniformBuffers.Emplace_GetRef(Address, AddressInstances.Num(), Timestamp, bCreateObserved);
	AddressInstances.Add(ID);
	return TPair<uint32, FUniformBufferInstance&>(ID, NewBuffer);
}

FUniformBufferInstance& FRenderTraceProvider::EditUniformBuffer(uint32 ID)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	return UniformBuffers[ID];
}

TPair<uint32, FMaterialProxyInstance&> FRenderTraceProvider::AddMaterialProxy(uint64 Address, double Timestamp, bool bCreateObserved)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	const uint32 ID = MaterialProxies.Num();
	TArray<uint32>& AddressInstances = MaterialProxiesByAddress.FindOrAdd(Address);
	FMaterialProxyInstance& NewProxy = MaterialProxies.Emplace_GetRef(Address, AddressInstances.Num(), Timestamp, bCreateObserved);
	AddressInstances.Add(ID);
	return TPair<uint32, FMaterialProxyInstance&>(ID, NewProxy);
}

FMaterialProxyInstance& FRenderTraceProvider::EditMaterialProxy(uint32 ID)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	return MaterialProxies[ID];
}

TPair<uint32, FPrimitiveSceneInfoRecord&> FRenderTraceProvider::AddPrimitiveSceneInfo(uint64 Address, double Timestamp, bool bAddObserved)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	const uint32 ID = PrimitiveSceneInfos.Num();
	FPrimitiveSceneInfoRecord& NewRecord = PrimitiveSceneInfos.Emplace_GetRef(Address, Timestamp, bAddObserved);
	return TPair<uint32, FPrimitiveSceneInfoRecord&>(ID, NewRecord);
}

FPrimitiveSceneInfoRecord& FRenderTraceProvider::EditPrimitiveSceneInfo(uint32 ID)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	return PrimitiveSceneInfos[ID];
}

int32 FRenderTraceProvider::GetNumMaterialUpdates() const
{
	ReadAccessCheck();
	return MaterialUpdates.Num();
}

const FMaterialUpdateRecord& FRenderTraceProvider::GetMaterialUpdate(uint32 ID) const
{
	ReadAccessCheck();
	return MaterialUpdates[ID];
}

uint32 FRenderTraceProvider::FindMaterialUpdate(uint64 UpdateID) const
{
	ReadAccessCheck();
	const uint32* ID = MaterialUpdatesByID.Find(UpdateID);
	return ID ? *ID : INVALID_EVENT_ID;
}

TPair<uint32, FMaterialUpdateRecord&> FRenderTraceProvider::AddMaterialUpdate(uint64 UpdateID, double Timestamp, bool bBeginObserved)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	const uint32 ID = MaterialUpdates.Num();
	FMaterialUpdateRecord& NewUpdate = MaterialUpdates.Emplace_GetRef(UpdateID, Timestamp, bBeginObserved);
	MaterialUpdatesByID.Add(UpdateID, ID);
	return TPair<uint32, FMaterialUpdateRecord&>(ID, NewUpdate);
}

FMaterialUpdateRecord& FRenderTraceProvider::EditMaterialUpdate(uint32 ID)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	return MaterialUpdates[ID];
}

int32 FRenderTraceProvider::GetNumNaniteStaleBinScans() const
{
	ReadAccessCheck();
	return NaniteStaleBinScans.Num();
}

const FNaniteStaleBinScanRecord& FRenderTraceProvider::GetNaniteStaleBinScan(uint32 ID) const
{
	ReadAccessCheck();
	return NaniteStaleBinScans[ID];
}

TPair<uint32, FNaniteStaleBinScanRecord&> FRenderTraceProvider::AddNaniteStaleBinScan(uint64 ScanID, uint32 ThreadID, double Timestamp)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	const uint32 ID = NaniteStaleBinScans.Num();
	FNaniteStaleBinScanRecord& NewScan = NaniteStaleBinScans.Emplace_GetRef(ScanID, ThreadID, Timestamp);
	return TPair<uint32, FNaniteStaleBinScanRecord&>(ID, NewScan);
}

FNaniteStaleBinScanRecord& FRenderTraceProvider::EditNaniteStaleBinScan(uint32 ID)
{
	EditAccessCheck();
	++MaterialCacheModCount;
	return NaniteStaleBinScans[ID];
}

const TCHAR* FRenderTraceProvider::FindString(uint32 StringID) const
{
	ReadAccessCheck();
	const TCHAR* const* FoundString = Strings.Find(StringID);
	return FoundString ? *FoundString : nullptr;
}

void FRenderTraceProvider::EnumerateStrings(TFunctionRef<void(uint32, const TCHAR*)> Callback) const
{
	ReadAccessCheck();
	for (const TPair<uint32, const TCHAR*>& Pair : Strings)
	{
		Callback(Pair.Key, Pair.Value);
	}
}

const TCHAR* FRenderTraceProvider::AddString(uint32 StringID, FStringView String)
{
	EditAccessCheck();
	const TCHAR* StoredString = Session.StoreString(String);
	Strings.Add(StringID, StoredString);
	return StoredString;
}

} //namespace RenderTraceInsights
} //namespace UE
