// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RayTracingInstanceBufferUtil.h"

#include "RayTracingInstanceBuffer.h"
#include "RayTracingGeometryTable.h"

#include "Lumen/Lumen.h"

#include "RayTracingDefinitions.h"
#include "GPUScene.h"

#include "RenderGraphBuilder.h"
#include "ShaderParameterUtils.h"
#include "RendererInterface.h"
#include "RenderCore.h"
#include "ShaderParameterStruct.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "ShaderCompilerCore.h"

#include "SceneRendering.h"

#include "Async/ParallelFor.h"

#include "Experimental/Containers/SherwoodHashTable.h"

#if RHI_RAYTRACING

PRAGMA_DISABLE_DEPRECATION_WARNINGS

/*
*
* Each FRayTracingGeometryInstance can translate to multiple TLAS instances (see FRayTracingGeometryInstance::NumTransforms).
*
* The FRayTracingGeometryInstance array (ie: FRayTracingScene::Instances) used to create FRayTracingSceneRHI
* can have mix of instances using GPUScene or CPU transforms.
* In order to reduce the number of dispatches to build the TLAS Instance Buffer,
* the upload buffer containing FRayTracingInstanceDescriptor is split in 2 sections, [GPUSceneInstances] [CPUInstances].
* This way GPUScene and CPU instance descriptors can be built in a single dispatch per type.
*
* If the ray tracing scene contains multiple layers, the instance buffer is divided into multiple subranges as expected by the RHI.
*
*/

static TAutoConsoleVariable<bool> CVarRayTracingInstanceBufferRLE(
	TEXT("r.RayTracing.InstanceBuffer.RLE"),
	true,
	TEXT("Whether to use RLE to build ray tracing instance buffer."),
	ECVF_RenderThreadSafe | ECVF_Scalability
);

static TAutoConsoleVariable<bool> CVarRayTracingInstanceBufferParallelFill(
	TEXT("r.RayTracing.InstanceBuffer.ParallelFill"),
	true,
	TEXT("Whether to fill the ray tracing instance upload buffer using parallel loops. 0=disabled, 1=enabled (default)"),
	ECVF_RenderThreadSafe);

// Helper structure to assign instances to FRayTracingInstanceGroup depending on whether the primitive is compatible with RLE
// TODO: Investigate better schemes to maximize RLE usage
// The current implementation fills incomplete "head" group (before generating RLE groups) and might also generate a "tail" group (neither of which can use RLE since they contain instances from different primitives)
// which means in practice only ISMs with >128 instances benefit from RLE unless they happen to end up at group boundaries.
// An alternative approach is to allow incomplete groups instead of packing so aggressively to maximize the number of groups using RLE,
// although that can lead to a lot of inactive threads depending on specific heuristics.
// Primitives could also be sorted by number of instances to reduce fragmentation, etc.
struct FGroupHelper
{
	uint32 CurrentGroupIndex = 0;
	uint32 CurrentIndexInGroup = 0;

	uint32 NumInstanceDescriptors = 0;
	uint32 OptimalNumInstanceDescriptors = 0;

	void AddInstances(uint32 NumInstances, bool bRLECompatible)
	{
		if (bRLECompatible)
		{
			uint32 NumInstancesRemaining = NumInstances;

			if (CurrentIndexInGroup != 0)
			{
				// first N instances are used to fill the current (partial) group
				const uint32 N = FMath::Min(GRayTracingInstanceGroupSize - CurrentIndexInGroup, NumInstancesRemaining);
				NumInstancesRemaining -= N;

				CurrentIndexInGroup += N;
				CurrentGroupIndex += CurrentIndexInGroup / GRayTracingInstanceGroupSize;
				CurrentIndexInGroup %= GRayTracingInstanceGroupSize;

				NumInstanceDescriptors += N;
			}

			if (NumInstancesRemaining > 0)
			{
				check(CurrentIndexInGroup == 0);

				// remaining instances go into packed groups + tail group

				CurrentIndexInGroup += NumInstancesRemaining;
				CurrentGroupIndex += CurrentIndexInGroup / GRayTracingInstanceGroupSize;
				CurrentIndexInGroup %= GRayTracingInstanceGroupSize;

				const uint32 NumPackedGroups = NumInstancesRemaining / GRayTracingInstanceGroupSize;
				NumInstanceDescriptors += NumPackedGroups;
				NumInstanceDescriptors += CurrentIndexInGroup;
			}

			OptimalNumInstanceDescriptors += FMath::DivideAndRoundUp(NumInstances, GRayTracingInstanceGroupSize);
		}
		else
		{
			NumInstanceDescriptors += NumInstances;
			OptimalNumInstanceDescriptors += NumInstances;

			CurrentIndexInGroup += NumInstances;
			CurrentGroupIndex += CurrentIndexInGroup / GRayTracingInstanceGroupSize;
			CurrentIndexInGroup %= GRayTracingInstanceGroupSize;
		}
	}
};

// Turns the visible instances of the cached section into FRayTracingPersistentInstanceGroups and removes them from Data.VisibleInstances, so the rest of the stream skips them.
// Each 64-record window gets one group for its visible single-transform records, then RLE groups for its visible multi-transform records.
// TLAS instances therefore don't follow record order, which nothing relies on (compacted output reorders them anyway).
// With OutReferencedGeometrySlots (sized to the slot range), also marks the geometry slot of every written record, and with bWriteRecordGeometryIndices
// writes the geometry index of the written instances, which is their slot. Both need CachedGeometrySlots (one per record).
static void BuildPersistentInstanceGroups(const TBitArray<>& MultiTransformMask, TConstArrayView<uint32> CachedGeometrySlotsView, bool bWriteRecordGeometryIndices,
	TBitArray<>* OutReferencedGeometrySlots, FRayTracingInstanceStreamData& Data)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BuildPersistentInstanceGroups);

	const uint32 BaseNumTLASInstances = Data.NumTLASInstances;

	const bool bVisitRecordGeometrySlots = OutReferencedGeometrySlots != nullptr || bWriteRecordGeometryIndices;
	check(!bVisitRecordGeometrySlots || CachedGeometrySlotsView.Num() == MultiTransformMask.Num());

	const int32 NumBits = FMath::Min(Data.VisibleInstances.Num(), MultiTransformMask.Num());
	const int32 NumWords = FMath::DivideAndRoundUp(NumBits, 32);

	uint32* VisibleWords = Data.VisibleInstances.GetData();
	const uint32* MultiTransformWords = MultiTransformMask.GetData();
	const uint32* CachedGeometrySlots = CachedGeometrySlotsView.GetData();
	uint32* ReferencedGeometrySlotWords = OutReferencedGeometrySlots != nullptr ? OutReferencedGeometrySlots->GetData() : nullptr;
	const uint32 NumReferencedGeometrySlots = OutReferencedGeometrySlots != nullptr ? uint32(OutReferencedGeometrySlots->Num()) : 0;
	uint32* InstanceGeometryIndices = Data.InstanceGeometryIndices.GetData();
	const FRayTracingGeometryInstance* Instances = Data.Instances.GetData();

	// Visible records are visited in record order, so the slots are read sequentially and only the small slot bit array is written at random.
	// A record's geometry index is its geometry slot.
	auto VisitRecordGeometrySlot = [bWriteRecordGeometryIndices, CachedGeometrySlots, ReferencedGeometrySlotWords, NumReferencedGeometrySlots, InstanceGeometryIndices](uint32 RecordIndex)
	{
		const uint32 Slot = CachedGeometrySlots[RecordIndex];

		if (ReferencedGeometrySlotWords != nullptr)
		{
			// Visible regular cached instances always have a geometry, so a slot. Nanite ray tracing instances, which hold none, are in their own stream.
			// The write stays guarded where checks are compiled out, since an invalid slot would land far outside the bit array.
			check(Slot < NumReferencedGeometrySlots);

			if (Slot < NumReferencedGeometrySlots)
			{
				ReferencedGeometrySlotWords[Slot / 32] |= 1u << (Slot % 32);
			}
		}

		if (bWriteRecordGeometryIndices)
		{
			check(Slot != FRayTracingGeometryTable::InvalidSlot);
			InstanceGeometryIndices[RecordIndex] = Slot;
		}
	};

	for (int32 WordIndex = 0; WordIndex < NumWords; WordIndex += 2)
	{
		const bool bHasHighWord = WordIndex + 1 < NumWords;

		uint64 VisibleBits = uint64(VisibleWords[WordIndex]);
		uint64 MultiTransformBits = uint64(MultiTransformWords[WordIndex]);

		if (bHasHighWord)
		{
			VisibleBits |= uint64(VisibleWords[WordIndex + 1]) << 32;
			MultiTransformBits |= uint64(MultiTransformWords[WordIndex + 1]) << 32;
		}

		// The last word can extend past the end of the shorter bit array.
		const int32 NumValidBits = NumBits - WordIndex * 32;
		if (NumValidBits < 64)
		{
			VisibleBits &= (uint64(1) << NumValidBits) - 1;
		}

		if (VisibleBits == 0)
		{
			continue;
		}

		VisibleWords[WordIndex] &= ~uint32(VisibleBits);
		if (bHasHighWord)
		{
			VisibleWords[WordIndex + 1] &= ~uint32(VisibleBits >> 32);
		}

		const uint32 BaseRecordIndex = uint32(WordIndex) * 32;
		MultiTransformBits &= VisibleBits;

		// The window's single-transform records share one group. The lanes of its multi-transform records find their bit clear and skip.
		const uint64 SingleTransformBits = VisibleBits & ~MultiTransformBits;

		if (SingleTransformBits != 0)
		{
			if (bVisitRecordGeometrySlots)
			{
				for (uint64 Bits = SingleTransformBits; Bits != 0; Bits &= Bits - 1)
				{
					VisitRecordGeometrySlot(BaseRecordIndex + uint32(FMath::CountTrailingZeros64(Bits)));
				}
			}

			Data.PersistentInstanceGroups.Add({ BaseRecordIndex, Data.NumTLASInstances, uint32(SingleTransformBits), uint32(SingleTransformBits >> 32) });
			Data.NumTLASInstances += uint32(FMath::CountBits64(SingleTransformBits));
		}

		// Each multi-transform record gets RLE groups of up to GRayTracingInstanceGroupSize transforms.
		for (uint64 Bits = MultiTransformBits; Bits != 0; Bits &= Bits - 1)
		{
			const uint32 RecordIndex = BaseRecordIndex + uint32(FMath::CountTrailingZeros64(Bits));
			const uint32 NumTransforms = Instances[RecordIndex].NumTransforms;

			if (bVisitRecordGeometrySlots)
			{
				VisitRecordGeometrySlot(RecordIndex);
			}

			for (uint32 FirstTransform = 0; FirstTransform < NumTransforms; FirstTransform += GRayTracingInstanceGroupSize)
			{
				const uint32 NumGroupTransforms = FMath::Min(NumTransforms - FirstTransform, GRayTracingInstanceGroupSize);
				Data.PersistentInstanceGroups.Add({ RecordIndex, Data.NumTLASInstances | RAY_TRACING_PERSISTENT_GROUP_RLE, FirstTransform, NumGroupTransforms });
				Data.NumTLASInstances += NumGroupTransforms;
			}
		}
	}

	Data.NumPersistentTLASInstances = Data.NumTLASInstances - BaseNumTLASInstances;
}

