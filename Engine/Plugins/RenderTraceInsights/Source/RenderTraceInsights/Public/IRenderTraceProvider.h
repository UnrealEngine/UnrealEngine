// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/TVariant.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Model/MonotonicTimeline.h"
#include "Templates/Function.h"

namespace TraceServices { class IAnalysisSession; }

namespace UE
{
namespace RenderTraceInsights
{

static constexpr uint32 INVALID_EVENT_ID = ~0u;

struct FTimeInterval
{
	FTimeInterval() : Start(0.0), End(0.0) {}
	explicit FTimeInterval(double InStart) : Start(InStart), End(0.0) {}
	FTimeInterval(double InStart, double InEnd) : Start(InStart), End(InEnd) {}
	double Start;
	double End;
};

struct FEventInterval
{
	FEventInterval(uint32 InItemID, double InStartTime) : ItemID(InItemID), Start(InStartTime), End(0.0) {}
	FEventInterval(uint32 InItemID, double InStartTime, double InEndTime) : ItemID(InItemID), Start(InStartTime), End(InEndTime) {}
	uint32 ItemID;
	double Start;
	double End;
};

struct FRenderTraceEvent
{
	FRenderTraceEvent() : ItemID(INVALID_EVENT_ID), ParentItemID(INVALID_EVENT_ID) {}
	explicit FRenderTraceEvent(uint32 InItemID, uint32 InParentItemID = INVALID_EVENT_ID) : ItemID(InItemID), ParentItemID(InParentItemID) {}

	uint32 ItemID;
	uint32 ParentItemID;
};

enum class ECommandListType : uint8
{
	Regular,
	Immediate,
	Detached
};

enum ECommandListRecordingFlags
{
	ECommandListRecordingFlag_UsesLockFence = 1 << 0
};

enum ERHITranslateJobSplitFlags
{
	ERHITranslateJobSplitFlag_Parallel = 1 << 0,
	ERHITranslateJobSplitFlag_Threshold = 1 << 1,
	ERHITranslateJobSplitFlag_ParentChild = 1 << 2,
	ERHITranslateJobSplitFlag_JumpThreads = 1 << 3
};

struct FCommandListInstance
{
	UE_NONCOPYABLE(FCommandListInstance)
	FCommandListInstance(uint64 InAppID, double InCreateTime, ECommandListType InType)
		: AppID(InAppID)
		, Type(InType)
		, CreateTime(InCreateTime)
	{}

	uint64 AppID;
	ECommandListType Type;

	// Important timestamps for the lifetime of the command list.
	double CreateTime;
	double FinishRecordingTime{};
	double SubmitTime{};
	uint32 SubmitPassID = INVALID_EVENT_ID;
	double DestroyTime{};

	// Recording information.
	TArray<FEventInterval, TInlineAllocator<8>> RecordingEvents;
	uint8 RecordingFlags = 0; // ECommandListRecordingFlags

	// Detach information.
	uint32 DetachedCmdListID = INVALID_EVENT_ID;
	double DetachTime{};
	uint32 SourceCmdListID = INVALID_EVENT_ID;

	// Dispatch and translate information.
	double DispatchTime{};
	uint32 TranslateTaskID = INVALID_EVENT_ID;
	uint64 TranslatePrevJobAppID = 0;
	uint8 TranslateSplitFlags = 0; // ERHITranslateJobSplitFlags

	// Timeline information.
	double TimelineStart{};
	int32 TimelineIndex = -1;
};

enum class ERDGPassType : uint8
{
	Regular,
	Dispatch,
	Submit
};

// Must be kept in sync with the enum of the same name in RenderGraphDefinitions.h.
enum ERDGPassFlags
{
	ERDGPassFlag_Raster = 1 << 0,
	ERDGPassFlag_Compute = 1 << 1,
	ERDGPassFlag_AsyncCompute = 1 << 2,
	ERDGPassFlag_Copy = 1 << 3,
	ERDGPassFlag_NeverCull = 1 << 4,
	ERDGPassFlag_SkipRenderPass = 1 << 5,
	ERDGPassFlag_NeverMerge = 1 << 6,
	ERDGPassFlag_NeverParallel = 1 << 7
};

// Must be kept in sync with the enum of the same name in RenderGraphPass.h.
enum class ERDGPassTaskMode : uint8
{
	Inline = 0,
	Await = 1,
	Async = 2,
	NotSet = 0xff
};

// Must be kept in sync ERHISubmitFlags. We don't want to use the enum in RHICommandList.h directly because some values are conditionally compiled.
enum ERDGPassSubmitFlags
{
	ERDGPassSubmitFlag_SubmitToGPU = 1 << 0,
	ERDGPassSubmitFlag_DeleteResources = 1 << 1,
	ERDGPassSubmitFlag_FlushRHIThread = 1 << 2,
	ERDGPassSubmitFlag_EndFrame = 1 << 3,
	ERDGPassSubmitFlag_EnableBypass = 1 << 4,
	ERDGPassSubmitFlag_DisableBypass = 1 << 5,
	ERDGPassSubmitFlag_EnableDrawEvents = 1 << 6,
	ERDGPassSubmitFlag_DisableDrawEvents = 1 << 7
};

struct FRDGPassInstance
{
	UE_NONCOPYABLE(FRDGPassInstance)
	FRDGPassInstance(const TCHAR* InName, uint32 InExecThreadID, double InStartTime, ERDGPassType InType)
		: Name(InName)
		, Type(InType)
		, StartTime(InStartTime)
		, ExecThreadID(InExecThreadID)
	{}

