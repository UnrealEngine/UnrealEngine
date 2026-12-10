// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheValidation.h"

#include "UnifiedBuffer.h"
#include "Skinning/SkinningCacheAlgorithms.h"

#if !UE_BUILD_SHIPPING

#include "InstanceLODOverrideDefinitions.h"
#include "LogRenderer.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheTypes.h"
#include "SkinningCacheDefinitions.h"
#include "SkinningDefinitions.h"

void FSkinningCacheStateValidation::Validate(FRDGBuilder& GraphBuilder, const FExpectedStates& Expected, const TBitArray<>& Tracked, const TRefCountPtr<FRDGPooledBuffer>& InstanceStateBuffer)
{
	// Earlier readbacks first, each against the states uploaded with it.
	while (!PendingReadbacks.IsEmpty() && PendingReadbacks[0]->Readback.IsReady())
	{
		FPendingReadback& Pending = *PendingReadbacks[0];
		const uint32* GPUInstanceStates = static_cast<const uint32*>(Pending.Readback.Lock(Pending.NumInstanceIds * INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES));

		constexpr int32 MaxLoggedMismatches = 8;
		int32 NumMismatches = 0;

		for (const uint32 StateIndex : UE::SkinningCache::EnumerateSetBits(Pending.Tracked))
		{
			const uint32 InstanceId = Pending.InstanceIds[StateIndex];
			if (InstanceId >= Pending.NumInstanceIds)
			{
				continue;
			}

			const uint32 GPUWord = GPUInstanceStates[2 * InstanceId];
			const uint32 GPUStateIndex = GPUInstanceStates[2 * InstanceId + 1];
			const bool bMatches = (GPUWord == Pending.ExpectedWords[StateIndex]) && (GPUStateIndex == StateIndex);
			if (bMatches)
			{
				continue;
			}

			if (NumMismatches < MaxLoggedMismatches)
			{
				UE_LOGF(LogRenderer, Error, "Skinning instance state %u (instance %u): GPU 0x%08x at state %u, CPU 0x%08x (LOD in the top bits, raster entry below)",
					StateIndex, InstanceId, GPUWord, GPUStateIndex, Pending.ExpectedWords[StateIndex]);
			}
			++NumMismatches;
		}

		if (NumMismatches > MaxLoggedMismatches)
		{
			UE_LOGF(LogRenderer, Error, "Skinning instance states: %d mismatches in this readback (%d logged)", NumMismatches, MaxLoggedMismatches);
		}

		Pending.Readback.Unlock();
		PendingReadbacks.RemoveAt(0);
	}

	if (Expected.Words.IsEmpty() || !InstanceStateBuffer || PendingReadbacks.Num() >= MaxPendingReadbacks)
	{
		return;
	}

	const uint32 InstanceCapacity = uint32(InstanceStateBuffer->Desc.GetSize() / INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES);
	uint32 NumInstanceIds = 0;
	int32 NumUncoveredStates = 0;

	for (const uint32 StateIndex : UE::SkinningCache::EnumerateSetBits(Tracked))
	{
		const uint32 InstanceId = Expected.InstanceIds[StateIndex];
		if (InstanceId == FSkinningCacheInstances::NoInstanceId)
		{
			continue;
		}

		if (InstanceId >= InstanceCapacity)
		{
			++NumUncoveredStates;
			continue;
		}

		NumInstanceIds = FMath::Max(NumInstanceIds, InstanceId + 1);
	}

	if (NumUncoveredStates > 0)
	{
		UE_LOGF(LogRenderer, Error, "Skinning instance states: %d tracked states map to instance ids beyond the state buffer (%u instances)", NumUncoveredStates, InstanceCapacity);
	}

	if (NumInstanceIds == 0)
	{
		return;
	}

	TUniquePtr<FPendingReadback> Pending = MakeUnique<FPendingReadback>();
	Pending->ExpectedWords = Expected.Words;
	Pending->InstanceIds = Expected.InstanceIds;
	Pending->Tracked = Tracked;
	Pending->NumInstanceIds = NumInstanceIds;
	AddEnqueueCopyPass(GraphBuilder, &Pending->Readback, GraphBuilder.RegisterExternalBuffer(InstanceStateBuffer), NumInstanceIds * INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES);
	PendingReadbacks.Add(MoveTemp(Pending));
}