void BuildRayTracingInstanceStreamData(FRayTracingInstanceStreamInitializer Initializer, FRayTracingInstanceStreamData& Data)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BuildRayTracingInstanceStreamData);

	const bool bRLEAllowed = CVarRayTracingInstanceBufferRLE.GetValueOnRenderThread();

	const TConstArrayView<FRayTracingGeometryInstance> Instances = Initializer.Instances;

	Data.Instances = Instances;
	Data.VisibleInstances = MoveTemp(Initializer.VisibleInstances);
	Data.PreViewTranslation = Initializer.PreViewTranslation;
	Data.bUseLightingChannels = Initializer.bUseLightingChannels;
	Data.bForceOpaque = Initializer.bForceOpaque;
	Data.bDisableTriangleCull = Initializer.bDisableTriangleCull;

	const uint32 NumSceneInstances = Instances.Num();
	
	Data.NumTLASInstances = 0;
	Data.NumTransformsToUpload = 0;
	Data.InstanceGeometryIndices.SetNumUninitialized(NumSceneInstances);
	Data.BaseUploadBufferOffsets.SetNumUninitialized(NumSceneInstances);
	Data.BaseInstancePrefixSum.SetNumUninitialized(NumSceneInstances);
	Data.InstanceGroupEntryRefs.SetNumUninitialized(NumSceneInstances);

	TArray<uint32> InstanceGroups;

	Experimental::TSherwoodMap<FRHIRayTracingGeometry*, uint32> UniqueGeometries;

	// With persistent records, the geometry index of a geometry with a slot is the slot itself, so records index the acceleration structure addresses directly.
	// Geometries without a slot are indexed after the whole slot range.
	FRayTracingInstanceStreamRecords* PersistentRecords = Initializer.PersistentRecords.GetPtrOrNull();
	checkf(PersistentRecords == nullptr || (PersistentRecords->MultiTransformMask != nullptr && PersistentRecords->GeometryTable != nullptr && PersistentRecords->CachedGeometrySlots.Num() == PersistentRecords->MultiTransformMask->Num()),
		TEXT("Persistent records need a MultiTransformMask, a GeometryTable and the geometry slot of every record."));

	const FRayTracingGeometryTable* GeometryTable = PersistentRecords != nullptr ? PersistentRecords->GeometryTable : nullptr;
	const uint32 NumGeometrySlots = GeometryTable != nullptr ? GeometryTable->GetNumSlots() : 0;
	const bool bFindCachedGeometrySlots = GeometryTable != nullptr && GeometryTable->GetNumLiveSlots() > 0;

	TBitArray<> ReferencedGeometrySlots;
	TArray<FRHIRayTracingGeometry*> GeometriesWithoutSlot;

	if (PersistentRecords != nullptr)
	{
		ReferencedGeometrySlots.Init(false, NumGeometrySlots);

		BuildPersistentInstanceGroups(*PersistentRecords->MultiTransformMask, PersistentRecords->CachedGeometrySlots, PersistentRecords->bWriteRecordGeometryIndices, &ReferencedGeometrySlots, Data);

		for (TConstSetBitIterator BitIt(ReferencedGeometrySlots); BitIt; ++BitIt)
		{
			Data.ReferencedGeometries.Add(GeometryTable->GetGeometry(uint32(BitIt.GetIndex())));
		}
	}

	FGroupHelper GPUGroupHelper;
	FGroupHelper CPUGroupHelper;

	for (TConstSetBitIterator BitIt(Data.VisibleInstances); BitIt; ++BitIt)
	{
		const uint32 InstanceIndex = BitIt.GetIndex();
		const FRayTracingGeometryInstance& InstanceDesc = Instances[InstanceIndex];

		const bool bGpuSceneInstance = InstanceDesc.BaseInstanceSceneDataOffset != -1 || !InstanceDesc.InstanceSceneDataOffsets.IsEmpty();
		const bool bCpuInstance = !bGpuSceneInstance;

		checkf(!bGpuSceneInstance || InstanceDesc.BaseInstanceSceneDataOffset != -1 || InstanceDesc.NumTransforms <= uint32(InstanceDesc.InstanceSceneDataOffsets.Num()),
			TEXT("Expected at least %d ray tracing geometry instance scene data offsets, but got %d."),
			InstanceDesc.NumTransforms, InstanceDesc.InstanceSceneDataOffsets.Num());
		checkf(!bCpuInstance || InstanceDesc.NumTransforms <= uint32(InstanceDesc.Transforms.Num()),
			TEXT("Expected at least %d ray tracing geometry instance transforms, but got %d."),
			InstanceDesc.NumTransforms, InstanceDesc.Transforms.Num());

		if (!EnumHasAnyFlags(InstanceDesc.Flags, ERayTracingInstanceFlags::NaniteRayTracing))
		{
			// we expect visible instances to have a valid ray tracing geometry
			// (unless it's using Nanite Ray Tracing, in which case the ray tracing geometry is determined in NaniteRayTracingBuildInstanceBufferCS)
			checkf(InstanceDesc.GeometryRHI, TEXT("Ray tracing instance must have a valid geometry."));
		}

		uint32 GeometryIndex = UINT32_MAX;

		if (InstanceDesc.GeometryRHI != nullptr)
		{
			uint32& UniqueGeometryIndex = UniqueGeometries.FindOrAdd(InstanceDesc.GeometryRHI, UINT32_MAX);

			if (UniqueGeometryIndex == UINT32_MAX)
			{
				// An instance can share its geometry with a cached instance, and then uses its slot.
				const uint32 Slot = bFindCachedGeometrySlots ? GeometryTable->FindSlot(InstanceDesc.GeometryRHI) : FRayTracingGeometryTable::InvalidSlot;

				if (Slot != FRayTracingGeometryTable::InvalidSlot)
				{
					if (!ReferencedGeometrySlots[Slot])
					{
						ReferencedGeometrySlots[Slot] = true;
						Data.ReferencedGeometries.Add(InstanceDesc.GeometryRHI);
					}

					UniqueGeometryIndex = Slot;
				}
				else
				{
					UniqueGeometryIndex = NumGeometrySlots + GeometriesWithoutSlot.Add(InstanceDesc.GeometryRHI);
					Data.ReferencedGeometries.Add(InstanceDesc.GeometryRHI);
				}
			}

			GeometryIndex = UniqueGeometryIndex;
		}

		Data.InstanceGeometryIndices[InstanceIndex] = GeometryIndex;

		if (bGpuSceneInstance)
		{
			check(InstanceDesc.Transforms.IsEmpty());
			Data.BaseUploadBufferOffsets[InstanceIndex] = GPUGroupHelper.NumInstanceDescriptors;
		}
		else if (bCpuInstance)
		{
			Data.BaseUploadBufferOffsets[InstanceIndex] = CPUGroupHelper.NumInstanceDescriptors;
			Data.NumTransformsToUpload += InstanceDesc.NumTransforms;
		}
		else
		{
			checkNoEntry();
		}
		
		Data.BaseInstancePrefixSum[InstanceIndex] = Data.NumTLASInstances;

		Data.NumTLASInstances += InstanceDesc.NumTransforms;

		const bool bUseUniqueUserData = InstanceDesc.UserData.Num() != 0;

		if (bGpuSceneInstance)
		{
			Data.InstanceGroupEntryRefs[InstanceIndex].GroupIndex = GPUGroupHelper.CurrentGroupIndex;
			Data.InstanceGroupEntryRefs[InstanceIndex].BaseIndexInGroup = GPUGroupHelper.CurrentIndexInGroup;

			const bool bRLECompatible = bRLEAllowed && (InstanceDesc.BaseInstanceSceneDataOffset != -1) && !bUseUniqueUserData;
			GPUGroupHelper.AddInstances(InstanceDesc.NumTransforms, bRLECompatible);
		}
		else
		{
			Data.InstanceGroupEntryRefs[InstanceIndex].GroupIndex = CPUGroupHelper.CurrentGroupIndex;
			Data.InstanceGroupEntryRefs[InstanceIndex].BaseIndexInGroup = CPUGroupHelper.CurrentIndexInGroup;

			const bool bRLECompatible = bRLEAllowed && !bUseUniqueUserData;
			CPUGroupHelper.AddInstances(InstanceDesc.NumTransforms, bRLECompatible);
		}
	}

	// Fill AccelerationStructureAddressGeometries based on ReferencedGeometrySlots and GeometriesWithoutSlot
	if (GeometryTable != nullptr && !Data.ReferencedGeometries.IsEmpty())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FillAccelerationStructureAddressGeometries);

		// Every slot needs an address, but only geometries of visible instances may be dereferenced (they might not be built otherwise),
		// so slots this stream doesn't reference repeat one of its geometries.
		FRHIRayTracingGeometry* PlaceholderGeometry = Data.ReferencedGeometries[0];

		Data.AccelerationStructureAddressGeometries.SetNumUninitialized(NumGeometrySlots + GeometriesWithoutSlot.Num());

		for (uint32 Slot = 0; Slot < NumGeometrySlots; ++Slot)
		{
			Data.AccelerationStructureAddressGeometries[Slot] = ReferencedGeometrySlots[Slot] ? GeometryTable->GetGeometry(Slot) : PlaceholderGeometry;
		}

		FMemory::Memcpy(Data.AccelerationStructureAddressGeometries.GetData() + NumGeometrySlots, GeometriesWithoutSlot.GetData(), GeometriesWithoutSlot.Num() * sizeof(FRHIRayTracingGeometry*));
	}

	Data.NumGPUInstanceGroups = GPUGroupHelper.CurrentGroupIndex + (GPUGroupHelper.CurrentIndexInGroup > 0 ? 1 : 0);
	Data.NumCPUInstanceGroups = CPUGroupHelper.CurrentGroupIndex + (CPUGroupHelper.CurrentIndexInGroup > 0 ? 1 : 0);

	Data.NumGPUInstanceDescriptors = GPUGroupHelper.NumInstanceDescriptors;
	Data.NumCPUInstanceDescriptors = CPUGroupHelper.NumInstanceDescriptors;
}