	// Pass names are allocated from the session's linear allocator using the IAnalysisSession::StoreString,
	// so we can just point to them because the lifetime of the pass instances is tied to the lifetime of
	// the session.
	const TCHAR* Name;
	ERDGPassType Type;
	uint16 Flags = 0; // Either ERDGPassFlags or ERDGPassSubmitFlags.
	ERDGPassTaskMode TaskMode = ERDGPassTaskMode::NotSet;

	// Execution information.
	double StartTime;
	double EndTime{};
	uint32 ExecThreadID;

	// Recording command lists.
	TArray<uint32, TInlineAllocator<8>> CommandListIDs;

	// Extra data for render thread submit events.
	uint32 SubmitTaskID = INVALID_EVENT_ID;
};

enum class ESyncPointType : uint8
{
	GPU = 0,
	GPUAndCPU = 1,
	Manual = 2
};

struct FSyncPoint
{
	UE_NONCOPYABLE(FSyncPoint)
	FSyncPoint(uint64 InAppID, ESyncPointType InType) : AppID(InAppID), Type(InType) {}
	uint64 AppID;
	uint64 ResolvedValue = 0;
	ESyncPointType Type;
	uint32 ResolvedByPayload = INVALID_EVENT_ID;
};

struct FPlatformPayload
{
	UE_NONCOPYABLE(FPlatformPayload)
	explicit FPlatformPayload(uint64 InAppID, double InStartTime, uint8 InPipeIdx) : AppID(InAppID), StartTime(InStartTime), PipeIdx(InPipeIdx) {}
	uint64 AppID;
	double StartTime;
	double EndTime = 0.0;
	uint8 PipeIdx;
	TArray<uint32, TInlineAllocator<1>> WaitSyncPoints;
	TArray<uint64, TInlineAllocator<1>> CmdLists;
	TArray<uint32, TInlineAllocator<1>> SignalSyncPoints;
	FRenderTraceEvent TranslateEvent;
	FRenderTraceEvent ExecutionEvent;
	FRenderTraceEvent InterruptEvent;
	TArray<FRenderTraceEvent> ResolveSyncPointEvents;
};

struct FRHITranslateContext
{
	UE_NONCOPYABLE(FRHITranslateContext)
	FRHITranslateContext() {}
	uint64 RHIContextID = 0;
	TArray<FTimeInterval, TInlineAllocator<4>> ActiveIntervals;
	TArray<uint32, TInlineAllocator<2>> PayloadIDs;
};

enum class ERHITranslateTaskType : uint8
{
	Translate,
	Submit
};

enum ERHITranslateJobFlags
{
	ERHITranslateJobFlag_Parallel = 1 << 0,
	ERHITranslateJobFlag_UsingSubCmdLists = 1 << 1
};

struct FRHITranslateTask
{
	UE_NONCOPYABLE(FRHITranslateTask)

	FRHITranslateTask(uint64 InAppID, ERHITranslateTaskType InType, uint32 InThreadID, double InStartTime)
		: AppID(InAppID)
		, Type(InType)
		, ThreadID(InThreadID)
		, StartTime(InStartTime)
	{}

	// Information about the task.
	uint64 AppID;
	ERHITranslateTaskType Type;
	uint32 ThreadID;
	double StartTime;
	double EndTime{};

	// Items processed by the job (command lists, translate jobs etc.).
	TArray<FEventInterval, TInlineAllocator<8>> ProcessedItems;

	// Next task in the translate chain (e.g. dispatch -> translate).
	uint32 NextPhaseTaskID = INVALID_EVENT_ID;

	uint8 JobFlags = 0; // ERHITranslateJobFlags

	// For a submit task, this identifies the render-thread submit pass ID if the instigator is the render thread,
	// or the translate job if it's an eager submit. For a translate tasks, this identifies the submission it
	// triggered, if any.
	uint32 SubmitTaskID = INVALID_EVENT_ID;
	bool bEagerSubmission = false;
	
