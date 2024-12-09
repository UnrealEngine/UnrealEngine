// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RayTracingGeometryManagerInterface.h"

#include "Containers/SparseArray.h"
#include "Containers/Map.h"
#include "IO/IoBuffer.h"
#include "Serialization/BulkData.h"

#if RHI_RAYTRACING

class FPrimitiveSceneProxy;
class UStaticMesh;
class FRayTracingStreamableAsset;

class FRayTracingGeometryManager : public IRayTracingGeometryManager
{
public:

	ENGINE_API FRayTracingGeometryManager();
	ENGINE_API virtual ~FRayTracingGeometryManager();

	ENGINE_API virtual BuildRequestIndex RequestBuildAccelerationStructure(FRayTracingGeometry* InGeometry, ERTAccelerationStructureBuildPriority InPriority, EAccelerationStructureBuildMode InBuildMode) override;

	ENGINE_API virtual void RemoveBuildRequest(BuildRequestIndex InRequestIndex) override;
	ENGINE_API virtual void BoostPriority(BuildRequestIndex InRequestIndex, float InBoostValue) override;
	ENGINE_API virtual void ForceBuildIfPending(FRHIComputeCommandList& InCmdList, const TArrayView<const FRayTracingGeometry*> InGeometries) override;
	ENGINE_API virtual void ProcessBuildRequests(FRHIComputeCommandList& InCmdList, bool bInBuildAll = false) override;

	ENGINE_API virtual RayTracingGeometryHandle RegisterRayTracingGeometry(FRayTracingGeometry* InGeometry) override;
	ENGINE_API virtual void ReleaseRayTracingGeometryHandle(RayTracingGeometryHandle Handle) override;

	ENGINE_API virtual RayTracing::FGeometryGroupHandle RegisterRayTracingGeometryGroup(uint32 NumLODs, uint32 CurrentFirstLODIdx = 0) override;
	ENGINE_API virtual void ReleaseRayTracingGeometryGroup(RayTracing::FGeometryGroupHandle Handle) override;

	ENGINE_API virtual void RefreshRegisteredGeometry(RayTracingGeometryHandle Handle) override;

	void SetRayTracingGeometryStreamingData(const FRayTracingGeometry* Geometry, FRayTracingStreamableAsset& StreamableAsset);
	void SetRayTracingGeometryGroupCurrentFirstLODIndex(FRHICommandListBase& RHICmdList, RayTracing::FGeometryGroupHandle Handle, uint8 CurrentFirstLODIdx);

	ENGINE_API virtual void PreRender() override;
	ENGINE_API virtual void Tick(FRHICommandList& RHICmdList) override;

	ENGINE_API void RegisterProxyWithCachedRayTracingState(FPrimitiveSceneProxy* Proxy, RayTracing::FGeometryGroupHandle InRayTracingGeometryGroupHandle);
	ENGINE_API void UnregisterProxyWithCachedRayTracingState(FPrimitiveSceneProxy* Proxy, RayTracing::FGeometryGroupHandle InRayTracingGeometryGroupHandle);

	ENGINE_API virtual void RequestUpdateCachedRenderState(RayTracing::FGeometryGroupHandle InRayTracingGeometryGroupHandle) override;

	ENGINE_API void AddReferencedGeometry(const FRayTracingGeometry* Geometry);
	ENGINE_API void AddReferencedGeometryGroups(const TSet<RayTracing::FGeometryGroupHandle>& GeometryGroups);

#if DO_CHECK
	ENGINE_API bool IsGeometryReferenced(const FRayTracingGeometry* Geometry) const;
	ENGINE_API bool IsGeometryGroupReferenced(RayTracing::FGeometryGroupHandle GeometryGroup) const;
#endif

private:

	struct FBuildRequest
	{
		BuildRequestIndex RequestIndex = INDEX_NONE;

		float BuildPriority = 0.0f;
		FRayTracingGeometry* Owner;
		EAccelerationStructureBuildMode BuildMode;

		// TODO: Implement use-after-free checks in BuildRequestIndex using some bits to identify generation
	};

	void SetupBuildParams(const FBuildRequest& InBuildRequest, TArray<FRayTracingGeometryBuildParams>& InBuildParams, bool bRemoveFromRequestArray = true);

	void ReleaseRayTracingGeometryGroupReference(RayTracing::FGeometryGroupHandle Handle);