void BuildRayTracingNaniteInstanceStreamData(FRayTracingInstanceStreamInitializer Initializer, const TBitArray<>& MultiTransformMask, FRayTracingInstanceStreamData& Data)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BuildRayTracingNaniteInstanceStreamData);

	check(!Initializer.PersistentRecords.IsSet());

	Data.Instances = Initializer.Instances;
	Data.VisibleInstances = MoveTemp(Initializer.VisibleInstances);
	Data.PreViewTranslation = Initializer.PreViewTranslation;
	Data.bUseLightingChannels = Initializer.bUseLightingChannels;
	Data.bForceOpaque = Initializer.bForceOpaque;
	Data.bDisableTriangleCull = Initializer.bDisableTriangleCull;
	Data.NumTLASInstances = 0;

	BuildPersistentInstanceGroups(MultiTransformMask, {}, /*bWriteRecordGeometryIndices*/ false, /*OutReferencedGeometrySlots*/ nullptr, Data);

	checkf(Data.VisibleInstances.Find(true) == INDEX_NONE, TEXT("Visible Nanite ray tracing instances outside the cached section."));
}

static uint32 GetRayTracingInstanceMaskAndFlags(const FRayTracingGeometryInstance& Instance, bool bUseLightingChannels, bool bForceOpaque, bool bDisableTriangleCull)
{
	ERayTracingInstanceFlags InstanceFlags = Instance.Flags;

	// Run AHS for instances without a default lighting channel for lighting channel filtering
	if (bUseLightingChannels && !(Instance.LightingChannelMask & GetDefaultLightingChannelMask()))
	{
		InstanceFlags &= ~ERayTracingInstanceFlags::ForceOpaque;
	}

	if (bForceOpaque)
	{
		InstanceFlags |= ERayTracingInstanceFlags::ForceOpaque;
	}

	if (bDisableTriangleCull)
	{
		InstanceFlags |= ERayTracingInstanceFlags::TriangleCullDisable;
	}

	return Instance.Mask | ((uint32)InstanceFlags << 8);
}

FRayTracingPersistentInstanceRecord MakeRayTracingPersistentInstanceRecord(const FRayTracingGeometryInstance& Instance, uint32 GeometrySlot, ERayTracingInstanceFlagModifiers FlagModifiers)
{
	// Same fields as WriteInstanceDescriptor() for transform 0, so the record must be rebuilt when FlagModifiers change.
	const uint32 InstanceMaskAndFlags = GetRayTracingInstanceMaskAndFlags(
		Instance,
		EnumHasAnyFlags(FlagModifiers, ERayTracingInstanceFlagModifiers::LightingChannels),
		EnumHasAnyFlags(FlagModifiers, ERayTracingInstanceFlagModifiers::ForceOpaque),
		EnumHasAnyFlags(FlagModifiers, ERayTracingInstanceFlagModifiers::DisableTriangleCull));

	ensureMsgf(Instance.DefaultUserData <= 0xFFFFFF, TEXT("InstanceId must fit in 24 bits."));
	ensureMsgf(uint32(Instance.InstanceContributionToHitGroupIndex) <= 0xFFFFFF, TEXT("InstanceContributionToHitGroupIndex must fit in 24 bits."));

	FRayTracingPersistentInstanceRecord Record;
	Record.GPUSceneInstanceIndex = uint32(Instance.BaseInstanceSceneDataOffset);
	Record.GeometrySlot = GeometrySlot;
	Record.InstanceIdAndMask = (Instance.DefaultUserData & 0xFFFFFF) | ((InstanceMaskAndFlags & 0xFF) << 24);
	Record.HitGroupIndexAndFlags = (uint32(Instance.InstanceContributionToHitGroupIndex) & 0xFFFFFF) | ((InstanceMaskAndFlags >> 8) << 24);

	return Record;
}

void WriteInstanceDescriptor(
	const FRayTracingGeometryInstance& SceneInstance,
	uint32 SceneInstanceIndex,
	uint32 TransformIndex,
	uint32 AccelerationStructureIndex,
	bool bGpuSceneInstance,
	bool bUseUniqueUserData,
	bool bUseLightingChannels,
	bool bForceOpaque,
	bool bDisableTriangleCull,
	uint32 BaseInstanceIndex,
	uint32 BaseTransformIndex,
	FRayTracingInstanceDescriptor& OutInstanceDescriptor)
{
	FRayTracingInstanceDescriptor InstanceDesc;

	if (bGpuSceneInstance)
	{
		if (SceneInstance.BaseInstanceSceneDataOffset != -1)
		{
			InstanceDesc.GPUSceneInstanceOrTransformIndex = SceneInstance.BaseInstanceSceneDataOffset + TransformIndex;
		}
		else
		{
			InstanceDesc.GPUSceneInstanceOrTransformIndex = SceneInstance.InstanceSceneDataOffsets[TransformIndex];
		}
	}
	else
	{
		InstanceDesc.GPUSceneInstanceOrTransformIndex = BaseTransformIndex + TransformIndex;
	}

	uint32 UserData;

	if (bUseUniqueUserData)
	{
		UserData = SceneInstance.UserData[TransformIndex];
	}
	else
	{
		UserData = SceneInstance.DefaultUserData;

		if (SceneInstance.bIncrementUserDataPerInstance)
		{
			UserData += TransformIndex;
		}
	}

	InstanceDesc.OutputDescriptorIndex = BaseInstanceIndex + TransformIndex;
	InstanceDesc.AccelerationStructureIndex = AccelerationStructureIndex;
	InstanceDesc.InstanceId = UserData;
	InstanceDesc.InstanceMaskAndFlags = GetRayTracingInstanceMaskAndFlags(SceneInstance, bUseLightingChannels, bForceOpaque, bDisableTriangleCull);
	InstanceDesc.InstanceContributionToHitGroupIndex = SceneInstance.InstanceContributionToHitGroupIndex;
	InstanceDesc.SceneInstanceIndex = SceneInstanceIndex;

	ensureMsgf(InstanceDesc.InstanceId <= 0xFFFFFF, TEXT("InstanceId must fit in 24 bits."));
	ensureMsgf(InstanceDesc.InstanceContributionToHitGroupIndex <= 0xFFFFFF, TEXT("InstanceContributionToHitGroupIndex must fit in 24 bits."));

	// copy at the end to avoid reading from OutInstanceDescriptor in the checks above
	OutInstanceDescriptor = InstanceDesc;
}