	// Previous and next jobs when a translate chain is split. This is not computed during analysis because it's too complicated.
	// Instead, we compute and cache these values on demand when an event is selected.
	mutable uint32 SplitFromTranslateTaskID = INVALID_EVENT_ID;
	mutable uint32 SplitToTranslateTaskID = INVALID_EVENT_ID;

	// Translation contexts, one per pipe: direct and async compute.
	FRHITranslateContext Contexts[2];
};

// Must be kept in the same order as the subtype declarations in the FSubmissionEvent::Data variant.
enum ESubmissionEvent
{
	ESubmissionEvent_YieldSyncPoint,
	ESubmissionEvent_YieldManualFence,
	ESubmissionEvent_WaitQueueFence,
	ESubmissionEvent_WaitManualFence,
	ESubmissionEvent_Execute,
	ESubmissionEvent_SignalManualFence,
	ESubmissionEvent_SignalQueueFence,
	ESubmissionEvent_ResolveSyncPoint
};

struct FSubmissionEvent
{
	UE_NONCOPYABLE(FSubmissionEvent)
	FSubmissionEvent(double InTimestamp, uint8 InQueue) : Timestamp(InTimestamp), Queue(InQueue) {}
	~FSubmissionEvent() = default;

	double Timestamp;
	uint8 Queue;

	struct FYieldSyncPoint
	{
		uint64 PayloadID;
		uint64 SyncPointID;
	};

	struct FYieldManualFence
	{
		uint64 PayloadID;
		uint64 FenceID;
		uint64 FenceValue;
	};

	struct FWaitQueueFence
	{
		uint64 PayloadID;
		uint8 OtherQueue;
		uint64 Value;
	};

	struct FWaitManualFence
	{
		uint64 PayloadID;
		uint64 FenceID;
		uint64 Value;
	};

	struct FExecute
	{
		FExecute(TConstArrayView<uint32> InPayloadIDs, TConstArrayView<uint64> InPlatformCmdListIDs) : PayloadIDs(InPayloadIDs), PlatformCmdListIDs(InPlatformCmdListIDs) {}
		TArray<uint32> PayloadIDs;
		TArray<uint64> PlatformCmdListIDs;
	};

	struct FSignalManualFence
	{
		uint64 PayloadID;
		uint64 FenceID;
		uint64 Value;
	};

	struct FSignalQueueFence
	{
		uint64 PayloadID;
		uint64 Value;
	};

	struct FResolveSyncPoint
	{
		uint32 PayloadID;
		uint32 SyncPointID;
		uint64 Value;
	};

	TVariant<FYieldSyncPoint, FYieldManualFence, FWaitQueueFence, FWaitManualFence, FExecute, FSignalManualFence, FSignalQueueFence, FResolveSyncPoint> Data;
};

struct FSubmissionBatch
{
	UE_NONCOPYABLE(FSubmissionBatch)
	FSubmissionBatch(uint32 InThreadID, double InStartTime) : ThreadID(InThreadID), StartTime(InStartTime) {}

	uint32 ThreadID;
	double StartTime;
	double EndTime = 0.0;
	uint8 ExitStatus = 0;
	TArray<FSubmissionEvent> Events;
};

struct FInterruptFenceSignaledEvent
{
	FInterruptFenceSignaledEvent(double InTimestamp, uint8 InQueue, uint32 InPayloadID, uint64 InFenceValue, uint64 InLastCPUSignaledFenceValue) :
		Timestamp(InTimestamp), Queue(InQueue), PayloadID(InPayloadID), FenceValue(InFenceValue), LastCPUSignaledFenceValue(InLastCPUSignaledFenceValue) {}

	double Timestamp;
	uint8 Queue;
	uint32 PayloadID;
	uint64 FenceValue;
	uint64 LastCPUSignaledFenceValue;
};

struct FInterruptWakeUp
{
	UE_NONCOPYABLE(FInterruptWakeUp)
	FInterruptWakeUp(uint32 InThreadID, double InStartTime) : ThreadID(InThreadID), StartTime(InStartTime) {}

	uint32 ThreadID;
	double StartTime;
	double EndTime = 0.0;
	uint8 ExitStatus = 0;