namespace UE::SkinningCache::HistoryValidation
{
	constexpr uint32 MaxVerticesPerSample = 16;
	constexpr uint32 HalfRegionBytes = MaxVerticesPerSample * SKINNING_CACHE_NUM_POSITION_BYTES;
	constexpr uint32 SampleBytes = 2 * HalfRegionBytes;

	uint32 GetNumVertices(const FSkinningCacheHistoryValidation::FSample& Sample)
	{
		return FMath::Min(MaxVerticesPerSample, Sample.NumVertices);
	}

	void LoadPositions(const uint8* HalfData, uint32 NumVertices, TArray<FVector3f>& OutPositions)
	{
		OutPositions.SetNumUninitialized(NumVertices);

		for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			FMemory::Memcpy(&OutPositions[VertexIndex], HalfData + VertexIndex * SKINNING_CACHE_NUM_POSITION_BYTES, sizeof(FVector3f));
		}
	}

	bool ArePositionsEqual(const TArray<FVector3f>& A, const TArray<FVector3f>& B)
	{
		return A.Num() == B.Num() && FMemory::Memcmp(A.GetData(), B.GetData(), A.Num() * sizeof(FVector3f)) == 0;
	}
}

void FSkinningCacheHistoryValidation::Validate(FRDGBuilder& GraphBuilder, FRDGBufferRef Storage, TConstArrayView<FSample> Samples, uint32 FrameNumber)
{
	using namespace UE::SkinningCache::HistoryValidation;

	while (!PendingReadbacks.IsEmpty() && PendingReadbacks[0]->Readback.IsReady())
	{
		FPendingReadback& Pending = *PendingReadbacks[0];
		const uint8* Data = static_cast<const uint8*>(Pending.Readback.Lock(Pending.Samples.Num() * SampleBytes));
		Check(Pending, Data);
		Pending.Readback.Unlock();
		PendingReadbacks.RemoveAt(0);
	}

	if (Samples.IsEmpty() || !Storage)
	{
		return;
	}

	if (PendingReadbacks.Num() >= MaxPendingReadbacks)
	{
		PendingReadbacks.Last()->bHasHistoryBreakAfter = true;
		return;
	}

	const int32 NumSamples = FMath::Min(Samples.Num(), MaxSamplesPerFrame);
	FRDGBufferDesc StagingDesc = FRDGBufferDesc::CreateByteAddressDesc(NumSamples * SampleBytes);
	StagingDesc.Usage |= EBufferUsageFlags::SourceCopy;
	FRDGBufferRef Staging = GraphBuilder.CreateBuffer(StagingDesc, TEXT("Skinning.HistoryValidationStaging"));

	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		const FSample& Sample = Samples[SampleIndex];
		const uint32 NumVertexBytes = GetNumVertices(Sample) * SKINNING_CACHE_NUM_POSITION_BYTES;
		const uint32 FirstVertexByte = Sample.FirstVertex * SKINNING_CACHE_NUM_POSITION_BYTES;

		for (uint32 Half = 0; Half < 2; ++Half)
		{
			AddCopyBufferPass(GraphBuilder, Staging, SampleIndex * SampleBytes + Half * HalfRegionBytes, Storage, Sample.EntryOffset + Half * Sample.NumPoseBytes + FirstVertexByte, NumVertexBytes);
		}
	}

	TUniquePtr<FPendingReadback> Pending = MakeUnique<FPendingReadback>();
	Pending->Samples = Samples.Left(NumSamples);
	Pending->Frame = FrameNumber;
	AddEnqueueCopyPass(GraphBuilder, &Pending->Readback, Staging, NumSamples * SampleBytes);
	PendingReadbacks.Add(MoveTemp(Pending));
}