void FillRayTracingInstanceUploadBuffer(
	const FRayTracingInstanceStreamData& Data,
	TArrayView<FRayTracingInstanceGroup> OutInstanceGroupUploadData,
	TArrayView<FRayTracingInstanceDescriptor> OutInstanceUploadData,
	TArrayView<FVector4f> OutTransformData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FillRayTracingInstanceUploadBuffer);

	const bool bRLEAllowed = CVarRayTracingInstanceBufferRLE.GetValueOnRenderThread();

	TConstArrayView<FRayTracingGeometryInstance> Instances = Data.Instances;
	const TBitArray<>& VisibleInstances = Data.VisibleInstances;
	const FVector PreViewTranslation = Data.PreViewTranslation;
	const bool bUseLightingChannels = Data.bUseLightingChannels;
	const bool bForceOpaque = Data.bForceOpaque;
	const bool bDisableTriangleCull = Data.bDisableTriangleCull;

	TConstArrayView<uint32> InstanceGeometryIndices = Data.InstanceGeometryIndices;
	TConstArrayView<uint32> BaseUploadBufferOffsets = Data.BaseUploadBufferOffsets;
	TConstArrayView<uint32> BaseInstancePrefixSum = Data.BaseInstancePrefixSum;
	TConstArrayView<FRayTracingInstanceGroupEntryRef> InstanceGroupEntryRefs = Data.InstanceGroupEntryRefs;
	const uint32 NumGPUInstanceGroups = Data.NumGPUInstanceGroups;
	const uint32 NumGPUInstanceDescriptors = Data.NumGPUInstanceDescriptors;

	auto FillInstance = [
			OutInstanceGroupUploadData,
			OutInstanceUploadData,
			OutTransformData,
			NumGPUInstanceGroups,
			NumGPUInstanceDescriptors,
			Instances,
			bUseLightingChannels,
			bForceOpaque,
			bDisableTriangleCull,
			InstanceGeometryIndices,
			BaseUploadBufferOffsets,
			BaseInstancePrefixSum,
			InstanceGroupEntryRefs,
			PreViewTranslation,
			bRLEAllowed
		](int32 SceneInstanceIndex)
		{
			const FRayTracingGeometryInstance& SceneInstance = Instances[SceneInstanceIndex];

			const uint32 NumTransforms = SceneInstance.NumTransforms;

			checkf(SceneInstance.UserData.Num() == 0 || SceneInstance.UserData.Num() >= int32(NumTransforms),
				TEXT("User data array must be either be empty (Instance.DefaultUserData is used), or contain one entry per entry in Transforms array."));			

			const bool bUseUniqueUserData = SceneInstance.UserData.Num() != 0;

			const bool bGpuSceneInstance = SceneInstance.BaseInstanceSceneDataOffset != -1 || !SceneInstance.InstanceSceneDataOffsets.IsEmpty();
			const bool bCpuInstance = !bGpuSceneInstance;

			checkf(bGpuSceneInstance + bCpuInstance == 1, TEXT("Instance can only get transforms from one of GPUScene, or Transforms array."));

			const uint32 AccelerationStructureIndex = InstanceGeometryIndices[SceneInstanceIndex];
			const uint32 BaseInstanceIndex = BaseInstancePrefixSum[SceneInstanceIndex];
			const uint32 BaseTransformIndex = bCpuInstance ? BaseUploadBufferOffsets[SceneInstanceIndex] : 0;

			uint32 BaseDescriptorIndex = BaseUploadBufferOffsets[SceneInstanceIndex];
			uint32 BaseDescriptorOffset = 0;

			// Upload buffer is split into 2 sections [GPUSceneInstances][CPUInstances]
			if (!bGpuSceneInstance)
			{
				BaseDescriptorOffset += NumGPUInstanceDescriptors;
			}

			const bool bRLECompatible = bRLEAllowed && (!bGpuSceneInstance || SceneInstance.BaseInstanceSceneDataOffset != -1) && !bUseUniqueUserData;

			const FRayTracingInstanceGroupEntryRef& GroupEntryRef = InstanceGroupEntryRefs[SceneInstanceIndex];

			uint32 GroupIndex = GroupEntryRef.GroupIndex;
			uint32 BaseIndexInGroup = GroupEntryRef.BaseIndexInGroup;

			if (bCpuInstance)
			{
				GroupIndex += NumGPUInstanceGroups;
			}

			uint32 TransformIndex = 0;

			if (BaseIndexInGroup > 0)
			{
				// write N instances to fill (partial) head group
				const uint32 N = FMath::Min(GRayTracingInstanceGroupSize - BaseIndexInGroup, NumTransforms);

				for (; TransformIndex < N; ++TransformIndex)
				{
					WriteInstanceDescriptor(
						SceneInstance,
						SceneInstanceIndex,
						TransformIndex,
						AccelerationStructureIndex,
						bGpuSceneInstance,
						bUseUniqueUserData,
						bUseLightingChannels,
						bForceOpaque,
						bDisableTriangleCull,
						BaseInstanceIndex,
						BaseTransformIndex,
						OutInstanceUploadData[BaseDescriptorOffset + BaseDescriptorIndex]);

					++BaseDescriptorIndex;
				}

				++GroupIndex;
			}

			if (bRLECompatible)
			{
				const uint32 NumPackedGroups = (NumTransforms - TransformIndex) / GRayTracingInstanceGroupSize;

				// write packed groups
				for (uint32 PackedGroupIndex = 0; PackedGroupIndex < NumPackedGroups; ++PackedGroupIndex)
				{
					// write packed group
					FRayTracingInstanceGroup Group;
					Group.BaseInstanceIndex = BaseDescriptorIndex;
					Group.bIncrementUserDataPerInstance = SceneInstance.bIncrementUserDataPerInstance ? 1 : 0;
					Group.bReuseInstance = 1;

					OutInstanceGroupUploadData[GroupIndex] = Group;

					++GroupIndex;

					// and corresponding instance
					WriteInstanceDescriptor(
						SceneInstance,
						SceneInstanceIndex,
						TransformIndex,
						AccelerationStructureIndex,
						bGpuSceneInstance,
						bUseUniqueUserData,
						bUseLightingChannels,
						bForceOpaque,
						bDisableTriangleCull,
						BaseInstanceIndex,
						BaseTransformIndex,
						OutInstanceUploadData[BaseDescriptorOffset + BaseDescriptorIndex]);

					++BaseDescriptorIndex;

					TransformIndex += GRayTracingInstanceGroupSize;
				}
			}

			if (TransformIndex < NumTransforms)
			{
				// write tail groups (not packed)

				const uint32 NumTailGroups = FMath::DivideAndRoundUp(NumTransforms - TransformIndex, GRayTracingInstanceGroupSize);

				for (uint32 TailGroupIndex = 0; TailGroupIndex < NumTailGroups; ++TailGroupIndex)
				{
					FRayTracingInstanceGroup Group;
					Group.BaseInstanceIndex = BaseDescriptorIndex + TailGroupIndex * GRayTracingInstanceGroupSize;
					Group.bIncrementUserDataPerInstance = 0;
					Group.bReuseInstance = 0;

					OutInstanceGroupUploadData[GroupIndex] = Group;

					++GroupIndex;
				}

				// and instances
				for (; TransformIndex < NumTransforms; ++TransformIndex)
				{
					WriteInstanceDescriptor(
						SceneInstance,
						SceneInstanceIndex,
						TransformIndex,
						AccelerationStructureIndex,
						bGpuSceneInstance,
						bUseUniqueUserData,
						bUseLightingChannels,
						bForceOpaque,
						bDisableTriangleCull,
						BaseInstanceIndex,
						BaseTransformIndex,
						OutInstanceUploadData[BaseDescriptorOffset + BaseDescriptorIndex]);

					++BaseDescriptorIndex;
				}
			}

			if (bCpuInstance)
			{
				for (uint32 TransformIndex2 = 0; TransformIndex2 < NumTransforms; ++TransformIndex2)
				{
					const uint32 TransformDataOffset = (BaseTransformIndex + TransformIndex2) * 3;
					FMatrix LocalToTranslatedWorld = SceneInstance.Transforms[TransformIndex2].ConcatTranslation(PreViewTranslation);
					const FMatrix44f LocalToTranslatedWorldF = FMatrix44f(LocalToTranslatedWorld.GetTransposed());
					OutTransformData[TransformDataOffset + 0] = *(FVector4f*)&LocalToTranslatedWorldF.M[0];
					OutTransformData[TransformDataOffset + 1] = *(FVector4f*)&LocalToTranslatedWorldF.M[1];
					OutTransformData[TransformDataOffset + 2] = *(FVector4f*)&LocalToTranslatedWorldF.M[2];
				}
			}
		};

	// Split by words of the visibility mask, so a word without visible instances costs a single test.
	const uint32* VisibleWords = VisibleInstances.GetData();
	const int32 NumSceneInstances = VisibleInstances.Num();
	const int32 NumVisibleWords = FMath::DivideAndRoundUp(NumSceneInstances, 32);
	const int32 MinBatchSize = 4;
	ParallelFor(
		TEXT("FillRayTracingInstanceUploadBuffer_Parallel"),
		NumVisibleWords,
		MinBatchSize,
		[&FillInstance, VisibleWords, NumSceneInstances](int32 WordIndex)
		{
			uint32 Word = VisibleWords[WordIndex];

			const int32 NumValidBits = NumSceneInstances - WordIndex * 32;
			if (NumValidBits < 32)
			{
				Word &= (1u << NumValidBits) - 1;
			}

			for (; Word != 0; Word &= Word - 1)
			{
				FillInstance(WordIndex * 32 + int32(FMath::CountTrailingZeros(Word)));
			}
		}, CVarRayTracingInstanceBufferParallelFill.GetValueOnRenderThread() ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
}

struct FRayTracingBuildInstanceBufferCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRayTracingBuildInstanceBufferCS);
	SHADER_USE_PARAMETER_STRUCT(FRayTracingBuildInstanceBufferCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneResourceParametersRHI, GPUSceneParameters)

		SHADER_PARAMETER_UAV(RWStructuredBuffer, RWPlatformInstanceDescriptors)
		SHADER_PARAMETER_UAV(RWStructuredBuffer, RWHitGroupContributions)
		SHADER_PARAMETER_UAV(RWStructuredBuffer, RWInstanceExtraData)

		SHADER_PARAMETER_SRV(StructuredBuffer, InstanceGroupDescriptors)
		SHADER_PARAMETER_SRV(StructuredBuffer, InstanceDescriptors)
		SHADER_PARAMETER_SRV(ByteAddressBuffer, AccelerationStructureAddresses)
		SHADER_PARAMETER_SRV(StructuredBuffer, InstanceTransforms)

		SHADER_PARAMETER(uint32, MaxNumInstances)
		SHADER_PARAMETER(uint32, NumGroups)
		SHADER_PARAMETER(uint32, NumInstanceDescriptors)
		SHADER_PARAMETER(uint32, BaseGroupDescriptorIndex)
		SHADER_PARAMETER(uint32, BaseInstanceDescriptorIndex)
		SHADER_PARAMETER(uint32, BaseOutputInstanceIndex)

		SHADER_PARAMETER(FVector3f, PreViewTranslationHigh)
		SHADER_PARAMETER(FVector3f, PreViewTranslationLow)

		// Instance culling params
		SHADER_PARAMETER(float, CullingRadius)
		SHADER_PARAMETER(float, FarFieldCullingRadius)
		SHADER_PARAMETER(float, AngleThresholdRatioSq)
		SHADER_PARAMETER(FVector3f, ViewOrigin)
		SHADER_PARAMETER(uint32, CullingMode)
		SHADER_PARAMETER(uint32, CullUsingGroups)
		SHADER_PARAMETER(int32, bUseDistanceToBox)

		SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, RWOutputStats)
		SHADER_PARAMETER(uint32, OutputStatsOffset)
	END_SHADER_PARAMETER_STRUCT()

	class FSupportInstanceGroupsDim : SHADER_PERMUTATION_BOOL("SUPPORT_INSTANCE_GROUPS");
	class FUseGPUSceneDim : SHADER_PERMUTATION_BOOL("USE_GPUSCENE");
	class FGpuCullingDim : SHADER_PERMUTATION_BOOL("GPU_CULLING");
	class FOutputStatsDim : SHADER_PERMUTATION_BOOL("OUTPUT_STATS");
	class FCompactOutputDim : SHADER_PERMUTATION_BOOL("COMPACT_OUTPUT");
	class FUseWaveOpsDim : SHADER_PERMUTATION_BOOL("USE_WAVE_OPS");
	class FOutputInstanceExtraDataDim : SHADER_PERMUTATION_BOOL("OUTPUT_INSTANCE_EXTRA_DATA");
	class FOutputSeparateHitContributionBufferDim : SHADER_PERMUTATION_BOOL("OUTPUT_SEPARATE_HIT_CONTRIBUTION_BUFFER");
	using FPermutationDomain = TShaderPermutationDomain<FSupportInstanceGroupsDim, FUseGPUSceneDim, FGpuCullingDim, FOutputStatsDim, FCompactOutputDim, FOutputInstanceExtraDataDim, FOutputSeparateHitContributionBufferDim, FUseWaveOpsDim>;
		
	static constexpr uint32 ThreadGroupSize = GRayTracingInstanceGroupSize;

	static inline void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);

		// Force DXC to avoid shader reflection issues.
		OutEnvironment.CompilerFlags.Add(CFLAG_ForceDXC);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FUseWaveOpsDim>() && !RHISupportsWaveOperations(Parameters.Platform))
		{
			return false;
		}

		// TODO: The build pass is now schedulable through FRDGBuilder, but this shader is still dispatched with raw
		// RHI parameters (see ::BuildRayTracingInstanceBuffer). Once the parameter struct is fully RDG-based we could
		// replace this permutation with a dynamic branch and simply bind a dummy RDG buffer when none is provided.
		if (PermutationVector.Get<FOutputSeparateHitContributionBufferDim>() != IsMetalPlatform(Parameters.Platform))
		{
			return false;
		}
		
		if (PermutationVector.Get<FGpuCullingDim>() && !PermutationVector.Get<FUseGPUSceneDim>())
		{
			// GPU culling requires GPUScene
			return false;
		}

		return IsRayTracingEnabledForProject(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FUseWaveOpsDim>() != GRHIGlobals.SupportsWaveOperations)
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		if (PermutationVector.Get<FOutputSeparateHitContributionBufferDim>() != GRHIGlobals.RayTracing.RequiresSeparateHitGroupContributionsBuffer)
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		return FGlobalShader::ShouldPrecachePermutation(Parameters);
	}
};

IMPLEMENT_GLOBAL_SHADER(FRayTracingBuildInstanceBufferCS, "/Engine/Private/RayTracing/RayTracingInstanceBufferUtil.usf", "RayTracingBuildInstanceBufferCS", SF_Compute);

// Writes the TLAS instances of visible persistent records, one thread group per FRayTracingPersistentInstanceGroup.
struct FRayTracingBuildPersistentInstanceBufferCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRayTracingBuildPersistentInstanceBufferCS);
	SHADER_USE_PARAMETER_STRUCT(FRayTracingBuildPersistentInstanceBufferCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneResourceParametersRHI, GPUSceneParameters)

		SHADER_PARAMETER_UAV(RWStructuredBuffer, RWPlatformInstanceDescriptors)
		SHADER_PARAMETER_UAV(RWStructuredBuffer, RWHitGroupContributions)
		SHADER_PARAMETER_UAV(RWStructuredBuffer, RWInstanceExtraData)

		SHADER_PARAMETER_SRV(StructuredBuffer, PersistentRecords)
		SHADER_PARAMETER_SRV(StructuredBuffer, PersistentGroups)
		SHADER_PARAMETER_SRV(ByteAddressBuffer, AccelerationStructureAddresses)

		SHADER_PARAMETER(uint32, MaxNumInstances)
		SHADER_PARAMETER(uint32, NumGroups)
		SHADER_PARAMETER(uint32, BaseOutputInstanceIndex)

		SHADER_PARAMETER(FVector3f, PreViewTranslationHigh)
		SHADER_PARAMETER(FVector3f, PreViewTranslationLow)

		SHADER_PARAMETER(float, CullingRadius)
		SHADER_PARAMETER(float, FarFieldCullingRadius)
		SHADER_PARAMETER(float, AngleThresholdRatioSq)
		SHADER_PARAMETER(FVector3f, ViewOrigin)
		SHADER_PARAMETER(uint32, CullingMode)
		SHADER_PARAMETER(uint32, CullUsingGroups)
		SHADER_PARAMETER(int32, bUseDistanceToBox)

		SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, RWOutputStats)
		SHADER_PARAMETER(uint32, OutputStatsOffset)
	END_SHADER_PARAMETER_STRUCT()

	using FGpuCullingDim = FRayTracingBuildInstanceBufferCS::FGpuCullingDim;
	using FOutputStatsDim = FRayTracingBuildInstanceBufferCS::FOutputStatsDim;
	using FCompactOutputDim = FRayTracingBuildInstanceBufferCS::FCompactOutputDim;
	using FUseWaveOpsDim = FRayTracingBuildInstanceBufferCS::FUseWaveOpsDim;
	using FOutputInstanceExtraDataDim = FRayTracingBuildInstanceBufferCS::FOutputInstanceExtraDataDim;
	using FOutputSeparateHitContributionBufferDim = FRayTracingBuildInstanceBufferCS::FOutputSeparateHitContributionBufferDim;
	using FPermutationDomain = TShaderPermutationDomain<FGpuCullingDim, FOutputStatsDim, FCompactOutputDim, FOutputInstanceExtraDataDim, FOutputSeparateHitContributionBufferDim, FUseWaveOpsDim>;

	static constexpr uint32 ThreadGroupSize = GRayTracingInstanceGroupSize;

	static inline void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("USE_GPUSCENE"), 1);
		OutEnvironment.SetDefine(TEXT("PERSISTENT_RECORDS"), 1);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);

		// Force DXC to avoid shader reflection issues.
		OutEnvironment.CompilerFlags.Add(CFLAG_ForceDXC);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FUseWaveOpsDim>() && !RHISupportsWaveOperations(Parameters.Platform))
		{
			return false;
		}

		if (PermutationVector.Get<FOutputSeparateHitContributionBufferDim>() != IsMetalPlatform(Parameters.Platform))
		{
			return false;
		}

		return IsRayTracingEnabledForProject(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FUseWaveOpsDim>() != GRHIGlobals.SupportsWaveOperations)
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		if (PermutationVector.Get<FOutputSeparateHitContributionBufferDim>() != GRHIGlobals.RayTracing.RequiresSeparateHitGroupContributionsBuffer)
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		return FGlobalShader::ShouldPrecachePermutation(Parameters);
	}
};

IMPLEMENT_GLOBAL_SHADER(FRayTracingBuildPersistentInstanceBufferCS, "/Engine/Private/RayTracing/RayTracingInstanceBufferUtil.usf", "RayTracingBuildPersistentInstanceBufferCS", SF_Compute);