	TArray<FInterruptFenceSignaledEvent, TInlineAllocator<2>> SignalEvents;
};

// Material uniform buffer history, recorded by the MaterialCache render trace channel.
//
// Uniform buffers, material render proxies and primitive scene infos are identified by their address in the traced process.
// Addresses are reused after deallocation, so each object gets one instance per lifetime, and several instances can share an
// address. Instance IDs and event IDs are indices into the provider's arrays.
//
// Names are kept both as the trace's string IDs (see IRenderTraceProvider::FindString), which exports use to avoid duplicating
// the strings, and as the resolved strings for display. A string ID of 0 means no name was traced. The strings are resolved when the
// record is created, so a string which wasn't known yet at that point leaves the resolved name null even though its ID is set.

enum class EMaterialCacheEventType : uint8
{
	UniformBufferCreated,
	UniformBufferDestroyed,
	MaterialProxyCreated,
	MaterialProxyDestroyed,
	CacheInvalidated,
	UniformBufferReleased,
	ExpressionsEvaluated,
	NaniteBinRegistered,
	NaniteBinUnregistered,
	MeshDrawCommandsCached,
	MeshDrawCommandsRemoved,
	NaniteStaleBinFound,
	NaniteStaleBinPrimitiveMarked
};

// Must be kept in sync with RenderTracing::ENaniteShadingPipelineKind in PrimitiveTracing.h.
enum class ENaniteShadingPipelineKind : uint8
{
	Triangle,
	Voxel,
	Curve
};

// One traced event, linked to every instance it concerns. Which fields are set depends on the type.
struct FMaterialCacheEvent
{
	FMaterialCacheEvent(EMaterialCacheEventType InType, uint32 InThreadID, double InTimestamp)
		: Type(InType)
		, ThreadID(InThreadID)
		, Timestamp(InTimestamp)
	{}

	EMaterialCacheEventType Type;
	uint32 ThreadID;
	double Timestamp;

	uint32 ProxyID = INVALID_EVENT_ID;
	uint32 PrimitiveID = INVALID_EVENT_ID;

	// For evaluations, the buffers after and before the evaluation. For every other type, the buffer the event concerns is in UniformBufferID.
	uint32 UniformBufferID = INVALID_EVENT_ID;
	uint32 UniformBufferVSID = INVALID_EVENT_ID;
	uint32 PreviousUniformBufferID = INVALID_EVENT_ID;
	uint32 PreviousUniformBufferVSID = INVALID_EVENT_ID;

	// The proxy's serial number after an invalidation or evaluation, or the one captured by a consumer.
	int32 SerialNumber = INDEX_NONE;

	// Consumer events only: the last serial number traced for the proxy when the event happened. Invalidations which don't recreate
	// the uniform buffers aren't traced, so this can lag behind the proxy's actual serial number.
	int32 ProxySerialNumber = INDEX_NONE;

	uint64 UpdateID = 0;
	uint32 CallstackID = 0;

	// Released buffers link to the invalidation which released them, and the invalidation lists the buffers it released.
	uint32 InvalidationEventID = INVALID_EVENT_ID;
	TArray<uint32> ReleasedUniformBufferIDs;

	// Stale Nanite bin scans: the scan record for the scan's own events, and for the Nanite bin unregistrations done by the rebuild of the
	// primitives it marked. For stale bins, UniformBufferID is the buffer the bin's pipeline references and CurrentUniformBufferID the
	// proxy's buffer at the time of the scan.
	uint32 StaleBinScanID = INVALID_EVENT_ID;
	uint32 CurrentUniformBufferID = INVALID_EVENT_ID;

	uint64 MaterialAddress = 0;
	uint64 ShaderMapAddress = 0;
	uint64 LayoutAddress = 0;
	uint64 LayoutVSAddress = 0;

	int32 BinID = INDEX_NONE;
	uint32 RefCount = 0;
	uint32 NumCommands = 0;
	uint32 NumStaticMeshes = 0;
	uint16 BinIndex = 0xffffu;
	uint8 MeshPass = 0;
	uint8 MaterialSectionIndex = 0;
	ENaniteShadingPipelineKind PipelineKind = ENaniteShadingPipelineKind::Triangle;
	uint8 FeatureLevel = 0xffu;
	bool bIsVS = false;
};

struct FUniformBufferInstance
{
	FUniformBufferInstance(uint64 InAddress, uint32 InAddressInstanceIndex, double InCreateTime, bool bInCreateObserved)
		: Address(InAddress)
		, AddressInstanceIndex(InAddressInstanceIndex)
		, CreateTime(InCreateTime)
		, bCreateObserved(bInCreateObserved)
	{}

	uint64 Address;
	uint32 AddressInstanceIndex;

	// Without a create event, CreateTime is the first time the buffer was seen rather than its creation time.
	double CreateTime;
	double DestroyTime = 0.0;
	bool bCreateObserved;
	bool bDestroyed = false;
	bool bDestroyObserved = false;

	// The proxy which owns the buffer, taken from the evaluation which assigned it, or from a release if that wasn't traced.
	uint32 OwnerProxyID = INVALID_EVENT_ID;
	uint32 AssignEventID = INVALID_EVENT_ID;

	// The first event after which the owner no longer references the buffer: an invalidation release or a replacing evaluation.
	uint32 ReleaseEventID = INVALID_EVENT_ID;