void FSkinningCacheHistoryValidation::Check(const FPendingReadback& Pending, const uint8* Data)
{
	using namespace UE::SkinningCache::HistoryValidation;

	const bool bIsNewFrame = (Pending.Frame != LastCheckedFrame);
	LastCheckedFrame = Pending.Frame;

	TArray<FLastCurrentPose> CheckedPoses;
	CheckedPoses.Reserve(Pending.Samples.Num());

	TArray<FVector3f> CurrentPositions;
	TArray<FVector3f> OtherPositions;

	for (int32 SampleIndex = 0; SampleIndex < Pending.Samples.Num(); ++SampleIndex)
	{
		const FSample& Sample = Pending.Samples[SampleIndex];
		const uint32 NumVertices = GetNumVertices(Sample);
		const uint32 CurrentPoseHalf = (Sample.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF) != 0 ? 1u : 0u;
		const uint8* SampleData = Data + SampleIndex * SampleBytes;

		LoadPositions(SampleData + CurrentPoseHalf * HalfRegionBytes, NumVertices, CurrentPositions);
		LoadPositions(SampleData + (1 - CurrentPoseHalf) * HalfRegionBytes, NumVertices, OtherPositions);

		const FLastCurrentPose* Found = LastCurrentPoses.FindByPredicate([&Sample](const FLastCurrentPose& Pose)
		{
			return Pose.EntryOffset == Sample.EntryOffset;
		});

		const bool bIsFlippedAgainThisFrame = Found && !bIsNewFrame && CurrentPoseHalf != Found->CurrentPoseHalf;
		const bool bIsHistoryRestart = (Sample.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS) != 0;

		if ((Sample.SlotWriteFlags & SKINNING_CACHE_SLOT_WRITE_HOLD) != 0)
		{
			if (!ArePositionsEqual(CurrentPositions, OtherPositions))
			{
				UE_LOGF(LogRenderer, Error, "Skinning cache history: held entry at %u has motion (the previous pose differs from the current one).", Sample.EntryOffset);
			}
		}
		else if (bIsFlippedAgainThisFrame && !bIsHistoryRestart && ArePositionsEqual(CurrentPositions, Found->Positions) && !ArePositionsEqual(Found->Positions, Found->PreviousPositions))
		{
			UE_LOGF(LogRenderer, Error, "Skinning cache history: moving entry at %u (current half %u) is skinned again this frame without a new pose, which drops its motion.", Sample.EntryOffset, CurrentPoseHalf);
		}
		else if (Found && !bIsHistoryRestart)
		{
			const TArray<FVector3f>& ExpectedPreviousPositions = (bIsNewFrame || bIsFlippedAgainThisFrame) ? Found->Positions : Found->PreviousPositions;
			if (!ExpectedPreviousPositions.IsEmpty() && !ArePositionsEqual(OtherPositions, ExpectedPreviousPositions))
			{
				UE_LOGF(LogRenderer, Error, "Skinning cache history: entry at %u (current half %u) loses its previous pose (the last frame's pose, or the pose skinned earlier this frame).", Sample.EntryOffset, CurrentPoseHalf);
			}
		}

		FLastCurrentPose& Checked = CheckedPoses.AddDefaulted_GetRef();
		Checked.Positions = MoveTemp(CurrentPositions);
		Checked.PreviousPositions = MoveTemp(OtherPositions);
		Checked.EntryOffset = Sample.EntryOffset;
		Checked.CurrentPoseHalf = CurrentPoseHalf;
	}

	if (Pending.bHasHistoryBreakAfter)
	{
		LastCurrentPoses.Reset();
	}
	else
	{
		LastCurrentPoses = MoveTemp(CheckedPoses);
	}
}

bool FSkinningCache::FindEntry(int32 PrimitiveIndex, uint32 InstanceIndex, EUse Use, FEntryLocation& OutLocation) const
{
	using namespace UE::SkinningCache;

	const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);
	if (!Primitive || Primitive->NumSlots == 0)
	{
		return false;
	}

	const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive->Instances);
	if (!PrimitiveInstances.IsValidIndex(int32(InstanceIndex)))
	{
		return false;
	}

	const uint32 Slot = PrimitiveInstances[InstanceIndex].Slot;
	if (Slot >= Primitive->NumSlots)
	{
		return false;
	}

	const FSkinningCacheInstances::FInstance& Instance = PrimitiveInstances[InstanceIndex];
	const FPrimitiveLOD* LOD = nullptr;
	const FSlotEntries::FEntry* Entry = nullptr;

	if (Use == EUse::Raster)
	{
		const bool bReadsEntry = Primitive->IsRasterFromCache() && Primitive->Raster.IsRasterCacheLOD(Instance.LODIndex);
		LOD = bReadsEntry ? FindLOD(*Primitive, LODs, Instance.LODIndex) : nullptr;
		const bool bHasRasterEntry = LOD && LOD->Entries[Slot].HasPreviousPose();
		Entry = bHasRasterEntry ? &LOD->Entries[Slot] : nullptr;
	}
