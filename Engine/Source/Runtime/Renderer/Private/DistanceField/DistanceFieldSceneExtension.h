// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ScenePrimitiveId.h"
#include "RenderTransform.h"      // FRenderBounds
#include "RenderResource.h"
#include "RenderGraphResources.h"
#include "UnifiedBuffer.h"
#include "TextureLayout3d.h"
#include "GrowOnlySpanAllocator.h"
#include "Containers/SparseSet.h"
#include "GlobalDistanceField.h"  // GDF_Num, FGlobalDFCacheType
#include "SceneExtensions.h"
#include "ScenePrimitiveDataRenderer.h"  // FScenePrimitiveData::FDataArrayDirty
#include "IO/IoDispatcher.h"
#include "Serialization/BulkData.h"  // FByteBulkData (typedef)

struct IPooledRenderTarget;
class AWorldSettings;
class FPrimitiveSceneInfo;
class FPrimitiveSceneProxy;
class FRDGBuilder;
struct FSceneRenderUpdateInputs;
class FScene;
class FGlobalShaderMap;
class FDistanceFieldVolumeData;
class FDistanceFieldObjectBuffers;
struct FDistanceFieldAsyncUpdateParameters;
class FDistanceFieldObjectBufferParameters;
class FDistanceFieldAtlasParameters;
class FRHIGPUBufferReadback;
class FSceneRenderer;
class FDistanceFieldAOParameters;
struct FSceneTextures;
class IAsyncReadFileHandle;
class IAsyncReadRequest;

class FPrimitiveAndInstance
{
public:
	FPrimitiveAndInstance(
		const FMatrix& InLocalToWorld,
		const FBox& InWorldBounds,
		SceneData::FPrimitiveId InScenePrimitiveId,
		int32 InInstanceIndex,
		FSetElementId InAssetSetId)
	: ScenePrimitiveId(InScenePrimitiveId)
	, InstanceIndex(InInstanceIndex)
	, AssetSetId(InAssetSetId)
	{
		SetTransformAndBounds(InLocalToWorld, InWorldBounds);
	}

	FVector Origin;
	FVector3f TransformRows[3];

	FRenderBounds WorldBoundsRelativeToOrigin;

	SceneData::FPrimitiveId ScenePrimitiveId;
	int32 InstanceIndex;
	FSetElementId AssetSetId;


	FORCEINLINE void SetTransformAndBounds(const FMatrix& InLocalToWorld, const FBox& InWorldBounds)
	{
		TransformRows[0] = FVector3f((float)InLocalToWorld.M[0][0], (float)InLocalToWorld.M[0][1], (float)InLocalToWorld.M[0][2]);
		TransformRows[1] = FVector3f((float)InLocalToWorld.M[1][0], (float)InLocalToWorld.M[1][1], (float)InLocalToWorld.M[1][2]);
		TransformRows[2] = FVector3f((float)InLocalToWorld.M[2][0], (float)InLocalToWorld.M[2][1], (float)InLocalToWorld.M[2][2]);
		Origin = FVector(InLocalToWorld.M[3][0], InLocalToWorld.M[3][1], InLocalToWorld.M[3][2]);

		WorldBoundsRelativeToOrigin = InWorldBounds.ShiftBy(-Origin);
	}

	FORCEINLINE FMatrix GetLocalToWorld() const
	{
		FMatrix Matrix;
		Matrix.M[0][0] = TransformRows[0].X;
		Matrix.M[0][1] = TransformRows[0].Y;
		Matrix.M[0][2] = TransformRows[0].Z;
		Matrix.M[0][3] = 0.0f;
		Matrix.M[1][0] = TransformRows[1].X;
		Matrix.M[1][1] = TransformRows[1].Y;
		Matrix.M[1][2] = TransformRows[1].Z;
		Matrix.M[1][3] = 0.0f;
		Matrix.M[2][0] = TransformRows[2].X;
		Matrix.M[2][1] = TransformRows[2].Y;
		Matrix.M[2][2] = TransformRows[2].Z;
		Matrix.M[2][3] = 0.0f;
		Matrix.M[3][0] = Origin.X;
		Matrix.M[3][1] = Origin.Y;
		Matrix.M[3][2] = Origin.Z;
		Matrix.M[3][3] = 1.0f;
		return Matrix;
	}