	TArray<uint32> EventIDs;
};

struct FMaterialProxyInstance
{
	FMaterialProxyInstance(uint64 InAddress, uint32 InAddressInstanceIndex, double InCreateTime, bool bInCreateObserved)
		: Address(InAddress)
		, AddressInstanceIndex(InAddressInstanceIndex)
		, CreateTime(InCreateTime)
		, bCreateObserved(bInCreateObserved)
	{}

	uint64 Address;
	uint32 AddressInstanceIndex;

	// Resolved from NameID when the creation was analyzed, allocated with IAnalysisSession::StoreString. Null if the creation wasn't traced
	// (NameID is 0) or the string wasn't known yet at that point (NameID is set).
	const TCHAR* Name = nullptr;
	uint32 NameID = 0;

	double CreateTime;
	double DestroyTime = 0.0;
	bool bCreateObserved;
	bool bDestroyed = false;
	bool bDestroyObserved = false;

	uint32 NumRecreations = 0;
	int32 LastSerialNumber = INDEX_NONE;

	// Every buffer assigned to the proxy by an evaluation, in assignment order, plus the buffers whose assignment wasn't traced but which
	// the proxy released, in release order.
	TArray<uint32> UniformBufferIDs;
	TArray<uint32> EventIDs;
};

// A primitive scene info from being added to a scene until it's removed. Recreating a primitive's render state produces a new scene info
// with the same PrimitiveComponentId. In traces from engines which remove and add the same scene info again (e.g. on transform updates),
// each addition produces a new record.
struct FPrimitiveSceneInfoRecord
{
	FPrimitiveSceneInfoRecord(uint64 InAddress, double InAddTime, bool bInAddObserved)
		: Address(InAddress)
		, AddTime(InAddTime)
		, bAddObserved(bInAddObserved)
	{}

	uint64 Address;
	uint64 SceneProxyAddress = 0;
	uint64 SceneAddress = 0;
	uint32 PrimitiveComponentId = 0;

	// Resolved from the name IDs when the addition was analyzed, allocated with IAnalysisSession::StoreString. Null if the addition wasn't
	// traced (the ID is 0) or the string wasn't known yet at that point (the ID is set).
	const TCHAR* OwnerName = nullptr;
	const TCHAR* ResourceName = nullptr;
	uint32 OwnerNameID = 0;
	uint32 ResourceNameID = 0;

	double AddTime;
	double RemoveTime = 0.0;
	bool bAddObserved;
	bool bRemoved = false;
	bool bIsNanite = false;
};

struct FMaterialUpdateMaterial
{
	double Timestamp = 0.0;
	uint32 ThreadID = 0;
	uint64 MaterialAddress = 0;
	uint64 MaterialInterfaceAddress = 0;

	// Resolved from NameID when the event was analyzed, allocated with IAnalysisSession::StoreString. Null if no name was traced (NameID is
	// 0) or the string wasn't known yet at that point (NameID is set).
	const TCHAR* Name = nullptr;
	uint32 NameID = 0;
};

struct FMaterialUpdateUsedMaterial
{
	uint64 MaterialInterfaceAddress = 0;
	const TCHAR* Name = nullptr;
	uint32 NameID = 0;
};

// A component whose render state was marked dirty by a material update, or whose cached mesh draw commands and Nanite shading bins were
// selected for an in-place rebuild by UpdateStaticMeshesForMaterials().
struct FMaterialUpdateComponent
{
	double Timestamp = 0.0;
	uint32 ThreadID = 0;
	uint64 ComponentInterfaceAddress = 0;

	// Zero for components which aren't UObjects, e.g. FastGeo components.
	uint64 ComponentObjectAddress = 0;

	uint64 SceneProxyAddress = 0;

	// Only traced for components selected for the static mesh update.
	uint64 PrimitiveSceneInfoAddress = 0;

	uint32 PrimitiveComponentId = 0;
	const TCHAR* Name = nullptr;
	uint32 NameID = 0;

	// What the component reported from GetUsedMaterials() when it was dirtied or selected.
	TArray<FMaterialUpdateUsedMaterial> UsedMaterials;
};

// Must be kept in sync with RenderTracing::EMaterialUpdateSource in MaterialTracing.h.
enum class EMaterialUpdateSource : uint8
{
	ShaderCompile,
	UpdateContext
};

// Must be kept in sync with RenderTracing::EMaterialUpdateRefreshMode in MaterialTracing.h.
enum class EMaterialUpdateRefreshMode : uint8
{
	None,
	StaticDrawLists,
	RecreateRenderStates,
	ReregisterComponents
};

// A material instance whose uniform expressions were recached by an FMaterialUpdateContext.
struct FMaterialUpdateInstance
{
	double Timestamp = 0.0;
	uint32 ThreadID = 0;
	uint64 InstanceAddress = 0;
	uint64 ParentAddress = 0;
	uint64 RenderProxyAddress = 0;