#if RHI_RAYTRACING
	else if (Use == EUse::RayTracing && Primitive->IsSkinnedForRayTracing() && Primitive->RayTracing.Slots.IsValidIndex(int32(Slot)))
	{
		const UE::SkinningCache::FRayTracingSlot& RayTracingSlot = Primitive->RayTracing.Slots[Slot];
		LOD = RayTracingSlot.IsRayTraceable() ? FindLOD(*Primitive, LODs, RayTracingSlot.LODIndex) : nullptr;
		Entry = LOD ? &LOD->Entries[Slot] : nullptr;
	}
#endif

	if (!Entry || !Entry->IsAllocated())
	{
		return false;
	}

	const bool bHasPreviousPose = Entry->HasPreviousPose();

	const FSkeletalMeshLODRenderData& LODData = Primitive->RenderData->LODRenderData[LOD->LODIndex];
	const uint32 PreviousPoseOffset = Entry->Block.Offset + (1u - Entry->CurrentPoseHalf) * LOD->NumPoseBytes;

	TConstArrayView<FBoneIndexType> BoneMap;
	if (Primitive->IsBoneMapGatherRequired(LOD->LODIndex))
	{
		BoneMap = LODSources.GetBoneLayout(LOD->SourceHandle).BoneMap;
	}

	OutLocation =
	{
		  .CurrentPoseOffset = Layout::GetCurrentPoseOffset(*Entry, LOD->NumPoseBytes)
		, .PreviousPoseOffset = bHasPreviousPose ? PreviousPoseOffset : ~0u
		, .NumPoseBytes = LOD->NumPoseBytes
		, .NumVertices = LODData.GetNumVertices()
		, .Slot = Slot
		, .LODIndex = LOD->LODIndex
		, .BoneMap = BoneMap
		, .bHasHighPrecisionTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis()
	};
	return true;
}

void FSkinningCache::RequestPoseReadback(const FSkeletalMeshObject* MeshObject, uint32 InstanceIndex, EUse Use, TFunction<void(FPoseReadback&&)>&& OnReadback)
{
	PoseReadbackRequests.Add(
	{
		  .OnReadback = MoveTemp(OnReadback)
		, .MeshObject = MeshObject
		, .InstanceIndex = InstanceIndex
		, .Use = Use
	});
}