	FORCEINLINE FBox GetWorldBounds() const
	{
		FBox WorldBoundsRelativeToOriginDoublePrecision = WorldBoundsRelativeToOrigin.ToBox();
		return WorldBoundsRelativeToOriginDoublePrecision.ShiftBy(Origin);
	}
};

struct FDistanceFieldRegistration
{
	TArray<int32, TInlineAllocator<1>> InstanceIndices;
	uint64 DataId = 0;
	bool bSupportsDistanceFieldRepresentation : 1 = false;
	bool bSupportsHeightfieldRepresentation : 1 = false;
};

class FPrimitiveRemoveInfo
{
public:
	FPrimitiveRemoveInfo(const FPrimitiveSceneInfo* InPrimitive, const FDistanceFieldRegistration& InRegistration);

	TArray<int32, TInlineAllocator<1>> DistanceFieldInstanceIndices;
	uint64 DistanceFieldDataId = 0;
	bool bOftenMoving;
};

class FHeightFieldPrimitiveRemoveInfo : public FPrimitiveRemoveInfo
{
public:
	FHeightFieldPrimitiveRemoveInfo(const FPrimitiveSceneInfo* InPrimitive, const FDistanceFieldRegistration& InRegistration);

	FBox WorldBounds;
};

/** Identifies a mip of a distance field atlas. */
class FDistanceFieldAssetMipId
{
public:

	FDistanceFieldAssetMipId(FSetElementId InAssetId, int32 InReversedMipIndex = 0) :
		AssetId(InAssetId),
		ReversedMipIndex(InReversedMipIndex)
	{}

	FSetElementId AssetId;
	int32 ReversedMipIndex;
};

/** Stores distance field mip relocation data. */
class FDistanceFieldAssetMipRelocation
{
public:
	FDistanceFieldAssetMipRelocation(FIntVector InIndirectionDimensions, FIntVector InSrcPosition, FIntVector InDstPosition) :
		IndirectionDimensions(InIndirectionDimensions),
		SrcPosition(InSrcPosition),
		DstPosition(InDstPosition)
	{}

	FIntVector IndirectionDimensions;
	FIntVector SrcPosition;
	FIntVector DstPosition;
};

/** Stores state about a distance field mip that is tracked by the scene. */
class FDistanceFieldAssetMipState
{
public:

	FDistanceFieldAssetMipState() :
		IndirectionDimensions(FIntVector(0, 0, 0)),
		IndirectionTableOffset(-1),
		NumBricks(0)
	{}

	FIntVector IndirectionDimensions;
	int32 IndirectionTableOffset;
	FIntVector IndirectionAtlasOffset;
	int32 NumBricks;
	TArray<int32, TInlineAllocator<4>> AllocatedBlocks;
};

class FDistanceFieldAssetState
{
public:

	FDistanceFieldAssetState() :
		BuiltData(nullptr),
		BuiltDataId(0),
		RefCount(0),
		WantedNumMips(0)
	{}

	const FDistanceFieldVolumeData* BuiltData;
	uint64 BuiltDataId;
	int32 RefCount;
	int32 WantedNumMips;
	TArray<FDistanceFieldAssetMipState, TInlineAllocator<3>> ReversedMips;
};

struct TFDistanceFieldAssetStateFuncs : BaseKeyFuncs<FDistanceFieldAssetState, uint64, /* bInAllowDuplicateKeys = */ false>
{
	static FORCEINLINE KeyInitType GetSetKey(ElementInitType Element)
	{
		return Element.BuiltDataId;
	}
	static bool Matches(KeyInitType A,KeyInitType B)
	{
		return A == B;
	}
	static FORCEINLINE uint32 GetKeyHash(KeyInitType Key)
	{
		return GetTypeHash(Key);
	}
};