	// The render proxy instance, which receives the invalidations caused by the recache.
	uint32 ProxyID = INVALID_EVENT_ID;

	const TCHAR* Name = nullptr;
	uint32 NameID = 0;
	bool bHasStaticPermutationResource = false;
};

// A scene update enqueued on the game thread while an FMaterialUpdateContext was active. In an ended context which recreates render
// states (RecreateRenderStates or ReregisterComponents), the first one is the render state teardown done by the context's global
// component context and the last one the recreation. In other contexts, they're unrelated scene updates enqueued while it was active.
struct FMaterialUpdateSceneUpdate
{
	uint64 SceneUpdateID = 0;
	uint32 NumScenes = 0;

	double EnqueueTime = 0.0;
	uint32 EnqueueThreadID = 0;

	// When the rendering thread finished processing the pending primitive additions and removals.
	bool bExecuted = false;
	double ExecuteTime = 0.0;
	uint32 ExecuteThreadID = 0;
};

// A material update, from the game thread starting it to the render thread invalidating the affected proxies. Material updates are
// identified by an ID which is never reused, so unlike the other objects they have a single record.
struct FMaterialUpdateRecord
{
	FMaterialUpdateRecord(uint64 InUpdateID, double InBeginTime, bool bInBeginObserved)
		: UpdateID(InUpdateID)
		, BeginTime(InBeginTime)
		, bBeginObserved(bInBeginObserved)
	{}

	uint64 UpdateID;

	// Without a begin event, BeginTime is the first time the update was seen.
	double BeginTime;
	bool bBeginObserved;
	uint32 BeginThreadID = 0;
	uint32 CallstackID = 0;
	EMaterialUpdateSource Source = EMaterialUpdateSource::ShaderCompile;

	// FMaterialUpdateContext::EOptions flags, 0 for shader compilation updates.
	uint32 Options = 0;

	// Only FMaterialUpdateContext updates have an end, which comes after the render state recreation done by the component contexts.
	bool bEndObserved = false;
	double EndTime = 0.0;
	uint32 EndThreadID = 0;
	EMaterialUpdateRefreshMode RefreshMode = EMaterialUpdateRefreshMode::None;

	// False if the context didn't process the materials because they weren't compiled for an active shader platform. The component
	// contexts still recreate the render state in that case.
	bool bProcessed = false;

	// When the render thread applied the new shader maps, before invalidating the proxies which use them.
	bool bShaderMapsApplied = false;
	double ShaderMapsAppliedTime = 0.0;
	uint32 ShaderMapsAppliedThreadID = 0;
	uint32 NumAppliedMaterials = 0;
	uint8 FeatureLevelMask = 0;

	// When the rendering thread marked the components selected for the static mesh update. Their cached mesh draw commands and Nanite
	// shading bins are removed and rebuilt by the next scene update.
	bool bStaticMeshesQueued = false;
	double StaticMeshesQueuedTime = 0.0;
	uint32 StaticMeshesQueuedThreadID = 0;
	uint32 NumStaticMeshPrimitives = 0;

	TArray<FMaterialUpdateMaterial> Materials;

	// Components dirtied by a shader compilation update.
	TArray<FMaterialUpdateComponent> Components;

	// Components selected by UpdateStaticMeshesForMaterials() for an FMaterialUpdateContext update.
	TArray<FMaterialUpdateComponent> StaticMeshComponents;

	TArray<FMaterialUpdateInstance> RecachedInstances;
	TArray<FMaterialUpdateSceneUpdate> SceneUpdates;

	// Invalidation and release events which carry this update's ID.
	TArray<uint32> InvalidationEventIDs;
	TArray<uint32> ReleaseEventIDs;
};

// A scan for Nanite shading bins whose pipelines reference a released material uniform buffer, done by the editor's safety net
// (r.Nanite.MaterialBins.RefreshStaleMaterialUB) at the start of a scene update, after a buffer was released. The marked primitives'
// Nanite bins are rebuilt later in the same scene update, which releases the stale bins.
struct FNaniteStaleBinScanRecord
{
	FNaniteStaleBinScanRecord(uint64 InScanID, uint32 InThreadID, double InTimestamp)
		: ScanID(InScanID)
		, ThreadID(InThreadID)
		, Timestamp(InTimestamp)
	{}

	uint64 ScanID;
	uint32 ThreadID;
	double Timestamp;

	// FMaterialRenderProxy::GetReleasedUniformBufferSerialNumber() when the scan started.
	uint32 ReleasedSerialNumber = 0;

	// NaniteStaleBinFound and NaniteStaleBinPrimitiveMarked events.
	TArray<uint32> StaleBinEventIDs;
	TArray<uint32> MarkedPrimitiveEventIDs;
};

class IRenderTraceProvider : public TraceServices::IProvider
{
public:
	using TEventTimeline = TraceServices::TMonotonicTimeline<FRenderTraceEvent>;