void FSkinningCache::ReadBackPoses(
	FRDGBuilder& GraphBuilder,
	const TRefCountPtr<FRDGPooledBuffer>& TransformBuffer,
	TFunctionRef<FPoseReadbackSource(const FSkeletalMeshObject* MeshObject)> FindSource)
{
	if (LastPoseReadbackFrame == GFrameCounterRenderThread)
	{
		return;
	}

	LastPoseReadbackFrame = GFrameCounterRenderThread;
	CompletePoseReadbacks();

	if (PoseReadbackRequests.IsEmpty())
	{
		return;
	}

	// Readbacks locate entries the frame's plan allocates.
	UE::SkinningCache::GetPlanTask(GraphBuilder).Wait();

	FRDGBufferRef StorageBuffer = Storage->Register(GraphBuilder);
	FRDGBufferRef BoneBuffer = TransformBuffer ? GraphBuilder.RegisterExternalBuffer(TransformBuffer) : nullptr;
	const TRefCountPtr<FRDGPooledBuffer> InstanceStateBuffer = Instances.GetInstanceStateBuffer();
	FRDGBufferRef StateBuffer = InstanceStateBuffer ? GraphBuilder.RegisterExternalBuffer(InstanceStateBuffer) : nullptr;

	for (FPoseReadbackRequest& Request : PoseReadbackRequests)
	{
		const FPoseReadbackSource Source = FindSource(Request.MeshObject);
		if (Source.PrimitiveIndex == INDEX_NONE)
		{
			Request.OnReadback({ .RasterLODIndex = INDEX_NONE, .RayTracedLODIndex = INDEX_NONE });
			continue;
		}

		FEntryLocation Location;

		const int32 RasterLODIndex = Request.MeshObject->GetLOD();
#if RHI_RAYTRACING
		const int32 RayTracedLODIndex = Request.MeshObject->GetRayTracingLOD();
#else
		const int32 RayTracedLODIndex = INDEX_NONE;
#endif

		const UE::SkinningCache::FPrimitive* Primitive = FindPrimitive(Source.PrimitiveIndex);
		const bool bIsRasterCacheLOD = (RasterLODIndex >= 0) && Primitive && Primitive->Raster.IsRasterCacheLOD(RasterLODIndex);
		const bool bIsRasterCached = bIsRasterCacheLOD && Primitive->IsSkinnedForRaster() && (Primitive->Raster.CurrentMode == UE::SkinningCache::ERasterMode::Cache);

		const bool bHasEntry = StorageBuffer
			&& Primitive
			&& FindEntry(Source.PrimitiveIndex, Request.InstanceIndex, Request.Use, Location);
		if (!bHasEntry)
		{
			Request.OnReadback({ .RasterLODIndex = RasterLODIndex, .RayTracedLODIndex = RayTracedLODIndex, .bIsRasterCached = bIsRasterCached });
			continue;
		}

		const bool bHasPreviousPose = (Location.PreviousPoseOffset != ~0u);
		FPendingPoseReadback& Pending = PendingPoseReadbacks.Add_GetRef(
		{
			  .OnReadback = MoveTemp(Request.OnReadback)
			, .PoseReadback = MakeUnique<FRHIGPUBufferReadback>(TEXT("SkinningCache.PoseReadback"))
			, .Result = { .LODIndex = Location.LODIndex, .RasterLODIndex = RasterLODIndex, .RayTracedLODIndex = RayTracedLODIndex, .bIsRasterCached = bIsRasterCached }
			, .CurrentPoseOffset = Location.CurrentPoseOffset
			, .NumPoseBytes = Location.NumPoseBytes
			, .NumVertices = Location.NumVertices
			, .PrimitiveIndex = Source.PrimitiveIndex
			, .InstanceIndex = Request.InstanceIndex
			, .Use = Request.Use
			, .bHasPreviousPose = bHasPreviousPose
			, .bHasHighPrecisionTangents = Location.bHasHighPrecisionTangents
		});

		{
			const uint32 NumCopyBytes = bHasPreviousPose ? 2 * Location.NumPoseBytes : Location.NumPoseBytes;
			FRDGBufferDesc PoseCopyDesc = FRDGBufferDesc::CreateByteAddressDesc(NumCopyBytes);
			PoseCopyDesc.Usage |= EBufferUsageFlags::SourceCopy;
			FRDGBufferRef PoseCopy = GraphBuilder.CreateBuffer(PoseCopyDesc, TEXT("SkinningCache.PoseReadbackCopy"));
			const uint32 NumPoseWords = Location.NumPoseBytes / sizeof(uint32);
			MemcpyResource(GraphBuilder, PoseCopy, StorageBuffer, { .Count = NumPoseWords, .SrcOffset = Location.CurrentPoseOffset / uint32(sizeof(uint32)), .DstOffset = 0 });

			if (bHasPreviousPose)
			{
				MemcpyResource(GraphBuilder, PoseCopy, StorageBuffer, { .Count = NumPoseWords, .SrcOffset = Location.PreviousPoseOffset / uint32(sizeof(uint32)), .DstOffset = NumPoseWords });
			}

			AddEnqueueCopyPass(GraphBuilder, Pending.PoseReadback.Get(), PoseCopy, NumCopyBytes);
		}

#if !USE_COMPRESSED_BONE_TRANSFORM
		if (!Source.bIsReferencePose && !Location.BoneMap.IsEmpty())
		{
			const TConstArrayView<FMatrix44f> SkeletonTransforms = UE::SkinningCache::GetSkeletonBoneTransforms(*Request.MeshObject);
			Pending.Result.BoneTransforms.Reserve(Location.BoneMap.Num());

			for (const FBoneIndexType Bone : Location.BoneMap)
			{
				FMatrix3x4& Transform = Pending.Result.BoneTransforms.AddDefaulted_GetRef();
				if (!SkeletonTransforms.IsValidIndex(Bone))
				{
					Transform.SetIdentity();
					continue;
				}

				const FMatrix44f& SkeletonTransform = SkeletonTransforms[Bone];
				for (int32 Row = 0; Row < 3; ++Row)
				{
					for (int32 Column = 0; Column < 4; ++Column)
					{
						Transform.M[Row][Column] = SkeletonTransform.M[Column][Row];
					}
				}
			}
		}
		else if (!Source.bIsReferencePose && BoneBuffer)
		{
			const uint32 FirstBone = Source.TransformBufferOffset + 2 * Location.Slot * Source.MaxTransformCount;
			const uint32 NumBoneBytes = 2 * Source.MaxTransformCount * sizeof(FMatrix3x4);
			Pending.NumBones = Source.MaxTransformCount;
			Pending.CurrentTransformSlot = Source.CurrentTransformSlot;
			Pending.BoneReadback = MakeUnique<FRHIGPUBufferReadback>(TEXT("SkinningCache.BoneReadback"));

			FRDGBufferDesc BoneCopyDesc = FRDGBufferDesc::CreateByteAddressDesc(NumBoneBytes);
			BoneCopyDesc.Usage |= EBufferUsageFlags::SourceCopy;
			FRDGBufferRef BoneCopy = GraphBuilder.CreateBuffer(BoneCopyDesc, TEXT("SkinningCache.BoneReadbackCopy"));
			GraphBuilder.UseInternalAccessMode(BoneBuffer);
			AddCopyBufferPass(GraphBuilder, BoneCopy, 0, BoneBuffer, FirstBone * sizeof(FMatrix3x4), NumBoneBytes);
			AddEnqueueCopyPass(GraphBuilder, Pending.BoneReadback.Get(), BoneCopy, NumBoneBytes);
		}
#endif

		const UE::SkinningDynamicMeshBounds::FRange BoundsRange = GetDynamicMeshBounds(Source.PrimitiveIndex);
		if (Request.Use == EUse::Raster && BoundsRange.IsSet())
		{
			Pending.BoundsReadback = DynamicMeshBounds->ReadBack(GraphBuilder, BoundsRange.GetSlot(Location.LODIndex));
		}

		const uint32 InstanceId = Instances.FindPublishedInstanceId(Source.PrimitiveIndex, Request.InstanceIndex);
		const bool bHasInstanceState = StateBuffer && (InstanceId != FSkinningCacheInstances::NoInstanceId) && (InstanceId < StateBuffer->Desc.GetSize() / INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES);
		if (Request.Use == EUse::Raster && bHasInstanceState)
		{
			Pending.InstanceId = InstanceId;
			Pending.StateReadback = MakeUnique<FRHIGPUBufferReadback>(TEXT("SkinningCache.StateReadback"));
			AddEnqueueCopyPass(GraphBuilder, Pending.StateReadback.Get(), StateBuffer, (InstanceId + 1) * INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES);
		}
	}

	PoseReadbackRequests.Reset();
}