void BuildRayTracingInstanceBuffer(
	FRHICommandList& RHICmdList,
	const FGPUSceneResourceParametersRHI* GPUSceneParameters,
	const FDFVector3& PreViewTranslation,
	uint32 MaxNumInstances,
	uint32 NumGroups,
	uint32 NumInstanceDescriptors,
	FRHIUnorderedAccessView* InstancesUAV,
	FRHIUnorderedAccessView* HitGroupContributionsUAV,
	FRHIShaderResourceView* InstanceGroupUploadSRV,
	uint32 InstanceGroupUploadOffset,
	FRHIShaderResourceView* InstanceUploadSRV,
	uint32 InstanceUploadOffset,
	FRHIShaderResourceView* AccelerationStructureAddressesSRV,
	FRHIShaderResourceView* InstanceTransformSRV,
	const FRayTracingCullingParameters* CullingParameters,
	uint32 BaseOutputInstanceIndex,
	bool bCompactOutput,
	FRHIUnorderedAccessView* OutputStatsUAV,
	uint32 OutputStatsOffset,
	FRHIUnorderedAccessView* InstanceExtraDataUAV)
{
	FRayTracingBuildInstanceBufferCS::FParameters PassParams;
	PassParams.RWPlatformInstanceDescriptors = InstancesUAV;
	PassParams.RWHitGroupContributions = HitGroupContributionsUAV;
	PassParams.InstanceGroupDescriptors = InstanceGroupUploadSRV;
	PassParams.InstanceDescriptors = InstanceUploadSRV;
	PassParams.AccelerationStructureAddresses = AccelerationStructureAddressesSRV;
	PassParams.InstanceTransforms = InstanceTransformSRV;
	PassParams.MaxNumInstances = MaxNumInstances;
	PassParams.NumGroups = NumGroups;
	PassParams.NumInstanceDescriptors = NumInstanceDescriptors;
	PassParams.BaseGroupDescriptorIndex = InstanceGroupUploadOffset;
	PassParams.BaseInstanceDescriptorIndex = InstanceUploadOffset;
	PassParams.BaseOutputInstanceIndex = BaseOutputInstanceIndex;
	PassParams.PreViewTranslationHigh = PreViewTranslation.High;
	PassParams.PreViewTranslationLow = PreViewTranslation.Low;

	if (GPUSceneParameters)
	{
		PassParams.GPUSceneParameters = *GPUSceneParameters;
	}

	if (CullingParameters)
	{
		PassParams.CullingRadius = CullingParameters->CullingRadius;
		PassParams.FarFieldCullingRadius = CullingParameters->FarFieldCullingRadius;
		PassParams.AngleThresholdRatioSq = CullingParameters->AngleThresholdRatioSq;
		PassParams.ViewOrigin = CullingParameters->TranslatedViewOrigin;
		PassParams.CullingMode = uint32(CullingParameters->CullingMode);
		PassParams.CullUsingGroups = uint32(CullingParameters->bCullUsingGroupIds);
		PassParams.bUseDistanceToBox = CullingParameters->bUseDistanceToBox ? 1 : 0;
	}

	PassParams.RWOutputStats = OutputStatsUAV;
	PassParams.OutputStatsOffset = OutputStatsOffset;

	PassParams.RWInstanceExtraData = InstanceExtraDataUAV;

	const bool bUseGPUScene = InstanceTransformSRV == nullptr;

	FRayTracingBuildInstanceBufferCS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FSupportInstanceGroupsDim>(InstanceGroupUploadSRV != nullptr);
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FUseGPUSceneDim>(bUseGPUScene);
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FOutputInstanceExtraDataDim>(InstanceExtraDataUAV != nullptr);
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FOutputStatsDim>(OutputStatsUAV != nullptr);
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FCompactOutputDim>(bCompactOutput);
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FUseWaveOpsDim>(GRHIGlobals.SupportsWaveOperations);
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FGpuCullingDim>(CullingParameters != nullptr);
	PermutationVector.Set<FRayTracingBuildInstanceBufferCS::FOutputSeparateHitContributionBufferDim>(GRHIGlobals.RayTracing.RequiresSeparateHitGroupContributionsBuffer);

	auto ComputeShader = GetGlobalShaderMap(GMaxRHIShaderPlatform)->GetShader<FRayTracingBuildInstanceBufferCS>(PermutationVector);

	const FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(PassParams.NumGroups);

	//ClearUnusedGraphResources(ComputeShader, &PassParams);

	SetComputePipelineState(RHICmdList, ComputeShader.GetComputeShader());

	SetShaderParameters(RHICmdList, ComputeShader, ComputeShader.GetComputeShader(), PassParams);

	DispatchComputeShader(RHICmdList, ComputeShader.GetShader(), GroupCount.X, GroupCount.Y, GroupCount.Z);

	UnsetShaderUAVs(RHICmdList, ComputeShader, ComputeShader.GetComputeShader());
}

void BuildRayTracingInstanceBuffer(
	FRHICommandList& RHICmdList,
	const FGPUSceneResourceParametersRHI* GPUSceneParameters,
	const FDFVector3& PreViewTranslation,
	FRHIUnorderedAccessView* InstancesUAV,
	FRHIUnorderedAccessView* HitGroupContributionsUAV,
	FRHIShaderResourceView* InstanceGroupUploadSRV,
	FRHIShaderResourceView* InstanceUploadSRV,
	FRHIShaderResourceView* AccelerationStructureAddressesSRV,
	FRHIShaderResourceView* CPUInstanceTransformSRV,
	uint32 MaxNumInstances,
	uint32 NumGPUGroups,
	uint32 NumCPUGroups,
	uint32 NumGPUInstanceDescriptors,
	uint32 NumCPUInstanceDescriptors,
	const FRayTracingCullingParameters* CullingParameters,
	uint32 BaseOutputInstanceIndex,
	bool bCompactOutput,
	FRHIUnorderedAccessView* OutputStatsUAV,
	uint32 OutputStatsOffset,
	FRHIUnorderedAccessView* InstanceExtraDataUAV)
{
	if (NumGPUInstanceDescriptors > 0)
	{
		BuildRayTracingInstanceBuffer(
			RHICmdList,
			GPUSceneParameters,
			PreViewTranslation,
			MaxNumInstances,
			NumGPUGroups,
			NumGPUInstanceDescriptors,
			InstancesUAV,
			HitGroupContributionsUAV,
			InstanceGroupUploadSRV,
			0,
			InstanceUploadSRV,
			0,
			AccelerationStructureAddressesSRV,
			nullptr,
			CullingParameters,
			BaseOutputInstanceIndex,
			bCompactOutput,
			OutputStatsUAV,
			OutputStatsOffset,
			InstanceExtraDataUAV);
	}

	if (NumCPUInstanceDescriptors > 0)
	{
		BuildRayTracingInstanceBuffer(
			RHICmdList,
			GPUSceneParameters,
			PreViewTranslation,
			MaxNumInstances,
			NumCPUGroups,
			NumCPUInstanceDescriptors,
			InstancesUAV,
			HitGroupContributionsUAV,
			InstanceGroupUploadSRV,
			NumGPUGroups, // CPU instance group descriptors are stored after GPU Scene instance groups
			InstanceUploadSRV,
			NumGPUInstanceDescriptors, // CPU input instance descriptors are stored after GPU Scene instances
			AccelerationStructureAddressesSRV,
			CPUInstanceTransformSRV,
			nullptr,
			BaseOutputInstanceIndex,
			bCompactOutput,
			OutputStatsUAV,
			OutputStatsOffset,
			InstanceExtraDataUAV);
	}
}

void FRayTracingInstanceStream::Init(FRayTracingInstanceStreamInitializer Initializer)
{
	BuildRayTracingInstanceStreamData(MoveTemp(Initializer), Data);
}

BEGIN_SHADER_PARAMETER_STRUCT(FBuildRayTracingInstanceBufferPassParams, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, InstanceBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, HitGroupContributionsBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, InstanceExtraDataBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, OutputStats)
	SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneResourceParameters, GPUSceneParameters)
END_SHADER_PARAMETER_STRUCT()

void FRayTracingInstanceStream::FillUploadBuffer(FRDGBuilder& GraphBuilder)
{
	// Nothing to upload when every visible instance is written from a persistent record (BuildRayTracingInstanceBuffer then dispatches nothing).
	if (Data.NumGPUInstanceDescriptors + Data.NumCPUInstanceDescriptors == 0)
	{
		return;
	}

	// Fill the upload buffers on a separate thread since results are only needed on the RHI thread.
	GraphBuilder.AddCommandListSetupTask([this](FRHICommandList& RHICmdList)
		{
			FTaskTagScope TaskTagScope(ETaskTag::EParallelRenderingThread);

			// Round up buffer sizes to some multiple to avoid pathological growth reallocations.
			static constexpr uint32 AllocationGranularity = 8 * 1024;

			const uint32 NumInstanceGroups = Data.NumGPUInstanceGroups + Data.NumCPUInstanceGroups;
			const uint32 NumInstanceGroupsAligned = FMath::DivideAndRoundUp(FMath::Max(NumInstanceGroups, 1U), AllocationGranularity) * AllocationGranularity;

			const uint32 NumInstanceDescriptors = Data.NumGPUInstanceDescriptors + Data.NumCPUInstanceDescriptors;
			const uint32 NumInstanceDescriptorsAligned = FMath::DivideAndRoundUp(FMath::Max(NumInstanceDescriptors, 1U), AllocationGranularity) * AllocationGranularity;

			const uint32 NumTransformsAligned = FMath::DivideAndRoundUp(FMath::Max(Data.NumTransformsToUpload, 1U), AllocationGranularity) * AllocationGranularity;

			{
				// Create/resize instance group upload buffer (if necessary)
				const uint32 UploadBufferSize = NumInstanceGroupsAligned * sizeof(FRayTracingInstanceGroup);

				if (!InstanceGroupUploadBuffer.IsValid()
					|| UploadBufferSize > InstanceGroupUploadBuffer->GetSize()
					|| UploadBufferSize < InstanceGroupUploadBuffer->GetSize() / 2)
				{
					const FRHIBufferCreateDesc CreateDesc =
						FRHIBufferCreateDesc::CreateStructured(TEXT("FRayTracingScene::InstanceGroupUploadBuffer"), UploadBufferSize, sizeof(FRayTracingInstanceGroup))
						.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Volatile)
						.DetermineInitialState();

					InstanceGroupUploadBuffer = RHICmdList.CreateBuffer(CreateDesc);
					InstanceGroupUploadSRV = RHICmdList.CreateShaderResourceView(InstanceGroupUploadBuffer, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(InstanceGroupUploadBuffer));
				}
			}

			{
				// Create/resize instance upload buffer (if necessary)
				const uint32 UploadBufferSize = NumInstanceDescriptorsAligned * sizeof(FRayTracingInstanceDescriptor);

				if (!InstanceUploadBuffer.IsValid()
					|| UploadBufferSize > InstanceUploadBuffer->GetSize()
					|| UploadBufferSize < InstanceUploadBuffer->GetSize() / 2)
				{
					const FRHIBufferCreateDesc CreateDesc =
						FRHIBufferCreateDesc::CreateStructured(TEXT("FRayTracingScene::InstanceUploadBuffer"), UploadBufferSize, sizeof(FRayTracingInstanceDescriptor))
						.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Volatile)
						.DetermineInitialState();

					InstanceUploadBuffer = RHICmdList.CreateBuffer(CreateDesc);
					InstanceUploadSRV = RHICmdList.CreateShaderResourceView(InstanceUploadBuffer, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(InstanceUploadBuffer));
				}
			}

			{
				const uint32 UploadBufferSize = NumTransformsAligned * sizeof(FVector4f) * 3;

				// Create/resize transform upload buffer (if necessary)
				if (!TransformUploadBuffer.IsValid()
					|| UploadBufferSize > TransformUploadBuffer->GetSize()
					|| UploadBufferSize < TransformUploadBuffer->GetSize() / 2)
				{
					const FRHIBufferCreateDesc CreateDesc =
						FRHIBufferCreateDesc::CreateStructured(TEXT("FRayTracingScene::TransformUploadBuffer"), UploadBufferSize, sizeof(FVector4f))
						.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Volatile)
						.DetermineInitialState();

					TransformUploadBuffer = RHICmdList.CreateBuffer(CreateDesc);
					TransformUploadSRV = RHICmdList.CreateShaderResourceView(TransformUploadBuffer, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(TransformUploadBuffer));
				}
			}

			const uint32 InstanceGroupUploadBytes = NumInstanceGroups * sizeof(FRayTracingInstanceGroup);
			const uint32 InstanceUploadBytes = NumInstanceDescriptors * sizeof(FRayTracingInstanceDescriptor);
			const uint32 TransformUploadBytes = Data.NumTransformsToUpload * 3 * sizeof(FVector4f);

			FRayTracingInstanceGroup* InstanceGroupUploadData = (FRayTracingInstanceGroup*)RHICmdList.LockBuffer(InstanceGroupUploadBuffer, 0, InstanceGroupUploadBytes, RLM_WriteOnly);
			FRayTracingInstanceDescriptor* InstanceUploadData = (FRayTracingInstanceDescriptor*)RHICmdList.LockBuffer(InstanceUploadBuffer, 0, InstanceUploadBytes, RLM_WriteOnly);
			FVector4f* TransformUploadData = (Data.NumTransformsToUpload > 0) ? (FVector4f*)RHICmdList.LockBuffer(TransformUploadBuffer, 0, TransformUploadBytes, RLM_WriteOnly) : nullptr;

			::FillRayTracingInstanceUploadBuffer(
				Data,
				MakeArrayView(InstanceGroupUploadData, NumInstanceGroups),
				MakeArrayView(InstanceUploadData, NumInstanceDescriptors),
				MakeArrayView(TransformUploadData, Data.NumTransformsToUpload * 3));

			RHICmdList.UnlockBuffer(InstanceGroupUploadBuffer);
			RHICmdList.UnlockBuffer(InstanceUploadBuffer);

			if (Data.NumTransformsToUpload > 0)
			{
				RHICmdList.UnlockBuffer(TransformUploadBuffer);
			}
		});
}