	virtual uint64 GetTimelinesModCount() const = 0;

	// Strings interned by the traced process (StringSpec events), by string ID. Returns null for unknown IDs.
	virtual const TCHAR* FindString(uint32 StringID) const = 0;
	virtual void EnumerateStrings(TFunctionRef<void(uint32 /*StringID*/, const TCHAR* /*String*/)> Callback) const = 0;

	// Note: none of the accessor methods which take an item ID do explicit bounds checking. If an invalid ID is passed, the TArray
	// operator[] will assert if checks are enabled, but otherwise garbage will be returned.

	// RHI command list handling.
	virtual int32 GetNumCommandLists() const = 0;
	virtual const FCommandListInstance& GetCommandList(uint32 ID) const = 0;
	virtual int32 GetNumCommandListTimelines() const = 0;
	virtual void ReadCommandListTimelines(TFunctionRef<void(uint32, const TEventTimeline&)> Callback) const = 0;

	// RDG pass handling.
	virtual int32 GetNumRDGPasses() const = 0;
	virtual const FRDGPassInstance& GetRDGPass(uint32 ID) const = 0;
	virtual void ReadRDGTimelines(TFunctionRef<void(uint32, uint32, const TEventTimeline&)> Callback) const = 0;
	virtual const TEventTimeline* GetRenderThreadSubmissionTimeline() const = 0;

	// RHI translate task handling.
	virtual int32 GetNumRHITranslateTasks() const = 0;
	virtual const FRHITranslateTask& GetRHITranslateTask(uint32 ID) const = 0;
	virtual uint32 FindRHITaskByPredicate(uint32 StartAtTaskID, double TimeRange, TFunctionRef<int(const FRHITranslateTask&)> Pred) const = 0;
	virtual void EnumerateRHITranslateTimelines(TFunctionRef<void(uint32, uint32, const TEventTimeline&)> Callback) const = 0;
	virtual const TEventTimeline* GetRHISubmissionTimeline() const = 0;

	// Platform payload handling.
	virtual int32 GetNumPlatformPayloads() const = 0;
	virtual const FPlatformPayload& GetPlatformPayload(uint32 ID) const = 0;

	// Sync point handling.
	virtual int32 GetNumSyncPoints() const = 0;
	virtual const FSyncPoint& GetSyncPoint(uint32 ID) const = 0;

	// Submission queue handling.
	virtual int32 GetNumSubmissionBatches() const = 0;
	virtual const FSubmissionBatch& GetSubmissionBatch(uint32 ID) const = 0;
	virtual const TEventTimeline* GetSubmissionQueueTimeline() const = 0;

	// Interrupt queue handling.
	virtual int32 GetNumInterruptWakeUps() const = 0;
	virtual const FInterruptWakeUp& GetInterruptWakeUp(uint32 ID) const = 0;
	virtual const TEventTimeline* GetInterruptTimeline() const = 0;

	// Material uniform buffer history. Incremented whenever any of the data below changes.
	virtual uint64 GetMaterialCacheModCount() const = 0;

	virtual int32 GetNumMaterialCacheEvents() const = 0;
	virtual const FMaterialCacheEvent& GetMaterialCacheEvent(uint32 ID) const = 0;

	virtual int32 GetNumUniformBuffers() const = 0;
	virtual const FUniformBufferInstance& GetUniformBuffer(uint32 ID) const = 0;
	virtual TConstArrayView<uint32> GetUniformBuffersAtAddress(uint64 Address) const = 0;

	virtual int32 GetNumMaterialProxies() const = 0;
	virtual const FMaterialProxyInstance& GetMaterialProxy(uint32 ID) const = 0;
	virtual TConstArrayView<uint32> GetMaterialProxiesAtAddress(uint64 Address) const = 0;

	virtual int32 GetNumPrimitiveSceneInfos() const = 0;
	virtual const FPrimitiveSceneInfoRecord& GetPrimitiveSceneInfo(uint32 ID) const = 0;

	virtual int32 GetNumMaterialUpdates() const = 0;
	virtual const FMaterialUpdateRecord& GetMaterialUpdate(uint32 ID) const = 0;

	// Returns the record ID for a traced update ID, or INVALID_EVENT_ID.
	virtual uint32 FindMaterialUpdate(uint64 UpdateID) const = 0;

	virtual int32 GetNumNaniteStaleBinScans() const = 0;
	virtual const FNaniteStaleBinScanRecord& GetNaniteStaleBinScan(uint32 ID) const = 0;
};

class IEditableRenderTraceProvider : public IRenderTraceProvider, public TraceServices::IEditableProvider
{
public:
	// Stores a copy of the string for the lifetime of the session and returns it.
	virtual const TCHAR* AddString(uint32 StringID, FStringView String) = 0;