void FSkinningCache::CompletePoseReadbacks()
{
	for (int32 PendingIndex = PendingPoseReadbacks.Num() - 1; PendingIndex >= 0; --PendingIndex)
	{
		FPendingPoseReadback& Pending = PendingPoseReadbacks[PendingIndex];
		const bool bHasBoneReadback = Pending.BoneReadback.IsValid();
		const bool bHasStateReadback = Pending.StateReadback.IsValid();
		const bool bHasBoundsReadback = Pending.BoundsReadback.IsValid();
		const bool bIsReady = Pending.PoseReadback->IsReady()
			&& (!bHasBoneReadback || Pending.BoneReadback->IsReady())
			&& (!bHasStateReadback || Pending.StateReadback->IsReady())
			&& (!bHasBoundsReadback || Pending.BoundsReadback->IsReady());
		if (!bIsReady)
		{
			continue;
		}

		FPoseReadback& Result = Pending.Result;

		{
			const bool bHasHighPrecisionTangents = Pending.bHasHighPrecisionTangents;
			const uint32 NumReadPoseBytes = Pending.bHasPreviousPose ? 2 * Pending.NumPoseBytes : Pending.NumPoseBytes;
			const uint8* PoseBytes = static_cast<const uint8*>(Pending.PoseReadback->Lock(NumReadPoseBytes));
			const FVector3f* Positions = reinterpret_cast<const FVector3f*>(PoseBytes);

			if (Pending.bHasPreviousPose)
			{
				const FVector3f* PreviousPositions = reinterpret_cast<const FVector3f*>(PoseBytes + Pending.NumPoseBytes);
				Result.PreviousPositions.Append(PreviousPositions, Pending.NumVertices);
			}

			const uint8* Tangents = PoseBytes + UE::HLSL::GetSkinningCacheTangentsOffset(Pending.NumPoseBytes, bHasHighPrecisionTangents);
			const uint32 NumTangentBytes = UE::HLSL::GetSkinningCacheNumTangentBytes(bHasHighPrecisionTangents);

			Result.Positions.SetNumUninitialized(Pending.NumVertices);
			Result.TangentsX.SetNumUninitialized(Pending.NumVertices);
			Result.TangentsZ.SetNumUninitialized(Pending.NumVertices);

			for (uint32 VertexIndex = 0; VertexIndex < Pending.NumVertices; ++VertexIndex)
			{
				Result.Positions[VertexIndex] = Positions[VertexIndex];

				const uint8* VertexTangents = Tangents + VertexIndex * NumTangentBytes;
				if (bHasHighPrecisionTangents)
				{
					const int16* Components = reinterpret_cast<const int16*>(VertexTangents);
					Result.TangentsX[VertexIndex] = FVector4f(Components[0], Components[1], Components[2], Components[3]) / 32767.0f;
					Result.TangentsZ[VertexIndex] = FVector4f(Components[4], Components[5], Components[6], Components[7]) / 32767.0f;
				}
				else
				{
					const int8* Components = reinterpret_cast<const int8*>(VertexTangents);
					Result.TangentsX[VertexIndex] = FVector4f(Components[0], Components[1], Components[2], Components[3]) / 127.0f;
					Result.TangentsZ[VertexIndex] = FVector4f(Components[4], Components[5], Components[6], Components[7]) / 127.0f;
				}
			}

			Pending.PoseReadback->Unlock();
		}

		if (bHasBoneReadback)
		{
			const FMatrix3x4* Bones = static_cast<const FMatrix3x4*>(Pending.BoneReadback->Lock(2 * Pending.NumBones * sizeof(FMatrix3x4)));
			const uint32 PreviousTransformSlot = 1u - Pending.CurrentTransformSlot;
			Result.BoneTransforms.Append(Bones + Pending.CurrentTransformSlot * Pending.NumBones, Pending.NumBones);
			Result.PreviousBoneTransforms.Append(Bones + PreviousTransformSlot * Pending.NumBones, Pending.NumBones);
			Pending.BoneReadback->Unlock();
		}

		if (bHasBoundsReadback)
		{
			Result.DynamicMeshBounds = Pending.BoundsReadback->GetBounds();
		}

		if (Pending.Use == EUse::Raster)
		{
			int32 RasterLODIndex = INDEX_NONE;
			uint32 RasterPoseOffset = ~0u;

			if (bHasStateReadback)
			{
				const uint32* InstanceStates = static_cast<const uint32*>(Pending.StateReadback->Lock((Pending.InstanceId + 1) * INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES));
				const uint32 State = InstanceStates[2 * Pending.InstanceId];

				if (State != INSTANCE_LOD_OVERRIDE_NOT_OVERRIDDEN)
				{
					const uint32 EntryUnits = State & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
					const uint32 CurrentPoseHalf = (State & SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF) != 0 ? 1u : 0u;

					RasterLODIndex = int32(State >> INSTANCE_LOD_OVERRIDE_LOD_SHIFT);
					if (EntryUnits != SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK)
					{
						RasterPoseOffset = EntryUnits * SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES + CurrentPoseHalf * Pending.NumPoseBytes;
					}
				}

				Pending.StateReadback->Unlock();
			}

			if (RasterLODIndex != Result.LODIndex || RasterPoseOffset != Pending.CurrentPoseOffset)
			{
				UE_LOGF(LogRenderer, Error, "Skinning cache pose readback: primitive %d instance %u: the instance state reads LOD %d at byte %u; its entry is LOD %d at byte %u.",
					Pending.PrimitiveIndex, Pending.InstanceIndex, RasterLODIndex, RasterPoseOffset, Result.LODIndex, Pending.CurrentPoseOffset);
				Result = {};
			}
		}

		Result.NumMissingAdjacencies = NumMissingAdjacencies;
		Result.NumMissingRayTracingViews = NumMissingRayTracingViews;
		Result.NumRepeatedSkins = NumRepeatedSkins;
		Pending.OnReadback(MoveTemp(Result));

		const EAllowShrinking AllowShrinking = EAllowShrinking::No;
		PendingPoseReadbacks.RemoveAtSwap(PendingIndex, 1, AllowShrinking);
	}
}

#endif
