// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Trace/Analyzer.h"
#include "IRenderTraceProvider.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE
{
namespace RenderTraceInsights
{ 

class FRenderTraceAnalyzer : public UE::Trace::IAnalyzer
{
public:
	FRenderTraceAnalyzer(TraceServices::IAnalysisSession& InSession, IEditableRenderTraceProvider& InProvider);

	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual void OnAnalysisEnd() override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& EventContext) override;

private:
	enum : uint16
	{
		Packet_CommandListCreated,
		Packet_CommandListDetach,
		Packet_CommandListFinishRecording,
		Packet_CommandListDestroyed,
		Packet_BeginExecuteRDGPass,
		Packet_EndExecuteRDGPass,
		Packet_BeginExecuteDispatchPass,
		Packet_AddDispatchPassCommandList,
		Packet_EndExecuteDispatchPass,
		Packet_SubmitCommandLists,
		Packet_SplitTranslateJob,
		Packet_DispatchCommandList,
		Packet_BeginTranslateCommandList,
		Packet_ActivatePipelines,
		Packet_SetTranslateContext,
		Packet_EndTranslateCommandList,
		Packet_FinalizeTranslateJob,
		Packet_SubmitTranslateJobs,
		Packet_AssociatePlatformContext,
		Packet_D3D12PayloadCreated,
		Packet_D3D12AddPayload,
		Packet_D3D12CommandListOp,
		Packet_D3D12SyncPointOp,
		Packet_D3D12ManualFenceOp,
		Packet_D3D12ProcessSubmissionQueueEnter,
		Packet_D3D12SubmitYieldOnUnresolvedSyncPoint,
		Packet_D3D12SubmitYieldOnUnresolvedManualFence,
		Packet_D3D12SubmitWaitQueueFence,
		Packet_D3D12SubmitWaitManualFence,
		Packet_D3D12SubmitPlatformCommandLists,
		Packet_D3D12SubmitSignalManualFence,
		Packet_D3D12SubmitSignalQueueFence,
		Packet_D3D12SubmitResolveSyncPoint,
		Packet_D3D12ProcessSubmissionQueueExit,
		Packet_D3D12ProcessInterruptQueueEnter,
		Packet_D3D12InterruptQueueFenceSignaled,
		Packet_D3D12ProcessInterruptQueueExit,
	};

	struct FLiveTranslateJob
	{
		explicit FLiveTranslateJob(uint32 InPermanentID) : PermanentID(InPermanentID) {}
		uint32 PermanentID;
		bool bAddedToTimeline = false;
	};

	TraceServices::IAnalysisSession& Session;
	IEditableRenderTraceProvider& Provider;

	uint32 GameThreadID = 0;
	uint32 RenderThreadID = 0;
	uint32 RHIThreadID = 0;
	TMap<uint64, uint32> LiveRDGPasses;
	TMap<uint64, uint32> LiveCommandLists;
	TMap<uint64, FLiveTranslateJob> LiveTranslateJobs;
	TMap<uint64, uint32> LiveRHIContexts;
	TMap<uint64, uint64> PlatformToRHIContext;
	TMap<uint32, uint32> PendingRTSubmitIDs;
	TMap<uint64, uint32> LivePlatformPayloads;
	TMap<uint64, uint32> LiveSyncPoints;
	TMap<uint64, uint32> ManualSyncPoints;
	uint32 PendingSubmissionBatchID = INVALID_EVENT_ID;
	uint32 PendingInterruptWakeUpID = INVALID_EVENT_ID;
	double FinalTimestamp = 0.0;
	uint64 LastThreadProviderModCount = 0;

	void BeginCmdListExecute(uint64 CmdListAppID, uint32 PermanentPassID, double Timestamp);
	void EndRDGPassExecute(uint32 PermanentPassID, double Timestamp);
	void AddCommandListToTimeline(uint32 PermanentCmdListID);
	void EndCommandList(uint32 PermanentCmdListID, double Timestamp);
	void AddTranslateTasksToTimeline(uint32 ThreadID);
	void EndTranslateTask(uint32 PermanentTaskID, double Timestamp);
	void EndPendingSubmissionBatch(double Timestamp, uint8 ExitStatus);
	void EndPendingInterruptWakeUp(double Timestamp, uint8 ExitStatus);
	FRHITranslateTask* GetTranslateJobForCmdList(uint64 CmdListID, const TCHAR* EventName, uint32 ThreadID, uint32* OutTranslateJobID);
	FPlatformPayload* FindPlatformPayload(uint64 PayloadID, const TCHAR* EventName, uint32 ThreadID);
	bool CacheThreadIDs();

#define DECLARE_EVENT_PROCESSING_FUNC(EventName) void Process##EventName(const FEventData& EventData, uint32 ThreadID, double Timestamp)
	DECLARE_EVENT_PROCESSING_FUNC(CommandListCreated);
	DECLARE_EVENT_PROCESSING_FUNC(CommandListDetach);
	DECLARE_EVENT_PROCESSING_FUNC(CommandListFinishRecording);
	DECLARE_EVENT_PROCESSING_FUNC(CommandListDestroyed);
	DECLARE_EVENT_PROCESSING_FUNC(AddDispatchPassCommandList);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitCommandLists);
	DECLARE_EVENT_PROCESSING_FUNC(SplitTranslateJob);
	DECLARE_EVENT_PROCESSING_FUNC(DispatchCommandList);
	DECLARE_EVENT_PROCESSING_FUNC(BeginTranslateCommandList);
	DECLARE_EVENT_PROCESSING_FUNC(ActivatePipelines);
	DECLARE_EVENT_PROCESSING_FUNC(SetTranslateContext);
	DECLARE_EVENT_PROCESSING_FUNC(EndTranslateCommandList);
	DECLARE_EVENT_PROCESSING_FUNC(FinalizeTranslateJob);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitTranslateJobs);
	DECLARE_EVENT_PROCESSING_FUNC(AssociatePlatformContext);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12PayloadCreated);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12AddPayload);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12CommandListOp);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SyncPointOp);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12ManualFenceOp);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12ProcessSubmissionQueueEnter);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitYieldOnUnresolvedSyncPoint);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitYieldOnUnresolvedManualFence);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitWaitQueueFence);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitWaitManualFence);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitPlatformCommandLists);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitSignalManualFence);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitSignalQueueFence);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12SubmitResolveSyncPoint);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12ProcessSubmissionQueueExit);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12ProcessInterruptQueueEnter);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12InterruptQueueFenceSignaled);
	DECLARE_EVENT_PROCESSING_FUNC(D3D12ProcessInterruptQueueExit);
#undef DECLARE_EVENT_PROCESSING_FUNC

	// These are shared between regular and dispatch RDG passes so they have different signatures from the other event processing methods.
	void ProcessBeginExecuteRDGPass(const FEventData& EventData, uint32 ThreadID, double Timestamp, bool bIsDispatch);
	void ProcessEndExecuteRDGPass(const FEventData& EventData, uint32 ThreadID, double Timestamp, bool bIsDispatch);
};

} //namespace RenderTraceInsights
} //namespace UE