	bool RequestRayTracingGeometryStreamIn(FRHICommandList& RHICmdList, RayTracingGeometryHandle GeometryHandle);
	void ProcessCompletedStreamingRequests(FRHICommandList& RHICmdList);

	FCriticalSection RequestCS;

	TSparseArray<FBuildRequest> GeometryBuildRequests;

	// Working array with all active build build params in the RHI
	TArray<FBuildRequest> SortedRequests;
	TArray<FRayTracingGeometryBuildParams> BuildParams;

	// Operations such as registering geometry/groups can be done from different render command pipes (eg: SkeletalMesh)
	// so need to use critical section in relevant functions
	FCriticalSection MainCS;

	struct FRayTracingGeometryGroup
	{
		TArray<RayTracingGeometryHandle> GeometryHandles;

		TSet<FPrimitiveSceneProxy*> ProxiesWithCachedRayTracingState;

		uint8 CurrentFirstLODIdx = INDEX_NONE;

		// Due to the way we batch release FRenderResource and SceneProxies, 
		// ReleaseRayTracingGeometryGroup(...) can end up being called before all FRayTracingGeometry and SceneProxies are actually released.
		// To deal with this, we keep track of whether the group is still referenced and only release the group handle once all references are released.
		uint32 NumReferences = 0;

		// TODO: Implement use-after-free checks in RayTracing::FGeometryGroupHandle using some bits to identify generation
	};

	struct FRegisteredGeometry
	{
		FRayTracingGeometry* Geometry = nullptr;
		uint64 LastReferencedFrame = 0;
		uint32 Size = 0;

		FRayTracingStreamableAsset* StreamableAsset = nullptr;
		uint32 StreamableDataSize = 0;

		int16 StreamingRequestIndex = INDEX_NONE;

		enum class FStatus : uint8
		{
			StreamedOut,
			Streaming,
			StreamedIn,
		};

		FStatus Status = FStatus::StreamedOut;
	};

	struct FStreamingRequest
	{
		FIoBuffer RequestBuffer;
		FBulkDataBatchRequest Request;

		RayTracingGeometryHandle GeometryHandle = INDEX_NONE;

		bool bCancelled = false;

		bool IsValid() const { return (GeometryHandle != INDEX_NONE) || bCancelled; }

		void Cancel()
		{
			GeometryHandle = INDEX_NONE;
			bCancelled = true;

			if (Request.IsPending())
			{
				Request.Cancel();
			}
		}

		void Reset()
		{
			GeometryHandle = INDEX_NONE;
			bCancelled = false;

			checkf(!Request.IsPending(), TEXT("Can't cancel ray tracing geometry streaming request that is still in-flight."));
			Request.Reset();
			RequestBuffer = {};
		}
	};

	void CancelStreamingRequest(FRegisteredGeometry& RegisteredGeometry);

	// Helper function to stream out geometry
	// Must call this instead of FRayTracingGeometry::ReleaseRHIForStreaming() directly
	void StreamOutGeometry(FRHIResourceReplaceBatcher& Batcher, FRegisteredGeometry& RegisteredGeometry);

	// Helper function to evict geometry + necessary streaming management
	// Must call this instead of FRayTracingGeometry::Evict() directly
	void EvictGeometry(FRHICommandListBase& RHICmdList, FRegisteredGeometry& RegisteredGeometry);

	TSparseArray<FRayTracingGeometryGroup> RegisteredGroups;

	// Used for keeping track of geometries when ray tracing is dynamic
	TSparseArray<FRegisteredGeometry> RegisteredGeometries;

	TSet<RayTracingGeometryHandle> ResidentGeometries;
	uint64 TotalResidentSize = 0;

	TSet<RayTracingGeometryHandle> AlwaysResidentGeometries;
	uint64 TotalAlwaysResidentSize = 0;

	TSet<RayTracingGeometryHandle> EvictableGeometries;

	TSet<RayTracingGeometryHandle> ReferencedGeometryHandles;
	TSet<RayTracing::FGeometryGroupHandle> ReferencedGeometryGroups;

	TSet<RayTracingGeometryHandle> PendingStreamingRequests;

	TArray<FStreamingRequest> StreamingRequests;
	int32 NumStreamingRequests = 0;
	int32 NextStreamingRequestIndex = 0;

	bool bRenderedFrame = false;
};

#endif // RHI_RAYTRACING