class FDistanceFieldBlockAllocator
{
public:
	void Allocate(int32 NumBlocks, TArray<int32, TInlineAllocator<4>>& OutBlocks);

	void Free(const TArray<int32, TInlineAllocator<4>>& ElementRange);

	int32 GetMaxSize() const
	{
		return MaxNumBlocks;
	}

	int32 GetAllocatedSize() const
	{
		return MaxNumBlocks - FreeBlocks.Num();
	}

private:
	int32 MaxNumBlocks = 0;
	TArray<int32, TInlineAllocator<4>> FreeBlocks;
};

struct FDistanceFieldReadRequest
{
	// SDF scene context
	FSetElementId AssetSetId;
	int32 ReversedMipIndex = 0;
	int32 NumDistanceFieldBricks = 0;
	uint64 BuiltDataId = 0;

	// Used when BulkData is nullptr
	const uint8* AlwaysLoadedDataPtr = nullptr;

	// Inputs of read request
	const FByteBulkData* BulkData = nullptr;
	uint32 BulkOffset = 0;
	uint32 BulkSize = 0;

	// Outputs of read request
	uint8* ReadOutputDataPtr = nullptr;
	FIoRequest Request;
	IAsyncReadFileHandle* AsyncHandle = nullptr;
	IAsyncReadRequest* AsyncRequest = nullptr;
};

/** Scene data used to manage distance field object buffers on the GPU. */
class FDistanceFieldSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FDistanceFieldSceneExtension);