void FRayTracingInstanceStream::FillAccelerationStructureAddressesBuffer(FRDGBuilder& GraphBuilder)
{
	GraphBuilder.AddCommandListSetupTask([this](FRHICommandList& RHICmdList)
		{
			FTaskTagScope TaskTagScope(ETaskTag::EParallelRenderingThread);

			TRACE_CPUPROFILER_EVENT_SCOPE(FillAccelerationStructureAddressesBuffer);

			const TConstArrayView<FRHIRayTracingGeometry*> AddressGeometries = Data.GetAccelerationStructureAddressGeometries();

			{
				// Round to PoT to avoid resizing too often
				const uint32 NumGeometriesAligned = FMath::RoundUpToPowerOfTwo(AddressGeometries.Num());
				const uint32 AccelerationStructureAddressesBufferSize = NumGeometriesAligned * sizeof(uint64);

				if (AccelerationStructureAddressesBuffer.NumBytes < AccelerationStructureAddressesBufferSize)
				{
					// Need to pass "BUF_MultiGPUAllocate", as virtual addresses are different per GPU
					AccelerationStructureAddressesBuffer.Initialize(RHICmdList, TEXT("FRayTracingScene::AccelerationStructureAddressesBuffer"), AccelerationStructureAddressesBufferSize, BUF_Volatile | BUF_MultiGPUAllocate);
				}
			}

			TConstArrayView<FRHIResource*> ReferencedResources = MakeConstArrayView(reinterpret_cast<FRHIResource* const*>(AddressGeometries.GetData()), AddressGeometries.Num());

			RHICmdList.WriteResourceGPUAddresses(ReferencedResources, AccelerationStructureAddressesBuffer.Buffer);
		});
}

BEGIN_SHADER_PARAMETER_STRUCT(FBuildRayTracingPersistentInstanceBufferPassParams, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, InstanceBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, HitGroupContributionsBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, InstanceExtraDataBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, OutputStats)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, PersistentRecords)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, PersistentGroups)
	SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneResourceParameters, GPUSceneParameters)
END_SHADER_PARAMETER_STRUCT()

void FRayTracingInstanceStream::BuildPersistentInstances(FRDGBuilder& GraphBuilder, const FRayTracingInstanceStreamBuildParams& Params)
{
	checkf(Params.GPUScene != nullptr && Params.PersistentRecordsBuffer != nullptr, TEXT("Persistent instance records require GPUScene and a records buffer."));

	FBuildRayTracingPersistentInstanceBufferPassParams* PassParams = GraphBuilder.AllocParameters<FBuildRayTracingPersistentInstanceBufferPassParams>();
	PassParams->InstanceBuffer = Params.InstancesUAV;
	PassParams->HitGroupContributionsBuffer = Params.HitGroupContributionsUAV;
	PassParams->InstanceExtraDataBuffer = Params.InstanceExtraDataUAV;
	PassParams->OutputStats = Params.OutputStatsUAV;
	PassParams->PersistentRecords = GraphBuilder.CreateSRV(Params.PersistentRecordsBuffer);
	// The stream outlives graph execution, so its arrays can be uploaded without a copy.
	PassParams->PersistentGroups = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("FRayTracingScene::PersistentInstanceGroups"), Data.PersistentInstanceGroups, ERDGInitialDataFlags::NoCopy));
	PassParams->GPUSceneParameters = Params.GPUScene->GetShaderParameters(GraphBuilder);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("RayTracingBuildPersistentInstanceBuffer"),
		PassParams,
		Params.ComputePassFlags,
		[this, PassParams, MaxNumInstances = Params.MaxNumInstances, CullingParameters = Params.CullingParameters,
		BaseOutputInstanceIndex = Params.BaseOutputInstanceIndex, bCompactOutput = Params.bCompactOutput,
		OutputStatsOffset = Params.OutputStatsOffset](FRHICommandList& RHICmdList)
		{
			FRayTracingBuildPersistentInstanceBufferCS::FParameters ShaderParams;
			ShaderParams.GPUSceneParameters.CommonParameters = PassParams->GPUSceneParameters.CommonParameters;
			ShaderParams.GPUSceneParameters.GPUSceneInstanceSceneData = PassParams->GPUSceneParameters.GPUSceneInstanceSceneData->GetRHI();
			ShaderParams.GPUSceneParameters.GPUSceneInstancePayloadData = PassParams->GPUSceneParameters.GPUSceneInstancePayloadData->GetRHI();
			ShaderParams.GPUSceneParameters.GPUScenePrimitiveSceneData = PassParams->GPUSceneParameters.GPUScenePrimitiveSceneData->GetRHI();
			ShaderParams.GPUSceneParameters.GPUSceneLightmapData = PassParams->GPUSceneParameters.GPUSceneLightmapData->GetRHI();
			ShaderParams.GPUSceneParameters.GPUSceneLightData = PassParams->GPUSceneParameters.GPUSceneLightData->GetRHI();

			ShaderParams.RWPlatformInstanceDescriptors = PassParams->InstanceBuffer->GetRHI();
			ShaderParams.RWHitGroupContributions = PassParams->HitGroupContributionsBuffer ? PassParams->HitGroupContributionsBuffer->GetRHI() : nullptr;
			ShaderParams.RWInstanceExtraData = PassParams->InstanceExtraDataBuffer ? PassParams->InstanceExtraDataBuffer->GetRHI() : nullptr;
			ShaderParams.RWOutputStats = PassParams->OutputStats ? PassParams->OutputStats->GetRHI() : nullptr;
			ShaderParams.OutputStatsOffset = OutputStatsOffset;

			ShaderParams.PersistentRecords = PassParams->PersistentRecords->GetRHI();
			ShaderParams.PersistentGroups = PassParams->PersistentGroups->GetRHI();
			// Written by FillAccelerationStructureAddressesBuffer()'s setup task, so only read here.
			ShaderParams.AccelerationStructureAddresses = AccelerationStructureAddressesBuffer.SRV;

			ShaderParams.MaxNumInstances = MaxNumInstances;
			ShaderParams.NumGroups = Data.PersistentInstanceGroups.Num();
			ShaderParams.BaseOutputInstanceIndex = BaseOutputInstanceIndex;

			const FDFVector3 PreViewTranslation(Data.PreViewTranslation);
			ShaderParams.PreViewTranslationHigh = PreViewTranslation.High;
			ShaderParams.PreViewTranslationLow = PreViewTranslation.Low;

			if (CullingParameters)
			{
				ShaderParams.CullingRadius = CullingParameters->CullingRadius;
				ShaderParams.FarFieldCullingRadius = CullingParameters->FarFieldCullingRadius;
				ShaderParams.AngleThresholdRatioSq = CullingParameters->AngleThresholdRatioSq;
				ShaderParams.ViewOrigin = CullingParameters->TranslatedViewOrigin;
				ShaderParams.CullingMode = uint32(CullingParameters->CullingMode);
				ShaderParams.CullUsingGroups = uint32(CullingParameters->bCullUsingGroupIds);
				ShaderParams.bUseDistanceToBox = CullingParameters->bUseDistanceToBox ? 1 : 0;
			}

			FRayTracingBuildPersistentInstanceBufferCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FRayTracingBuildPersistentInstanceBufferCS::FOutputInstanceExtraDataDim>(ShaderParams.RWInstanceExtraData != nullptr);
			PermutationVector.Set<FRayTracingBuildPersistentInstanceBufferCS::FOutputStatsDim>(ShaderParams.RWOutputStats != nullptr);
			PermutationVector.Set<FRayTracingBuildPersistentInstanceBufferCS::FCompactOutputDim>(bCompactOutput);
			PermutationVector.Set<FRayTracingBuildPersistentInstanceBufferCS::FUseWaveOpsDim>(GRHIGlobals.SupportsWaveOperations);
			PermutationVector.Set<FRayTracingBuildPersistentInstanceBufferCS::FGpuCullingDim>(CullingParameters != nullptr);
			PermutationVector.Set<FRayTracingBuildPersistentInstanceBufferCS::FOutputSeparateHitContributionBufferDim>(GRHIGlobals.RayTracing.RequiresSeparateHitGroupContributionsBuffer);

			auto ComputeShader = GetGlobalShaderMap(GMaxRHIShaderPlatform)->GetShader<FRayTracingBuildPersistentInstanceBufferCS>(PermutationVector);

			const FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(ShaderParams.NumGroups);

			SetComputePipelineState(RHICmdList, ComputeShader.GetComputeShader());
			SetShaderParameters(RHICmdList, ComputeShader, ComputeShader.GetComputeShader(), ShaderParams);
			DispatchComputeShader(RHICmdList, ComputeShader.GetShader(), GroupCount.X, GroupCount.Y, GroupCount.Z);
			UnsetShaderUAVs(RHICmdList, ComputeShader, ComputeShader.GetComputeShader());
		});
}

