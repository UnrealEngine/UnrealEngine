// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING

#include "Async/TaskGraphInterfaces.h"
#include "Math/DoubleFloat.h"
#include "RHI.h"
#include "RHIUtilities.h"
#include "RHIGPUReadback.h"
#include "RenderGraphResources.h"
#include "Misc/MemStack.h"
#include "Misc/MTAccessDetector.h"
#include "Containers/ArrayView.h"
#include "Templates/PimplPtr.h"
#include "MeshPassProcessor.h"
#include "RayTracingShaderBindingTable.h"
#include "RayTracingInstanceBufferUtil.h"
#include "RayTracingInstanceBuffer.h"
#include "RayTracingGeometryTable.h"
#include "RayTracingGeometryInstance.h"
#include "RendererPrivateUtils.h"
#include "RayTracingGeometryManagerTypes.h"
#include "RayTracingDebugTypes.h"

class FGPUScene;
class FRHIRayTracingScene;
class FRHIShaderResourceView;
class FRayTracingGeometry;
class FRDGBuilder;
class FPrimitiveSceneProxy;

namespace RayTracing
{
	struct FGatherStats;
}

enum class ERayTracingSceneLayer : uint8
{
	Base = 0,
	Decals,
	FarField,

	NUM
};

struct FRayTracingFeedbackStatus
{
	int32 NumVisibleGeometries = 0;
	uint64 Age = 0;
	bool bEnabled = false;
	bool bHasResults = false;
	bool bFrozen = false;
};

/**
* Persistent representation of the scene for ray tracing.
* Manages top level acceleration structure instances, memory and build process.
*/
class FRayTracingScene
{
public:

	struct FInstanceHandle
	{
		FInstanceHandle()
			: Layer(ERayTracingSceneLayer::NUM)
			, Index(UINT32_MAX)
		{}

		bool IsValid() const
		{
			return Layer < ERayTracingSceneLayer::NUM && Index != UINT32_MAX;
		}

		// We currently need to store these handles in FPrimitiveSceneInfo but since that's a public header we can't use FRayTracingScene::FInstanceHandle directly.
		// For now we provide a way to cast FInstanceHandle to uint32 and then FRayTracingScene methods also accept uint32 "PackedHandle".
		// TODO: Consider moving this handle type to a public header to avoid this.
		uint32 AsUint32() const
		{
			return Index | (int32(Layer) << 24);
		}

	private:
		FInstanceHandle(ERayTracingSceneLayer InLayer, uint32 InIndex)
			: Layer(InLayer)
			, Index(InIndex)
		{}

		explicit FInstanceHandle(uint32 InPackedHandle)
			: Layer(ERayTracingSceneLayer(InPackedHandle >> 24))
			, Index(InPackedHandle & 0xFFFFFF)
		{}

		ERayTracingSceneLayer Layer;
		uint32 Index;

		friend class FRayTracingScene;
	};

	static const FInstanceHandle INVALID_INSTANCE_HANDLE;

	struct FViewHandle
	{
		FViewHandle()
			: Index(UINT32_MAX)
		{}

		bool IsValid() const
		{
			return Index != UINT32_MAX;
		}

	private:
		explicit FViewHandle(uint32 InIndex)
			: Index(InIndex)
		{}

		operator uint32()
		{
			return Index;
		}

		uint32 Index;

		friend class FRayTracingScene;
	};

	static const FViewHandle INVALID_VIEW_HANDLE;

	FRayTracingScene();
	~FRayTracingScene();

	FInstanceHandle AddCachedInstance(FRayTracingGeometryInstance Instance, ERayTracingSceneLayer Layer, const FPrimitiveSceneProxy* Proxy = nullptr, bool bDynamic = false, RayTracing::FGeometryHandle GeometryHandle = {});
	void FreeCachedInstance(FInstanceHandle Handle);
	void FreeCachedInstance(uint32 PackedHandle);

	void UpdateCachedInstanceGeometry(FInstanceHandle Handle, FRHIRayTracingGeometry* GeometryRHI, int32 InstanceContributionToHitGroupIndex);
	void UpdateCachedInstanceGeometry(uint32 Handle, FRHIRayTracingGeometry* GeometryRHI, int32 InstanceContributionToHitGroupIndex);

	FRHIRayTracingGeometry* GetCachedInstanceGeometry(FInstanceHandle Handle) const;
	FRHIRayTracingGeometry* GetCachedInstanceGeometry(uint32 PackedHandle) const;

	FInstanceHandle AddTransientInstance(FRayTracingGeometryInstance Instance, ERayTracingSceneLayer Layer, FViewHandle ViewHandle, const FPrimitiveSceneProxy* Proxy = nullptr, bool bDynamic = false, RayTracing::FGeometryHandle GeometryHandle = {}, uint32 ExtraDebugFlags = 0);