public:
	UE_NONCOPYABLE(FDistanceFieldSceneExtension)

	FDistanceFieldSceneExtension(FScene& InScene);
	~FDistanceFieldSceneExtension();

	static bool ShouldCreateExtension(FScene& InScene);
	virtual ISceneExtensionUpdater* CreateUpdater() override;
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	virtual void InitExtension(FScene& InScene) override;

	/** Game thread. Picks up edited world settings; the render thread sees them after the enqueued update runs. */
	void UpdateSceneSettings(const AWorldSettings& WorldSettings);

	/** Occlusion distance of distance field AO when no movable sky light overrides it. */
	float GetDefaultMaxDistanceFieldOcclusionDistance() const { return DefaultMaxDistanceFieldOcclusionDistance; }

	/** View distance covered by the global distance field clipmaps. */
	float GetGlobalDistanceFieldViewDistance() const { return GlobalDistanceFieldViewDistance; }

	/** The primitive's slots in the object buffers. Empty view for unregistered primitives. */
	TConstArrayView<int32> GetPrimitiveInstanceIndices(SceneData::FPrimitiveId ScenePrimitiveId) const
	{
		return Registrations.Contains(ScenePrimitiveId) ? Registrations[ScenePrimitiveId].InstanceIndices : TConstArrayView<int32>();
	}
	void VerifyIntegrity();
	void ListMeshDistanceFields(bool bDumpAssetStats) const;

	FDistanceFieldObjectBufferParameters SetupObjectBufferParameters(FRDGBuilder& GraphBuilder) const;
	FDistanceFieldAtlasParameters SetupAtlasParameters(FRDGBuilder& GraphBuilder) const;
	bool ShouldRenderDistanceFieldLighting(TConstArrayView<class FViewInfo> Views) const;

	void UpdateDistanceFieldObjectBuffers(
		FRDGBuilder& GraphBuilder,
		TArray<FDistanceFieldAssetMipId>& DistanceFieldAssetAdds,
		TArray<FSetElementId>& DistanceFieldAssetRemoves);

	void UpdateDistanceFieldAtlas(
		FRDGBuilder& GraphBuilder,
		const FSceneRenderUpdateInputs& SceneUpdateInputs,
		TArray<FDistanceFieldAssetMipId>& DistanceFieldAssetAdds,
		TArray<FSetElementId>& DistanceFieldAssetRemoves);

	void UpdateGlobalHeightFieldObjectBuffers(FRDGBuilder& GraphBuilder, const TArray<uint32>& IndicesToUpdateInHeightFieldObjectBuffers);

	bool HasPendingUploads() const
	{
		return IndicesToUpdateInObjectBuffers.Num() > 0;
	}

	bool HasPendingStreaming() const
	{
		return bHasPendingStreaming;
	}

	inline bool CanUse16BitObjectIndices() const
	{
		return bCanUse16BitObjectIndices && (NumObjectsInBuffer < (1 << 16));
	}

	const FDistanceFieldObjectBuffers* GetCurrentObjectBuffers() const
	{
		return ObjectBuffers;
	}

	const FDistanceFieldObjectBuffers* GetHeightFieldObjectBuffers() const
	{
		return HeightFieldObjectBuffers;
	}

	// Counts in the uploaded buffers, which is updated during Render and thus may not match CPU-side object counts.
	int32 NumObjectsInBuffer = 0;
	int32 NumHeightfieldObjectsInBuffer = 0;
	FDistanceFieldObjectBuffers* ObjectBuffers;
	FDistanceFieldObjectBuffers* HeightFieldObjectBuffers;

	FRDGScatterUploadBuffer UploadHeightFieldDataBuffer;
	FRDGScatterUploadBuffer UploadHeightFieldBoundsBuffer;
	FRDGAsyncScatterUploadBuffer UploadDistanceFieldDataBuffer;
	FRDGAsyncScatterUploadBuffer UploadDistanceFieldBoundsBuffer;

	// track indices that need to be updated using both an array and a set
	// array is used for fast iteration and support ParallelFor
	// set is used to prevent duplicate indices
	TArray<int32> IndicesToUpdateInObjectBuffers;
	TSet<int32> IndicesToUpdateInObjectBuffersSet;

	TSparseSet<FDistanceFieldAssetState, TFDistanceFieldAssetStateFuncs> AssetStateArray;
	TRefCountPtr<FRDGPooledBuffer> AssetDataBuffer;
	FRDGAsyncScatterUploadBuffer AssetDataUploadBuffer;

	TArray<FRHIGPUBufferReadback*> StreamingRequestReadbackBuffers;
	uint32 MaxStreamingReadbackBuffers = 4;
	uint32 ReadbackBuffersWriteIndex = 0;
	uint32 ReadbackBuffersNumPending = 0;

	FGrowOnlySpanAllocator IndirectionTableAllocator;
	TRefCountPtr<FRDGPooledBuffer> IndirectionTable;
	FRDGAsyncScatterUploadBuffer IndirectionTableUploadBuffer;

	TRefCountPtr<IPooledRenderTarget> IndirectionAtlas;
	FTextureLayout3d IndirectionAtlasLayout;

	FDistanceFieldBlockAllocator DistanceFieldAtlasBlockAllocator;
	TRefCountPtr<IPooledRenderTarget> DistanceFieldBrickVolumeTexture;
	FIntVector BrickTextureDimensionsInBricks;

	TArray<FDistanceFieldReadRequest> ReadRequests;
	bool bHasPendingStreaming = false;

	/** Stores the primitive and instance index of every entry in the object buffer. */
	TArray<FPrimitiveAndInstance> PrimitiveInstanceMapping;
	TArray<FPrimitiveSceneInfo*> HeightfieldPrimitives;

	/** Update-or-re-add requests, consumed by ProcessPendingOperations in the same scene update. */
	FScenePrimitiveData::FDataArrayDirty PendingUpdatePrimitives;

	/** Remove requests, consumed from the live registration; deleted primitives are snapshotted in PreSceneUpdate instead. */
	FScenePrimitiveData::FDataArrayDirty PendingRemovePrimitives;

	/** Per-primitive distance field registrations. Entries are auto-destructed when the persistent id is freed. */
	FScenePrimitiveData::TDataArraySparse<FDistanceFieldRegistration> Registrations;

	using FRegistrationsWriteView = decltype(Registrations.GetWriteView());

	/** Accumulated across scene updates; drained at render prep, which may not run every update. */
	TArray<FDistanceFieldAssetMipId> PendingAssetAdds;
	TArray<FSetElementId> PendingAssetRemoves;

	/** Touched heightfield slots, accumulated across scene updates; may contain duplicates and stale indices, the drain filters them. */
	TArray<uint32> PendingHeightFieldIndicesToUpdate;
	TArray<FBox> PrimitiveModifiedBounds[GDF_Num];

	int32 HeightFieldAtlasGeneration;
	int32 HFVisibilityAtlasGenerattion;

	bool bTrackAllPrimitives;
	bool bCanUse16BitObjectIndices;