void FRayTracingInstanceStream::Build(FRDGBuilder& GraphBuilder, const FRayTracingInstanceStreamBuildParams& Params)
{
	if (!Data.PersistentInstanceGroups.IsEmpty())
	{
		BuildPersistentInstances(GraphBuilder, Params);

		// The persistent pass already writes the output buffers, and the regular pass would dispatch nothing.
		// Streams without persistent groups keep the regular pass even when empty, so their output is always written by a pass.
		if (Data.NumGPUInstanceDescriptors + Data.NumCPUInstanceDescriptors == 0)
		{
			return;
		}
	}

	const bool bUseGPUScene = Params.GPUScene != nullptr;

	FBuildRayTracingInstanceBufferPassParams* PassParams = GraphBuilder.AllocParameters<FBuildRayTracingInstanceBufferPassParams>();
	PassParams->InstanceBuffer = Params.InstancesUAV;
	PassParams->HitGroupContributionsBuffer = Params.HitGroupContributionsUAV;
	PassParams->InstanceExtraDataBuffer = Params.InstanceExtraDataUAV;
	PassParams->OutputStats = Params.OutputStatsUAV;

	if (bUseGPUScene)
	{
		PassParams->GPUSceneParameters = Params.GPUScene->GetShaderParameters(GraphBuilder);
	}

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("RayTracingBuildInstanceBuffer"),
		PassParams,
		Params.ComputePassFlags,
		[this, PassParams, bUseGPUScene, MaxNumInstances = Params.MaxNumInstances, CullingParameters = Params.CullingParameters,
		BaseOutputInstanceIndex = Params.BaseOutputInstanceIndex, bCompactOutput = Params.bCompactOutput,
		OutputStatsOffset = Params.OutputStatsOffset](FRHICommandList& RHICmdList)
		{
			FGPUSceneResourceParametersRHI GPUSceneParametersRHI;
			if (bUseGPUScene)
			{
				GPUSceneParametersRHI.CommonParameters = PassParams->GPUSceneParameters.CommonParameters;
				GPUSceneParametersRHI.GPUSceneInstanceSceneData = PassParams->GPUSceneParameters.GPUSceneInstanceSceneData->GetRHI();
				GPUSceneParametersRHI.GPUSceneInstancePayloadData = PassParams->GPUSceneParameters.GPUSceneInstancePayloadData->GetRHI();
				GPUSceneParametersRHI.GPUScenePrimitiveSceneData = PassParams->GPUSceneParameters.GPUScenePrimitiveSceneData->GetRHI();
				GPUSceneParametersRHI.GPUSceneLightmapData = PassParams->GPUSceneParameters.GPUSceneLightmapData->GetRHI();
				GPUSceneParametersRHI.GPUSceneLightData = PassParams->GPUSceneParameters.GPUSceneLightData->GetRHI();
			}

			::BuildRayTracingInstanceBuffer(
				RHICmdList,
				bUseGPUScene ? &GPUSceneParametersRHI : nullptr,
				FDFVector3(Data.PreViewTranslation),
				PassParams->InstanceBuffer->GetRHI(),
				PassParams->HitGroupContributionsBuffer ? PassParams->HitGroupContributionsBuffer->GetRHI() : nullptr,
				InstanceGroupUploadSRV,
				InstanceUploadSRV,
				AccelerationStructureAddressesBuffer.SRV,
				TransformUploadSRV,
				MaxNumInstances,
				Data.NumGPUInstanceGroups,
				Data.NumCPUInstanceGroups,
				Data.NumGPUInstanceDescriptors,
				Data.NumCPUInstanceDescriptors,
				CullingParameters,
				BaseOutputInstanceIndex,
				bCompactOutput,
				PassParams->OutputStats ? PassParams->OutputStats->GetRHI() : nullptr,
				OutputStatsOffset,
				PassParams->InstanceExtraDataBuffer ? PassParams->InstanceExtraDataBuffer->GetRHI() : nullptr);
		});
}

static FRayTracingInstanceStreamBuildParams GetInstanceStreamBuildParams(const FRayTracingInstanceBufferBuildParams& Params)
{
	FRayTracingInstanceStreamBuildParams StreamParams;
	StreamParams.InstancesUAV = Params.InstancesUAV;
	StreamParams.HitGroupContributionsUAV = Params.HitGroupContributionsUAV;
	StreamParams.InstanceExtraDataUAV = Params.InstanceExtraDataUAV;
	StreamParams.MaxNumInstances = Params.MaxNumInstances;
	StreamParams.GPUScene = Params.GPUScene;
	StreamParams.CullingParameters = Params.CullingParameters;
	StreamParams.BaseOutputInstanceIndex = Params.BaseOutputInstanceIndex;
	StreamParams.bCompactOutput = Params.bCompactOutput;
	StreamParams.AppendInstanceAllocatorUAV = Params.AppendInstanceAllocatorUAV;
	StreamParams.AppendBaseOutputInstanceIndex = Params.AppendBaseOutputInstanceIndex;
	StreamParams.MaxAppendInstances = Params.MaxAppendInstances;
	StreamParams.OutputStatsUAV = Params.OutputStatsUAV;
	StreamParams.OutputStatsOffset = Params.OutputStatsOffset;
	StreamParams.ComputePassFlags = Params.ComputePassFlags;
	return StreamParams;
}

FRayTracingInstanceBufferBuilder::FRayTracingInstanceBufferBuilder()
	: Stream(MakePimpl<FRayTracingInstanceStream>())
{
}

uint32 FRayTracingInstanceBufferBuilder::GetMaxNumInstances() const
{
	return Stream->GetNumTLASInstances();
}

TConstArrayView<FRHIRayTracingGeometry*> FRayTracingInstanceBufferBuilder::GetReferencedGeometries() const
{
	return Stream->GetData().ReferencedGeometries;
}

TArrayView<uint32> FRayTracingInstanceBufferBuilder::GetInstanceGeometryIndices()
{
	return Stream->GetData().InstanceGeometryIndices;
}

TConstArrayView<uint32> FRayTracingInstanceBufferBuilder::GetInstanceGeometryIndices() const
{
	return Stream->GetData().InstanceGeometryIndices;
}

TConstArrayView<uint32> FRayTracingInstanceBufferBuilder::GetBaseInstancePrefixSum() const
{
	return Stream->GetData().BaseInstancePrefixSum;
}

void FRayTracingInstanceBufferBuilder::Init(TConstArrayView<FRayTracingGeometryInstance> InInstances, FVector InPreViewTranslation)
{
	checkf(Stream->GetData().Instances.IsEmpty(), TEXT("RayTracingInstanceBufferBuilder was already initialized."));

	FRayTracingInstanceStreamInitializer StreamInitializer;
	StreamInitializer.Instances = InInstances;
	StreamInitializer.PreViewTranslation = InPreViewTranslation;

	// Deprecated code path assumes all provided instances are visible.
	StreamInitializer.VisibleInstances.SetNum(InInstances.Num(), true);

	Stream->Init(MoveTemp(StreamInitializer));
}

void FRayTracingInstanceBufferBuilder::Init(FRayTracingInstanceBufferBuilderInitializer Initializer)
{
	FRayTracingInstanceStreamInitializer StreamInitializer;
	StreamInitializer.Instances = Initializer.Instances;
	StreamInitializer.VisibleInstances = MoveTemp(Initializer.VisibleInstances);
	StreamInitializer.PreViewTranslation = Initializer.PreViewTranslation;
	StreamInitializer.bUseLightingChannels = Initializer.bUseLightingChannels;
	StreamInitializer.bForceOpaque = Initializer.bForceOpaque;
	StreamInitializer.bDisableTriangleCull = Initializer.bDisableTriangleCull;

	Stream->Init(MoveTemp(StreamInitializer));
}

void FRayTracingInstanceBufferBuilder::FillRayTracingInstanceUploadBuffer(FRDGBuilder& GraphBuilder)
{
	Stream->FillUploadBuffer(GraphBuilder);
}

void FRayTracingInstanceBufferBuilder::FillAccelerationStructureAddressesBuffer(FRDGBuilder& GraphBuilder)
{
	Stream->FillAccelerationStructureAddressesBuffer(GraphBuilder);
}

void FRayTracingInstanceBufferBuilder::BuildRayTracingInstanceBuffer(FRDGBuilder& GraphBuilder, const FRayTracingInstanceBufferBuildParams& Params)
{
	Stream->Build(GraphBuilder, GetInstanceStreamBuildParams(Params));
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS

#endif //RHI_RAYTRACING