	void MarkInstanceVisible(FInstanceHandle Handle, FViewHandle ViewHandle);
	void MarkInstanceVisible(uint32 PackedHandle, FViewHandle ViewHandle);

	// Builds various metadata required to create the final scene.
	// Must be done before calling Create(...).
	void BuildInitializationData(bool bUseLightingChannels, bool bForceOpaque, bool bDisableTriangleCull);

	FViewHandle AddView(uint32 ViewKey);
	void RemoveView(uint32 ViewKey);

	// Allocates GPU memory to fit at least the current number of instances.
	// Kicks off instance buffer build to parallel thread along with RDG pass.
	void Update(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniformBuffer, const FGPUScene* GPUScene, ERDGPassFlags ComputePassFlags);

	void Build(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags, FRDGBufferRef DynamicGeometryScratchBuffer);

	void PostRender(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags = ERDGPassFlags::Compute);

	// Reset transient state/resources. Called after every render of the scene.
	void Reset();

	void EndFrame();

	// Prevent cached instances being added/freed (via validation checks) until Reset()
	// Must be done before adding transient instances.
	void LockCachedInstances()
	{
		bCachedInstancesLocked = true;
	}

	bool SetInstanceExtraDataBufferEnabled(bool bEnabled);
	bool SetTracingFeedbackEnabled(bool bEnabled);
	bool SetInstanceDebugDataEnabled(bool bEnabled);

	bool IsRayTracingFeedbackEnabled() const { return bTracingFeedbackEnabled; }
	bool IsInstanceDebugDataEnabled() const { return bInstanceDebugDataEnabled; }

	static bool IsTracingFeedbackFrozen();

	// Dynamic geometries hit by rays according to the latest completed feedback readback of this scene.
	// Returns null when feedback is disabled or no readback has completed yet, in which case no dynamic update may be skipped.
	const TSet<RayTracing::FGeometryHandle>* GetVisibleGeometries() const
	{
		return (bTracingFeedbackEnabled && bHasVisibleGeometries) ? &VisibleGeometries : nullptr;
	}

	// Consumes the completed feedback readbacks. Call right before GetVisibleGeometries() is used, to pick up readbacks that completed since PostRender().
	void ProcessFeedbackReadbacks();

	// Records the feedback state for the debug view and stats. Call where the dynamic geometry updates are scheduled.
	void CaptureTracingFeedbackStatus();
	const FRayTracingFeedbackStatus& GetTracingFeedbackStatus() const { return TracingFeedbackStatus; }

	// Allocates temporary memory that will be valid until the next Reset().
	// Can be used to store temporary instance transforms, user data, etc.
	template <typename T>
	TArrayView<T> Allocate(int32 Count)
	{
		return MakeArrayView(new(Allocator) T[Count], Count);
	}

	// Returns true if RHI ray tracing scene has been created.
	// i.e. returns true after BeginCreate() and before Reset().
	RENDERER_API bool IsCreated() const;