private:
	// The values of the AWorldSettings constructor, kept by a scene created without a world.
	float DefaultMaxDistanceFieldOcclusionDistance = 600.0f;
	float GlobalDistanceFieldViewDistance = 20000.0f;

	void ProcessStreamingRequestsFromGPU(
		TArray<FDistanceFieldReadRequest>& NewReadRequests,
		TArray<FDistanceFieldAssetMipId>& AssetDataUploads);

	void ProcessReadRequests(
		TArray<FDistanceFieldAssetMipId>& AssetDataUploads,
		TArray<FDistanceFieldAssetMipId>& DistanceFieldAssetMipAdds,
		TArray<FDistanceFieldReadRequest>& ReadRequestsToUpload,
		TArray<FDistanceFieldReadRequest>& ReadRequestsToCleanUp);

	FRDGTexture* ResizeBrickAtlasIfNeeded(FRDGBuilder& GraphBuilder, FGlobalShaderMap* GlobalShaderMap);

	bool ResizeIndirectionAtlasIfNeeded(FRDGBuilder& GraphBuilder, FGlobalShaderMap* GlobalShaderMap, FRDGTexture*& OutTexture);

	void DefragmentIndirectionAtlas(FIntVector MinSize, TArray<FDistanceFieldAssetMipRelocation>& Relocations);

	void UploadAssetData(FRDGBuilder& GraphBuilder, const TArray<FDistanceFieldAssetMipId>& AssetDataUploads, FRDGBuffer* AssetDataBufferRDG);

	void UploadAllAssetData(FRDGBuilder& GraphBuilder, FRDGBuffer* AssetDataBufferRDG);

	void AsyncUpdate(FRHICommandListBase& RHICmdList, FDistanceFieldAsyncUpdateParameters& UpdateParameters);

	void GenerateStreamingRequests(FRDGBuilder& GraphBuilder, const FSceneRenderUpdateInputs& SceneUpdateInputs);

	void ProcessDistanceFieldObjectRemoves(FRegistrationsWriteView& RegistrationsRW, const TArray<FPrimitiveRemoveInfo>& Removes, TArray<FSetElementId>& DistanceFieldAssetRemoves);

	void ProcessPendingHeightFieldPrimitiveAddAndRemoveOps(FRegistrationsWriteView& RegistrationsRW, const TArray<FHeightFieldPrimitiveRemoveInfo>& Removes, TConstArrayView<FPrimitiveSceneInfo*> Adds);

	void AddHeightFieldAtlasAllocations(FPrimitiveSceneInfo* InPrimitive);
	void RemoveHeightFieldAtlasAllocations(FPrimitiveSceneInfo* InPrimitive);

	static bool IncludePrimitiveInSceneData(bool bTrackAllPrimitives, const FPrimitiveSceneProxy* Proxy);

	friend class FDistanceFieldStreamingUpdateTask;
	friend class FDistanceFieldSceneExtensionUpdater;
};

/** PreSceneUpdate snapshots deleted primitives' registrations while still alive; PostSceneUpdate consumes all queued operations. */
class FDistanceFieldSceneExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FDistanceFieldSceneExtensionUpdater, FDistanceFieldSceneExtension);