	virtual TPair<uint32, FCommandListInstance&> AddCommandList(uint64 AppID, double Timestamp, ECommandListType Type) = 0;
	virtual FCommandListInstance& EditCommandList(uint32 ID) = 0;
	virtual void EnumerateCommandListsForEdit(TFunctionRef<void(uint32, FCommandListInstance&)> Callback) = 0;
	virtual TPair<uint32, TEventTimeline&> AddCommandListTimeline() = 0;
	virtual TEventTimeline& EditCommandListTimeline(uint32 Index) = 0;

	virtual TPair<uint32, FRDGPassInstance&> AddRDGPass(const TCHAR* Name, uint32 ThreadID, double Timestamp, ERDGPassType Type) = 0;
	virtual FRDGPassInstance& EditRDGPass(uint32 ID) = 0;
	virtual TEventTimeline& EditRDGThreadTimeline(uint32 ThreadID) = 0;
	virtual TEventTimeline& EditRenderThreadSubmissionTimeline() = 0;

	virtual TPair<uint32, FRHITranslateTask&> AddRHITranslateTask(uint64 AppID, ERHITranslateTaskType Type, uint32 ThreadID, double Timestamp) = 0;
	virtual FRHITranslateTask& EditRHITranslateTask(uint32 ID) = 0;
	virtual TEventTimeline& EditRHITranslateThreadTimeline(uint32 ThreadID) = 0;
	virtual TEventTimeline& EditRHISubmissionTimeline() = 0;

	virtual TPair<uint32, FPlatformPayload&> AddPlatformPayload(uint64 InAppID, double InStartTime, uint8 InPipeIdx) = 0;
	virtual FPlatformPayload& EditPlatformPayload(uint32 ID) = 0;

	virtual TPair<uint32, FSyncPoint&> AddSyncPoint(uint64 InAppID, ESyncPointType InType) = 0;
	virtual FSyncPoint& EditSyncPoint(uint32 ID) = 0;

	virtual TPair<uint32, FSubmissionBatch&> AddSubmissionBatch(uint32 ThreadID, double Timestamp) = 0;
	virtual FSubmissionBatch& EditSubmissionBatch(uint32 ID) = 0;
	virtual TEventTimeline& EditSubmissionQueueTimeline() = 0;

	virtual TPair<uint32, FInterruptWakeUp&> AddInterruptWakeUp(uint32 ThreadID, double Timestamp) = 0;
	virtual FInterruptWakeUp& EditInterruptWakeUp(uint32 ID) = 0;
	virtual TEventTimeline& EditInterruptTimeline() = 0;

	// The Edit methods count as modifications for GetMaterialCacheModCount().
	virtual TPair<uint32, FMaterialCacheEvent&> AddMaterialCacheEvent(EMaterialCacheEventType Type, uint32 ThreadID, double Timestamp) = 0;
	virtual FMaterialCacheEvent& EditMaterialCacheEvent(uint32 ID) = 0;

	virtual TPair<uint32, FUniformBufferInstance&> AddUniformBuffer(uint64 Address, double Timestamp, bool bCreateObserved) = 0;
	virtual FUniformBufferInstance& EditUniformBuffer(uint32 ID) = 0;

	virtual TPair<uint32, FMaterialProxyInstance&> AddMaterialProxy(uint64 Address, double Timestamp, bool bCreateObserved) = 0;
	virtual FMaterialProxyInstance& EditMaterialProxy(uint32 ID) = 0;

	virtual TPair<uint32, FPrimitiveSceneInfoRecord&> AddPrimitiveSceneInfo(uint64 Address, double Timestamp, bool bAddObserved) = 0;
	virtual FPrimitiveSceneInfoRecord& EditPrimitiveSceneInfo(uint32 ID) = 0;

	virtual TPair<uint32, FMaterialUpdateRecord&> AddMaterialUpdate(uint64 UpdateID, double Timestamp, bool bBeginObserved) = 0;
	virtual FMaterialUpdateRecord& EditMaterialUpdate(uint32 ID) = 0;

	virtual TPair<uint32, FNaniteStaleBinScanRecord&> AddNaniteStaleBinScan(uint64 ScanID, uint32 ThreadID, double Timestamp) = 0;
	virtual FNaniteStaleBinScanRecord& EditNaniteStaleBinScan(uint32 ID) = 0;
};

RENDERTRACEINSIGHTS_API FName GetRenderTraceProviderName();
RENDERTRACEINSIGHTS_API const IRenderTraceProvider* ReadRenderTraceProvider(const TraceServices::IAnalysisSession& Session);
RENDERTRACEINSIGHTS_API IEditableRenderTraceProvider* EditRenderTraceProvider(TraceServices::IAnalysisSession& Session);

} //namespace RenderTraceInsights
} //namespace UE