	// Returns RayTracingSceneRHI object (may return null).
	RENDERER_API  FRHIRayTracingScene* GetRHIRayTracingScene(ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const;

	// Similar to GetRayTracingScene, but checks that ray tracing scene RHI object is valid.
	RENDERER_API  FRHIRayTracingScene* GetRHIRayTracingSceneChecked(ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const;

	// Creates new RHI view of a layer. Can only be used on valid ray tracing scene. 
	RENDERER_API FShaderResourceViewRHIRef CreateLayerViewRHI(FRHICommandListBase& RHICmdList, ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const;

	// Returns RDG view of a layer. Can only be used on valid ray tracing scene.
	RENDERER_API FRDGBufferSRVRef GetLayerView(ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const;

	// Feedback	
	RENDERER_API FRDGBufferUAVRef GetInstanceHitCountBufferUAV(ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const;

	FRDGBufferRef GetInstanceBuffer(ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const { return Layers[uint8(Layer)].Views[ViewHandle].InstanceBuffer; }

	TConstArrayView<FRayTracingGeometryInstance> GetInstances(ERayTracingSceneLayer Layer) const { return MakeArrayView(Layers[uint8(Layer)].Instances); }

	// Transient instances only: changing the geometry of a cached instance must go through UpdateCachedInstanceGeometry() to keep its GeometryTable slot.
	FRayTracingGeometryInstance& GetInstance(FInstanceHandle Handle)
	{
		FLayer& Layer = Layers[uint8(Handle.Layer)];
		check(Handle.Index >= Layer.GetCachedInstanceSectionSize());
		return Layer.Instances[Handle.Index];
	}

	uint32 GetNumTLASInstances(ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const;

	FRDGBufferRef GetInstanceDebugBuffer(ERayTracingSceneLayer Layer) const { return Layers[uint8(Layer)].InstanceDebugBuffer; }

	FRDGBufferRef GetInstanceExtraDataBuffer(ERayTracingSceneLayer Layer, FViewHandle ViewHandle) const { return Layers[uint8(Layer)].Views[ViewHandle].InstanceExtraDataBuffer; }

	void SetViewParams(FViewHandle ViewHandle, const FViewMatrices& ViewMatrices, const FRayTracingCullingParameters& CullingParameters);

	FVector GetPreViewTranslation(FViewHandle ViewHandle) const { return ViewParameters[ViewHandle].PreViewTranslation; }

	// Adds the counters of the current scene renderer to the frame's 'stat RayTracingScene' totals, which are summed over every scene
	// and renderer and published at the end of the render thread frame. Call on the render thread after Update().
	void SubmitStats(const RayTracing::FGatherStats& GatherStats);

public:

	// Public members for initial refactoring step (previously were public members of FViewInfo).

	uint8 LightingChannelAndMask = 0xFF;

	UE::Tasks::FTask InitTask; // Task to asynchronously call BuildInitializationData()

private:

	void FinishTracingFeedback(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags);
	void FinishStats(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags);

	void ProcessStatsReadbacks();

	void ReleaseReadbackBuffers();
	void ReleaseFeedbackReadbackBuffers();

	struct FLayerView
	{
		// Instances are split into independent streams, each built by its own dispatch into a disjoint range of InstanceBuffer.
		FRayTracingInstanceStream InstanceStream;
		FRayTracingInstanceStreamData NaniteInstanceStreamData;

		FRayTracingSceneRHIRef RayTracingSceneRHI;

		FRDGBufferRef InstanceBuffer = nullptr;
		FRDGBufferRef HitGroupContributionsBuffer = nullptr;
		FRDGBufferRef BuildScratchBuffer = nullptr;

		// Feedback		
		FRDGBufferRef InstanceHitCountBuffer = nullptr;
		FRDGBufferUAVRef InstanceHitCountBufferUAV = nullptr;
		FRDGBufferRef AccelerationStructureIndexBuffer = nullptr;

		TRefCountPtr<FRDGPooledBuffer> RayTracingScenePooledBuffer;
		FRDGBufferRef RayTracingSceneBufferRDG = nullptr;
		FRDGBufferSRVRef RayTracingSceneBufferSRV = nullptr;

		FRDGBufferRef InstanceExtraDataBuffer = nullptr;

		TBitArray<> VisibleInstances;
		TBitArray<> VisibleNaniteInstances;

		uint32 NumActiveInstances = 0;
		uint32 MaxNumInstances = 0;
	};

	struct FLayer
	{
		uint32 GetCachedInstanceSectionSize() const;

		// Feedback
		FRDGBufferRef InstanceGeometryHandleBuffer = nullptr;
		TArray<RayTracing::FGeometryHandle> InstanceGeometryHandles;

		// Special data for debugging purposes
		FRDGBufferRef InstanceDebugBuffer = nullptr;

		// Persistent storage for ray tracing instance descriptors.
		// The array is divided into two sections [Cached instances | Transient Instances]
		// Transient instances are cleared every frame.
		TArray<FRayTracingGeometryInstance> Instances;

		// Mirrors ERayTracingInstanceFlags::NaniteRayTracing of each entry in Instances, kept in lockstep with it.
		// Used to speed up MarkInstanceVisibleInStream(...) by avoiding reading from Instances array.
		TBitArray<> NaniteInstanceMask;

		// GeometryTable slot of each cached instance, FRayTracingGeometryTable::InvalidSlot for free entries and Nanite ray tracing instances.
		// Covers the cached section of Instances only.
		TArray<uint32> CachedGeometrySlots;

		// Persistent instance records, one per cached instance, which the TLAS instances of visible cached instances are written from.
		// Indexed like the cached section of Instances.
		// Dirty bits are set when a record's instance is added or its geometry changes, and accumulate until the next upload.
		TBitArray<> MultiTransformMask;
		TBitArray<> DirtyRecords;
		TPersistentStructuredBuffer<FRayTracingPersistentInstanceRecord> PersistentRecordBuffer{ 0, TEXT("FRayTracingScene::PersistentInstanceRecords") };

		TArray<FRayTracingInstanceDebugData> InstancesDebugData;

		TArray<int32> CachedInstancesFreeList;

		uint32 NumCachedInstances = 0;

		// Transient instances added since the last Reset(), split by AddTransientInstance's bDynamic.
		uint32 NumTransientStaticInstances = 0;
		uint32 NumTransientDynamicInstances = 0;

		TArray<FLayerView> Views;

		FName Name;
	};

	TArray<FLayer> Layers;

	// Shared by all layers. Changes only while cached instances are unlocked.
	FRayTracingGeometryTable GeometryTable;

	// Flag modifiers of the renderer currently using the scene, set by BuildInitializationData().
	ERayTracingInstanceFlagModifiers InstanceFlagModifiers = ERayTracingInstanceFlagModifiers::None;

	// Flag modifiers baked into the uploaded persistent records. New records start dirty, so the initial value needs no special case.
	ERayTracingInstanceFlagModifiers PersistentRecordFlagModifiers = ERayTracingInstanceFlagModifiers::None;

	// Records scattered to the GPU since the previous SubmitStats().
	uint32 NumPersistentRecordsUploaded = 0;

	// Uploads the dirty records of Layer and returns its record buffer, or null when the layer has no cached instances.
	FRDGBufferRef UploadPersistentInstanceRecords(FRDGBuilder& GraphBuilder, FLayer& Layer);

	static void MarkInstanceVisibleInStream(const FLayer& Layer, FLayerView& LayerView, int32 InstanceIndex);

	static uint32 GetNumNaniteInstances(const FLayerView& LayerView);

	// Transient memory allocator
	FMemStackBase Allocator;

	struct FViewParameters
	{
		// Points into the FViewInfo of the renderer that added the view, so it is only valid until Reset().
		const FRayTracingCullingParameters* CullingParameters = nullptr;

		// Used for transforming to translated world space in which TLAS was built.
		FVector PreViewTranslation;

		uint32 ViewKey = 0;
	};

	TArray<FViewParameters> ViewParameters;

	TSparseArray<int32> ActiveViews;
	TMap<uint32, int32> ViewIndexMap;
	TArray<int32> TransientViewIndices;

	// Views added since the last Reset(), i.e. those of the scene renderer currently using the scene.
	// Persistent views stay in ActiveViews across all renderers of a frame, but only the renderer that added a view
	// has gathered its instances, so every per-view build step must iterate this list rather than ActiveViews.
	TArray<int32> CurrentRendererViewIndices;

	bool bInstanceExtraDataBufferEnabled = false;
	bool bTracingFeedbackEnabled = false;
	bool bInstanceDebugDataEnabled = false;

	bool bInitializationDataBuilt = false;

	// Set by Update(), cleared by Reset(). Backs IsCreated(), which must not see a scene built by an earlier render.
	bool bCreatedThisRender = false;

	// Set by Update(), cleared by EndFrame(). Keeps resources alive while any render of the engine frame uses ray tracing.
	bool bUsedThisFrame = false;

	// Adding/freeing cached instances is not allowed when this bool is set (used for validation)
	bool bCachedInstancesLocked = false;

	// Cached instance changes since the previous SubmitStats(). Each one would dirty a persistent instance record.
	uint32 NumCachedInstancesAdded = 0;
	uint32 NumCachedInstancesFreed = 0;
	uint32 NumCachedInstanceGeometryUpdates = 0;

	// Stats frame in which SubmitStats() last counted the cached instances, which all renderers of this scene share.
	uint32 StatsFrame = 0;

	// Validates concurrent access to Layer.Instances (debug-only, no actual locking).
	// WRITE = structural mutation (Add/resize). READ = element-level access (safe to overlap if different indices).
	UE_MT_DECLARE_RW_ACCESS_DETECTOR(InstancesAccessDetector);

	struct FFeedbackReadbackData
	{
		FRHIGPUBufferReadback* GeometryHandleReadbackBuffer = nullptr;
		FRHIGPUBufferReadback* GeometryCountReadbackBuffer = nullptr;
	};

	const uint32 MaxReadbackBuffers = 4;

	FRDGBufferRef InstanceStatsBuffer = nullptr;

	TArray<FFeedbackReadbackData> FeedbackReadback;
	uint32 FeedbackReadbackWriteIndex = 0;
	uint32 FeedbackReadbackNumPending = 0;

	FRayTracingFeedbackStatus TracingFeedbackStatus;

	// Replaced only when a feedback readback completes, so frames without a completed readback keep using the previous results.
	TSet<RayTracing::FGeometryHandle> VisibleGeometries;
	uint64 VisibleGeometriesFrame = 0;
	bool bHasVisibleGeometries = false;

	void ResetVisibleGeometries();

	struct FStatsReadbackView
	{
		uint32 ViewKey = 0;
		int32 ViewIndex = INDEX_NONE;
	};

	struct FStatsReadbackData
	{
		FRHIGPUBufferReadback* ReadbackBuffer = nullptr;
		TArray<FStatsReadbackView> RecordedViews;
		uint32 MaxNumViews = 0;
	};

	TArray<FStatsReadbackData> StatsReadback;
	uint32 StatsReadbackWriteIndex = 0;
	uint32 StatsReadbackNumPending = 0;
};

#endif // RHI_RAYTRACING