public:
	FDistanceFieldSceneExtensionUpdater(FDistanceFieldSceneExtension& InExtension) : Extension(&InExtension) {}

	virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override;
	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override;

private:
	void ProcessPendingOperations();

	FDistanceFieldSceneExtension* Extension = nullptr;

	/** Registration snapshots to remove this update: deleted primitives from PreSceneUpdate, mask requests at consume. */
	TArray<FPrimitiveRemoveInfo> PrimitiveRemoves;
	TArray<FHeightFieldPrimitiveRemoveInfo> HeightFieldRemoves;
};

/** Renders distance field ambient occlusion for the scene renderer it is attached to. */
class FDistanceFieldSceneRenderer final : public ISceneExtensionRenderer
{
	DECLARE_SCENE_EXTENSION_RENDERER(FDistanceFieldSceneRenderer, FDistanceFieldSceneExtension);

public:
	explicit FDistanceFieldSceneRenderer(FSceneRendererBase& InSceneRenderer);

	/** Render Ambient Occlusion using mesh distance fields and the surface cache, which supports dynamic rigid meshes. */
	void RenderDistanceFieldLighting(
		FRDGBuilder& GraphBuilder,
		const FSceneTextures& SceneTextures,
		const FDistanceFieldAOParameters& Parameters,
		TArray<FRDGTextureRef>& OutDynamicBentNormalAOTextures,
		bool bModulateToSceneColor,
		bool bModulateToScreenSpaceAO = false);

	/** Computes DFAO, modulates it to scene color (which is assumed to contain diffuse indirect lighting), and stores the output bent normal for use occluding specular. */
	void RenderDFAOAsIndirectShadowing(FRDGBuilder& GraphBuilder, const FSceneTextures& SceneTextures, bool bAnyViewHasGIMethodSupportingDFAO);

	/** Computes DFAO for dynamic sky light shadowing and stores the output bent normal. */
	void RenderDynamicSkyLightBentNormalAO(FRDGBuilder& GraphBuilder, const FSceneTextures& SceneTextures, const FDistanceFieldAOParameters& Parameters);

	/** Bent normal stored by RenderDFAOAsIndirectShadowing or RenderDynamicSkyLightBentNormalAO; null when neither rendered. */
	FRDGTextureRef GetDynamicBentNormalAOTexture(int32 ViewIndex) const
	{
		return DynamicBentNormalAOTextures.IsValidIndex(ViewIndex) ? DynamicBentNormalAOTextures[ViewIndex] : nullptr;
	}

	/** Mobile: decides, once the views are set up, whether DFAO is rendered this frame. Runtime reflection captures should support DFAO. Offline reflection captures do not. */
	void InitMobileDistanceFieldAO(bool bAnyViewHasGIMethodSupportingDFAO);
	bool ShouldRenderMobileDistanceFieldAO() const { return bEnableMobileDistanceFieldAO; }

	/** DistanceField.AO is offered once per view: by the first distance field lighting render, else by UE::Renderer::DistanceField::RespondToAOEndpointRequests once lighting is done. */
	bool IsAOEndpointOffered(int32 ViewIndex) const { return AOEndpointOffered[ViewIndex]; }
	void SetAOEndpointOffered(int32 ViewIndex) { AOEndpointOffered[ViewIndex] = true; }
	bool AreAllAOEndpointsOffered() const { return AOEndpointOffered.Find(false) == INDEX_NONE; }

	/** For extension renderers that sample the global distance field; call from Begin. Honoured when r.AOGlobalDistanceField.NecessityCheck is not 0. */
	void RequestGlobalDistanceField() { bGlobalDistanceFieldRequested = true; }
	bool IsGlobalDistanceFieldRequested() const { return bGlobalDistanceFieldRequested; }

private:
	TArray<FRDGTextureRef> DynamicBentNormalAOTextures;
	TBitArray<> AOEndpointOffered;
	bool bEnableMobileDistanceFieldAO = false;
	bool bGlobalDistanceFieldRequested = false;
};
