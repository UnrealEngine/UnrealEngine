// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		Packet_StringSpec,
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
		Packet_AssociateContext,
		Packet_PayloadCreated,
		Packet_AddPayload,
		Packet_CommandListOp,
		Packet_SyncPointOp,
		Packet_ManualFenceOp,
		Packet_ProcessSubmissionQueueEnter,
		Packet_SubmitYieldOnUnresolvedSyncPoint,
		Packet_SubmitYieldOnUnresolvedManualFence,
		Packet_SubmitWaitQueueFence,
		Packet_SubmitWaitManualFence,
		Packet_SubmitPlatformCommandLists,
		Packet_SubmitSignalManualFence,
		Packet_SubmitSignalQueueFence,
		Packet_SubmitResolveSyncPoint,
		Packet_ProcessSubmissionQueueExit,
		Packet_ProcessInterruptQueueEnter,
		Packet_InterruptQueueFenceSignaled,
		Packet_ProcessInterruptQueueExit,
		Packet_UniformBufferCreated,
		Packet_UniformBufferDestroyed,
		Packet_MaterialRenderProxyCreated,
		Packet_MaterialRenderProxyDestroyed,
		Packet_MaterialUniformExpressionCacheInvalidated,
		Packet_MaterialUniformBufferReleased,
		Packet_MaterialUniformExpressionsEvaluated,
		Packet_PrimitiveAddedToScene,
		Packet_PrimitiveRemovedFromScene,
		Packet_NaniteShadingBinRegistered,
		Packet_NaniteShadingBinUnregistered,
		Packet_MeshDrawCommandsCached,
		Packet_MeshDrawCommandsMaterial,
		Packet_MeshDrawCommandsRemoved,
		Packet_MaterialUpdateBegin,
		Packet_MaterialUpdateMaterial,
		Packet_MaterialUpdateComponentDirtied,
		Packet_MaterialUpdateComponentMaterial,
		Packet_MaterialUpdateShaderMapsApplied,
		Packet_MaterialUpdateEnd,
		Packet_MaterialUpdateInstanceRecached,
		Packet_SceneUpdateEnqueued,
		Packet_SceneUpdateExecuted,
		Packet_MaterialUpdateStaticMeshComponentSelected,
		Packet_MaterialUpdateStaticMeshComponentMaterial,
		Packet_MaterialUpdateStaticMeshesQueued,
		Packet_NaniteStaleBinScan,
		Packet_NaniteStaleShadingBin,
		Packet_NaniteStaleBinPrimitiveMarked,
	};

	// Identifies a Nanite shading bin registration. A primitive can register the same bin more than once (e.g. from two material
	// sections using the same pipeline), so each key maps to a list of registrations.
	struct FNaniteBinKey
	{
		uint64 PrimitiveAddress;
		int32 BinID;
		uint8 MeshPass;

		bool operator==(const FNaniteBinKey& Other) const
		{
			return PrimitiveAddress == Other.PrimitiveAddress && BinID == Other.BinID && MeshPass == Other.MeshPass;
		}

		friend uint32 GetTypeHash(const FNaniteBinKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.PrimitiveAddress), HashCombineFast(GetTypeHash(Key.BinID), GetTypeHash(Key.MeshPass)));
		}
	};

	// The instances a consumer captured when it was registered. Releases use these instead of resolving addresses again, because the
	// buffer, proxy or scene info may have been destroyed in the meantime, and its address reused. Consumers are paired with their releases
	// by these IDs, so a release must carry the same ones as its registration.
	struct FConsumerReference
	{
		uint32 PrimitiveID = INVALID_EVENT_ID;
		uint32 UniformBufferID = INVALID_EVENT_ID;
		uint32 ProxyID = INVALID_EVENT_ID;
		int32 SerialNumber = INDEX_NONE;
	};

	struct FMeshDrawCommandsState
	{
		uint32 NumCommands = 0;
		uint32 NumStaticMeshes = 0;
		TArray<FConsumerReference, TInlineAllocator<4>> Materials;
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

	// Material uniform buffer history state, keyed by address in the traced process.
	TMap<uint64, uint32> LiveUniformBuffers;
	TMap<uint64, uint32> LiveMaterialProxies;
	TMap<uint64, uint32> LivePrimitiveSceneInfos;
	TMap<FNaniteBinKey, TArray<FConsumerReference, TInlineAllocator<1>>> LiveNaniteRegistrations;
	TMap<uint64, FMeshDrawCommandsState> LiveMeshDrawCommands;
	bool bWarnedAboutRecacheWithoutRemoval = false;
	bool bWarnedAboutNullReference = false;
	TMap<uint32, uint32> LastInvalidationEvents;

	// Where each scene update attributed to a material update is stored: the update record and the index in its SceneUpdates.
	TMap<uint64, TPair<uint32, int32>> AttributedSceneUpdates;

	// Stale Nanite bin scans by traced scan ID, and the stale bin events of each scan by bin, used to describe the marked primitives.
	TMap<uint64, uint32> NaniteStaleBinScansByID;
	TMap<TPair<uint32, FNaniteBinKey>, uint32> NaniteStaleBinEvents;

	// Primitives marked by a scan whose Nanite bins haven't been rebuilt yet, by scene info address. The rebuild unregisters all of the
	// primitive's bins before registering new ones, so the unregistrations until the next registration are attributed to the scan.
	TMap<uint64, uint32> PendingStaleBinRebuilds;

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

	uint32 ResolveUniformBuffer(uint64 Address, double Timestamp);
	uint32 ResolveMaterialProxy(uint64 Address, double Timestamp);
	uint32 ResolvePrimitiveSceneInfo(uint64 Address, double Timestamp);
	uint32 ResolveMaterialUpdate(uint64 UpdateID, double Timestamp);
	void LinkUniformBufferEvent(uint32 UniformBufferID, uint32 EventID);
	void LinkMaterialProxyEvent(uint32 ProxyID, uint32 EventID);
	int32 GetLastProxySerialNumber(uint32 ProxyID) const;

	// Returns false, and warns once, for an instance ID resolved from a null address in an event which requires one.
	bool IsValidReference(uint32 ID, const TCHAR* EventName);
	void AddMeshDrawCommandsEvent(EMaterialCacheEventType Type, uint32 ThreadID, double Timestamp, const FMeshDrawCommandsState& State, const FConsumerReference& Reference);
	void AddMaterialUpdateComponent(TArray<FMaterialUpdateComponent>& Components, const FEventData& EventData, uint32 ThreadID, double Timestamp);
	void AddMaterialUpdateUsedMaterial(TArray<FMaterialUpdateComponent>& Components, const FEventData& EventData);

#define DECLARE_EVENT_PROCESSING_FUNC(EventName) void Process##EventName(const FEventData& EventData, uint32 ThreadID, double Timestamp)
	DECLARE_EVENT_PROCESSING_FUNC(CommandListCreated);
	DECLARE_EVENT_PROCESSING_FUNC(CommandListDetach);
	DECLARE_EVENT_PROCESSING_FUNC(CommandListFinishRecording);
	DECLARE_EVENT_PROCESSING_FUNC(CommandListDestroyed);
	DECLARE_EVENT_PROCESSING_FUNC(StringSpec);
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
	DECLARE_EVENT_PROCESSING_FUNC(AssociateContext);
	DECLARE_EVENT_PROCESSING_FUNC(PayloadCreated);
	DECLARE_EVENT_PROCESSING_FUNC(AddPayload);
	DECLARE_EVENT_PROCESSING_FUNC(CommandListOp);
	DECLARE_EVENT_PROCESSING_FUNC(SyncPointOp);
	DECLARE_EVENT_PROCESSING_FUNC(ManualFenceOp);
	DECLARE_EVENT_PROCESSING_FUNC(ProcessSubmissionQueueEnter);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitYieldOnUnresolvedSyncPoint);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitYieldOnUnresolvedManualFence);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitWaitQueueFence);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitWaitManualFence);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitPlatformCommandLists);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitSignalManualFence);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitSignalQueueFence);
	DECLARE_EVENT_PROCESSING_FUNC(SubmitResolveSyncPoint);
	DECLARE_EVENT_PROCESSING_FUNC(ProcessSubmissionQueueExit);
	DECLARE_EVENT_PROCESSING_FUNC(ProcessInterruptQueueEnter);
	DECLARE_EVENT_PROCESSING_FUNC(InterruptQueueFenceSignaled);
	DECLARE_EVENT_PROCESSING_FUNC(ProcessInterruptQueueExit);
	DECLARE_EVENT_PROCESSING_FUNC(UniformBufferCreated);
	DECLARE_EVENT_PROCESSING_FUNC(UniformBufferDestroyed);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialRenderProxyCreated);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialRenderProxyDestroyed);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUniformExpressionCacheInvalidated);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUniformBufferReleased);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUniformExpressionsEvaluated);
	DECLARE_EVENT_PROCESSING_FUNC(PrimitiveAddedToScene);
	DECLARE_EVENT_PROCESSING_FUNC(PrimitiveRemovedFromScene);
	DECLARE_EVENT_PROCESSING_FUNC(NaniteShadingBinRegistered);
	DECLARE_EVENT_PROCESSING_FUNC(NaniteShadingBinUnregistered);
	DECLARE_EVENT_PROCESSING_FUNC(MeshDrawCommandsCached);
	DECLARE_EVENT_PROCESSING_FUNC(MeshDrawCommandsMaterial);
	DECLARE_EVENT_PROCESSING_FUNC(MeshDrawCommandsRemoved);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateBegin);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateMaterial);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateComponentDirtied);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateComponentMaterial);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateShaderMapsApplied);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateEnd);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateInstanceRecached);
	DECLARE_EVENT_PROCESSING_FUNC(SceneUpdateEnqueued);
	DECLARE_EVENT_PROCESSING_FUNC(SceneUpdateExecuted);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateStaticMeshComponentSelected);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateStaticMeshComponentMaterial);
	DECLARE_EVENT_PROCESSING_FUNC(MaterialUpdateStaticMeshesQueued);
	DECLARE_EVENT_PROCESSING_FUNC(NaniteStaleBinScan);
	DECLARE_EVENT_PROCESSING_FUNC(NaniteStaleShadingBin);
	DECLARE_EVENT_PROCESSING_FUNC(NaniteStaleBinPrimitiveMarked);
#undef DECLARE_EVENT_PROCESSING_FUNC

	// These are shared between regular and dispatch RDG passes so they have different signatures from the other event processing methods.
	void ProcessBeginExecuteRDGPass(const FEventData& EventData, uint32 ThreadID, double Timestamp, bool bIsDispatch);
	void ProcessEndExecuteRDGPass(const FEventData& EventData, uint32 ThreadID, double Timestamp, bool bIsDispatch);
};

} //namespace RenderTraceInsights
} //namespace UE
