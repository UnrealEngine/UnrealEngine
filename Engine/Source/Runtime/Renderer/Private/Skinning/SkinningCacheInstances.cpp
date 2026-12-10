// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheInstances.h"

#include "ComponentRecreateRenderStateContext.h"

#include "Async/ParallelFor.h"
#include "InstanceDataSceneProxy.h"
#include "InstanceLODOverrideDefinitions.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"

static_assert((SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK | SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF) == INSTANCE_LOD_OVERRIDE_PAYLOAD_MASK, "The raster entry and its current half are the instance state payload");

CSV_DEFINE_CATEGORY(SkinningVisibility, true);

static int32 GSkinningInstanceLODVisibility = 1;
static FAutoConsoleVariableRef CVarSkinningInstanceLODVisibility(
	TEXT("r.Skinning.InstanceLOD.Visibility"),
	GSkinningInstanceLODVisibility,
	TEXT("Skinning cache entries whose instances no view saw for a second keep their last pose instead of being skinned every frame. An\n")
	TEXT("instance is seen when it is in a view frustum (or within r.RayTracing.DynamicGeometryLastRenderTimeUpdateDistance of a ray traced\n")
	TEXT("view) or when instance culling of any view (including shadow and capture views) drew it. 0 = every entry is skinned every frame."),
	ECVF_RenderThreadSafe
);

#if !UE_BUILD_SHIPPING
static int32 GSkinningInstanceLODForce = INDEX_NONE;
static FAutoConsoleVariableRef CVarSkinningInstanceLODForce(
	TEXT("r.Skinning.InstanceLOD.Force"),
	GSkinningInstanceLODForce,
	TEXT("Forces every tracked instanced skinned mesh instance to this LOD (clamped to the selectable LODs: streaming and minimum LOD). -1 = off."),
	ECVF_RenderThreadSafe
);

static int32 GSkinningInstanceLODValidate = 0;
static FAutoConsoleVariableRef CVarSkinningInstanceLODValidate(
	TEXT("r.Skinning.InstanceLOD.Validate"),
	GSkinningInstanceLODValidate,
	TEXT("Reads back the instance states every frame and logs an error for every word that differs from the CPU state."),
	ECVF_RenderThreadSafe
);
#endif

namespace UE::SkinningCacheInstances::Private
{
	static float GetSkeletalMeshLODRadiusScale()
	{
		static const TConsoleVariableData<float>* CVar = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.SkeletalMeshLODRadiusScale"));
		return CVar ? CVar->GetValueOnAnyThread() : 1.0f;
	}

	constexpr int32 InstancesPerSelectionRange = 1024;
	// CSV instance counts per LOD: LODs 0 to 2, then 3 and coarser together.
	constexpr int32 NumLODStats = 4;
	constexpr double VisibilityHoldSeconds = 1.0;

	static float GetRayTracingVisibilityRadius()
	{
		static const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.DynamicGeometryLastRenderTimeUpdateDistance"));
		return CVar ? CVar->GetFloat() : 0.0f;
	}
}

bool UE::SkinningInstanceLOD::IsValidationEnabled()
{
#if !UE_BUILD_SHIPPING
	return GSkinningInstanceLODValidate != 0;
#else
	return false;
#endif
}

FSkinningCacheInstances::FSkinningCacheInstances()
	: InstanceStateBuffer(2048, TEXT("Skinning.InstanceStates"))
{
#if !UE_BUILD_SHIPPING
	InstanceStateBuffer.SetExtraUsage(EBufferUsageFlags::SourceCopy);
#endif
}

uint32 FSkinningCacheInstances::PackState(int32 LODIndex)
{
	check(uint32(LODIndex) < INSTANCE_LOD_OVERRIDE_MAX_LODS);
	return uint32(LODIndex) << INSTANCE_LOD_OVERRIDE_LOD_SHIFT;
}

void FSkinningCacheInstances::InitLODRules(FInstanceRange& Range, const FSkeletalMeshObject& MeshObject)
{
	const int32 MaxLOD = MeshObject.GetSkeletalMeshRenderData().GetLastValidLODIdx();

	Range.LODScreenSizes.Reset();
	Range.LODHysteresis.Reset();

	for (int32 LODIndex = 0; LODIndex <= MaxLOD; ++LODIndex)
	{
		const bool bHasLODInfo = MeshObject.LODInfo.IsValidIndex(LODIndex);
		Range.LODScreenSizes.Add(bHasLODInfo ? MeshObject.LODInfo[LODIndex].ScreenSize.GetValue() : 0.0f);
		Range.LODHysteresis.Add(bHasLODInfo ? MeshObject.LODInfo[LODIndex].LODHysteresis : 0.0f);
	}
}

void FSkinningCacheInstances::FreeRange(FInstanceRange& Range)
{
	if (Range.NumInstances > 0)
	{
		StateAllocator.Free(int32(Range.FirstInstance), int32(Range.NumInstances));
	}

	Range.FirstInstance = 0;
	Range.NumInstances = 0;
	Range.LayoutGeneration = ++LayoutGeneration;
}

void FSkinningCacheInstances::SetRangeLOD(const FInstanceRange& Range, uint8 LODIndex, float ScreenRadiusSquared)
{
	for (uint32 StateIndex = Range.FirstInstance; StateIndex < Range.FirstInstance + Range.NumInstances; ++StateIndex)
	{
		Instances[StateIndex].LODIndex = LODIndex;
		Instances[StateIndex].ScreenRadiusSquared = ScreenRadiusSquared;
		Instances[StateIndex].bIsVisible = true;
	}
}

void FSkinningCacheInstances::ResizeRange(FInstanceRange& Range, uint32 NumInstances, uint8 InitialLOD)
{
	const uint32 NumKept = FMath::Min(Range.NumInstances, NumInstances);
	TArray<FInstance, TInlineAllocator<64>> Kept(GetInstances(Range).Left(int32(NumKept)));

	FreeRange(Range);
	Range.NumInstances = NumInstances;
	Range.FirstInstance = (NumInstances > 0) ? uint32(StateAllocator.Allocate(int32(NumInstances))) : 0u;

	const int32 NumStates = StateAllocator.GetMaxSize();
	if (Instances.Num() < NumStates)
	{
		Instances.SetNum(NumStates);
		StateWords.SetNumZeroed(NumStates);
		UploadedStateWords.SetNumZeroed(NumStates);
		StatesToUpload.SetNum(NumStates, false);

		const int32 NumMirroredStates = StateInstanceIds.Num();
		StateInstanceIds.SetNumUninitialized(NumStates);
		for (uint32& InstanceId : MakeArrayView(StateInstanceIds).RightChop(NumMirroredStates))
		{
			InstanceId = NoInstanceId;
		}
	}

	FInstance NewInstance;
	NewInstance.LODIndex = InitialLOD;
	NewInstance.LastVisibleSeconds = FPlatformTime::Seconds();

	for (uint32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
	{
		const uint32 StateIndex = Range.FirstInstance + InstanceIndex;
		Instances[StateIndex] = (InstanceIndex < NumKept) ? Kept[InstanceIndex] : NewInstance;

		StatesToUpload[StateIndex] = true;
	}
}

void FSkinningCacheInstances::SetStateRange(int32 PrimitiveIndex, const FPublishedRange& Range)
{
	if (StateRanges.Num() <= PrimitiveIndex)
	{
		StateRanges.SetNumZeroed(PrimitiveIndex + 1);
	}

	StateRanges[PrimitiveIndex] = Range;
}

TArrayView<uint32> FSkinningCacheInstances::PublishStates(int32 PrimitiveIndex, const FInstanceRange& Range, const FSceneInstances& SceneInstances)
{
	const FPublishedRange Published
	{
		.FirstState = Range.FirstInstance,
		.FirstInstanceId = SceneInstances.FirstInstanceId,
		.NumInstanceIds = FMath::Min(Range.NumInstances, SceneInstances.NumInstances)
	};

	SetStateRange(PrimitiveIndex, Published);
	return MakeArrayView(StateWords).Slice(int32(Range.FirstInstance), int32(Range.NumInstances));
}

void FSkinningCacheInstances::UnpublishStates(int32 PrimitiveIndex)
{
	SetStateRange(PrimitiveIndex, FPublishedRange());
}

void FSkinningCacheInstances::SelectLODs(TConstArrayView<FViewSnapshot> Views, int32 LODBias, TArrayView<FSelection> Selections, FGetInstanceData GetInstanceData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::SelectLODs);

	using namespace UE::SkinningCache;
	using namespace UE::SkinningCacheInstances::Private;

	// Scene updates without a render keep the views of the last render that drove the frame.
	if (!Views.IsEmpty())
	{
		ViewSnapshots = Views;
	}

	SceneUpdateSeconds = FPlatformTime::Seconds();

	const float RayTracingVisibilityRadius = GetRayTracingVisibilityRadius();
	const float LODRadiusScale = GetSkeletalMeshLODRadiusScale();
	const bool bVisibilityEnabled = (GSkinningInstanceLODVisibility != 0);

#if !UE_BUILD_SHIPPING
	const int32 ForcedLOD = GSkinningInstanceLODForce;
#else
	const int32 ForcedLOD = INDEX_NONE;
#endif

	// Ranges of instances, so primitives with many instances spread over workers. Each range also records the LODs its instances use.
	struct FSelectionRange
	{
		int32 SelectionIndex = INDEX_NONE;
		int32 FirstInstance = 0;
		int32 NumInstances = 0;
		FLODRange UsedLODs{ .Min = MAX_int8, .Max = 0 };
		int32 InstancesPerLOD[NumLODStats] = {};
	};

	TArray<FSelectionRange, SceneRenderingAllocator> SelectionRanges;

	for (int32 SelectionIndex = 0; SelectionIndex < Selections.Num(); ++SelectionIndex)
	{
		const int32 NumInstances = int32(Selections[SelectionIndex].Range->NumInstances);

		for (int32 FirstInstance = 0; FirstInstance < NumInstances; FirstInstance += InstancesPerSelectionRange)
		{
			FSelectionRange& SelectionRange = SelectionRanges.AddDefaulted_GetRef();
			SelectionRange.SelectionIndex = SelectionIndex;
			SelectionRange.FirstInstance = FirstInstance;
			SelectionRange.NumInstances = FMath::Min(InstancesPerSelectionRange, NumInstances - FirstInstance);
		}
	}

	ParallelFor(TEXT("SkinningCacheInstances::SelectLODs"), SelectionRanges.Num(), 1, [&](int32 RangeIndex)
	{
		FSelectionRange& SelectionRange = SelectionRanges[RangeIndex];
		const FSelection& Selection = Selections[SelectionRange.SelectionIndex];
		const int32 FirstStateIndex = int32(Selection.Range->FirstInstance) + SelectionRange.FirstInstance;
		TArrayView<FInstance> RangeInstances = MakeArrayView(Instances).Slice(FirstStateIndex, SelectionRange.NumInstances);

		const auto CountLOD = [&SelectionRange](int32 LODIndex)
		{
			SelectionRange.UsedLODs.Min = int8(FMath::Min(int32(SelectionRange.UsedLODs.Min), LODIndex));
			SelectionRange.UsedLODs.Max = int8(FMath::Max(int32(SelectionRange.UsedLODs.Max), LODIndex));
			++SelectionRange.InstancesPerLOD[FMath::Min(LODIndex, NumLODStats - 1)];
		};

		const FInstanceSceneDataBuffers* InstanceData = GetInstanceData(Selection.PrimitiveIndex);
		if (!InstanceData || uint32(InstanceData->GetNumInstances()) != Selection.Range->NumInstances)
		{
			for (FInstance& Instance : RangeInstances)
			{
				Instance.LODIndex = uint8(Selection.SelectableLODs.Clamp(Instance.LODIndex));
				CountLOD(Instance.LODIndex);
			}

			return;
		}

		const TArray<uint32>& SkinningData = InstanceData->GetReadView().InstanceSkinningData;

		LODSelection::FRasterLODRules Rules;
		Rules.ScreenSizes = Selection.Range->LODScreenSizes;
		Rules.Hysteresis = Selection.Range->LODHysteresis;
		Rules.LODBias = LODBias;
		Rules.MinLOD = Selection.SelectableLODs.Min;
		Rules.MaxLOD = Selection.SelectableLODs.Max;

		for (int32 Index = 0; Index < RangeInstances.Num(); ++Index)
		{
			FInstance& Instance = RangeInstances[Index];
			const int32 InstanceIndex = SelectionRange.FirstInstance + Index;

			Instance.Slot = SkinningData.IsValidIndex(InstanceIndex) ? (SkinningData[InstanceIndex] >> 1) : 0u;
			Instance.RayTracingRadiusSquared = 0.0f;

			// Without views the instance keeps its LOD (within the selectable range) and its visibility.
			int32 LODIndex = Selection.SelectableLODs.Clamp(Instance.LODIndex);

			if (!ViewSnapshots.IsEmpty())
			{
				const FRenderBounds LocalBounds = InstanceData->GetInstanceLocalBounds(InstanceIndex);
				const FMatrix InstanceToWorld = InstanceData->GetInstanceToWorld(InstanceIndex);
				const Views::FInstanceLODSphere Sphere = Views::MakeInstanceLODSphere(InstanceToWorld, LocalBounds.GetCenter(), LocalBounds.GetExtent());
				const Views::FScreenRadii Radii = Views::ComputeScreenRadii(Sphere.Center, Sphere.Radius, ViewSnapshots, LODRadiusScale);

				Instance.RayTracingRadiusSquared = Radii.RayTracing;
				Instance.ScreenRadiusSquared = Radii.LOD;
				LODIndex = LODSelection::SelectRasterLOD(Radii.LOD, Rules, Instance.LODIndex);

				const bool bIsInViews = !bVisibilityEnabled || Views::IsInstanceInViews(Sphere.Center, Sphere.Radius, ViewSnapshots, RayTracingVisibilityRadius);
				if (bIsInViews)
				{
					Instance.LastVisibleSeconds = SceneUpdateSeconds;
				}

				Instance.bIsVisible = (SceneUpdateSeconds - Instance.LastVisibleSeconds) <= VisibilityHoldSeconds;
			}

			if (ForcedLOD >= 0)
			{
				LODIndex = Selection.SelectableLODs.Clamp(ForcedLOD);
			}

			Instance.LODIndex = uint8(LODIndex);
			CountLOD(LODIndex);
		}
	});

	int32 InstancesPerLOD[NumLODStats] = {};

	for (const FSelectionRange& SelectionRange : SelectionRanges)
	{
		FLODRange& UsedLODs = Selections[SelectionRange.SelectionIndex].UsedLODs;
		UsedLODs.Min = FMath::Min(UsedLODs.Min, SelectionRange.UsedLODs.Min);
		UsedLODs.Max = FMath::Max(UsedLODs.Max, SelectionRange.UsedLODs.Max);

		for (int32 LODIndex = 0; LODIndex < NumLODStats; ++LODIndex)
		{
			InstancesPerLOD[LODIndex] += SelectionRange.InstancesPerLOD[LODIndex];
		}
	}

	CSV_CUSTOM_STAT(SkinningVisibility, InstancesLOD0, InstancesPerLOD[0], ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningVisibility, InstancesLOD1, InstancesPerLOD[1], ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningVisibility, InstancesLOD2, InstancesPerLOD[2], ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(SkinningVisibility, InstancesLOD3Plus, InstancesPerLOD[3], ECsvCustomStatOp::Set);
}

void FSkinningCacheInstances::ApplyVisibilityFeedback(TConstArrayView<const FInstanceRange*> Ranges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::ApplyVisibilityFeedback);

	bHasVisibilityFeedbackReaders = !Ranges.IsEmpty();

	while (!VisibilityFeedbackReadbacks.IsEmpty() && VisibilityFeedbackReadbacks[0]->Readback.IsReady())
	{
		FVisibilityFeedbackReadback& Feedback = *VisibilityFeedbackReadbacks[0];

		if (GSkinningInstanceLODVisibility == 0)
		{
			VisibilityFeedbackReadbacks.RemoveAt(0);
			continue;
		}

		int32 NumSeen = 0;
		const uint32* Words = static_cast<const uint32*>(Feedback.Readback.Lock(Feedback.NumWords * sizeof(uint32)));

		for (const FInstanceRange* Range : Ranges)
		{
			// A range that changed since the capture reads none of its bits.
			if (Range->LayoutGeneration > Feedback.LayoutGeneration)
			{
				continue;
			}

			for (uint32 InstanceIndex = 0; InstanceIndex < Range->NumInstances; ++InstanceIndex)
			{
				const uint32 StateIndex = Range->FirstInstance + InstanceIndex;
				const uint32 WordIndex = StateIndex / 32;
				const uint32 Bit = 1u << (StateIndex & 31u);

				if (WordIndex >= Feedback.NumWords || (Words[WordIndex] & Bit) == 0)
				{
					continue;
				}

				Instances[StateIndex].LastVisibleSeconds = FMath::Max(Instances[StateIndex].LastVisibleSeconds, Feedback.Seconds);
				++NumSeen;
			}
		}

		Feedback.Readback.Unlock();
		CSV_CUSTOM_STAT(SkinningVisibility, GpuSeenInstances, NumSeen, ECsvCustomStatOp::Set);

		VisibilityFeedbackReadbacks.RemoveAt(0);
	}
}

UE::Tasks::FTask FSkinningCacheInstances::Upload(FRDGBuilder& GraphBuilder, const FStateCapacities& Capacities, const UE::Tasks::FTask& FillTask)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::Upload);

	const int32 MaxNumStates = Capacities.NumStates;

	ReserveInstanceStates(GraphBuilder, Capacities.NumSceneInstances);
	const uint32 NewInstanceStateCapacity = InstanceStateCapacity;

	// Each GPU scene instance holds its state word, then its state index.
	TAsyncByteAddressBufferScatterUploader<uint32>* Uploader = TAsyncByteAddressBufferScatterUploader<uint32>::Allocate(GraphBuilder);

	const UE::Tasks::FTask UploadTask = GraphBuilder.AddSetupTask([this, Uploader, MaxNumStates, NewInstanceStateCapacity]()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::FillUpload);

		UploadedStateRanges.SetNumZeroed(StateRanges.Num(), EAllowShrinking::No);
		OwnedInstanceIds.SetNum(FMath::Max(OwnedInstanceIds.Num(), int32(NewInstanceStateCapacity)), false);

		TArray<int32, SceneRenderingAllocator> ChangedRanges;
		TArray<uint32, SceneRenderingAllocator> ReleasedInstanceIds;

		for (int32 PrimitiveIndex = 0; PrimitiveIndex < StateRanges.Num(); ++PrimitiveIndex)
		{
			const FPublishedRange& Range = StateRanges[PrimitiveIndex];
			const FPublishedRange& UploadedRange = UploadedStateRanges[PrimitiveIndex];
			if (Range == UploadedRange)
			{
				continue;
			}

			for (uint32 Index = 0; Index < UploadedRange.NumInstanceIds; ++Index)
			{
				const uint32 InstanceId = UploadedRange.FirstInstanceId + Index;
				StateInstanceIds[UploadedRange.FirstState + Index] = NoInstanceId;
				OwnedInstanceIds[InstanceId] = false;
				ReleasedInstanceIds.Add(InstanceId);
			}

			ChangedRanges.Add(PrimitiveIndex);
		}

		// Assigned after every release: GPU scene reuses instance ids, so a released id can be assigned again.
		for (const int32 PrimitiveIndex : ChangedRanges)
		{
			const FPublishedRange& Range = StateRanges[PrimitiveIndex];

			for (uint32 Index = 0; Index < Range.NumInstanceIds; ++Index)
			{
				const uint32 StateIndex = Range.FirstState + Index;
				const uint32 InstanceId = Range.FirstInstanceId + Index;
				StateInstanceIds[StateIndex] = InstanceId;
				OwnedInstanceIds[InstanceId] = true;
				StatesToUpload[StateIndex] = true;
				Uploader->Add(StateIndex, 2 * InstanceId + 1);
			}

			UploadedStateRanges[PrimitiveIndex] = Range;
		}

		for (const uint32 InstanceId : ReleasedInstanceIds)
		{
			if (!OwnedInstanceIds[InstanceId])
			{
				Uploader->Add(INSTANCE_LOD_OVERRIDE_NOT_OVERRIDDEN, 2 * InstanceId);
			}
		}

		const int32 NumAssignmentScatters = Uploader->GetNumScatters();

		for (int32 StateIndex = 0; StateIndex < MaxNumStates; ++StateIndex)
		{
			if (!StatesToUpload[StateIndex] && UploadedStateWords[StateIndex] == StateWords[StateIndex])
			{
				continue;
			}

			UploadedStateWords[StateIndex] = StateWords[StateIndex];
			StatesToUpload[StateIndex] = false;

			const uint32 InstanceId = StateInstanceIds[StateIndex];
			if (InstanceId != NoInstanceId)
			{
				Uploader->Add(StateWords[StateIndex], 2 * InstanceId);
			}
		}

		CSV_CUSTOM_STAT(SkinningVisibility, UploadedStates, Uploader->GetNumScatters() - NumAssignmentScatters, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(SkinningVisibility, TrackedInstances, StateAllocator.GetSparselyAllocatedSize(), ECsvCustomStatOp::Set);

		NumUploadedStates = MaxNumStates;
		UploadedLayoutGeneration = LayoutGeneration;
	}, MakeArrayView({ FillTask }));

	Uploader->ResizeAndUploadToAsync(GraphBuilder, InstanceStateBuffer, int32(2 * NewInstanceStateCapacity));

	// One seen bit per state; a size change starts a new buffer (cleared).
	const uint32 NumSeenWords = FMath::Max(uint32(FMath::DivideAndRoundUp(MaxNumStates, 32)), 1u);

	if (!VisibilityFeedbackBuffer || VisibilityFeedbackBuffer->Desc.NumElements != NumSeenWords)
	{
		// SourceCopy: CaptureVisibilityFeedback copies the bits to a readback buffer.
		FRDGBufferDesc Desc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSeenWords);
		Desc.Usage |= EBufferUsageFlags::SourceCopy;
		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(Desc, TEXT("Skinning.InstanceSeen"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Buffer, PF_R32_UINT), 0u);
		VisibilityFeedbackBuffer = GraphBuilder.ConvertToExternalBuffer(Buffer);
	}

	return UploadTask;
}

void FSkinningCacheInstances::ReserveInstanceStates(FRDGBuilder& GraphBuilder, uint32 NumSceneInstances)
{
	const uint32 NumNeededInstanceStates = FMath::Max(NumSceneInstances, 1u);
	if (NumNeededInstanceStates <= InstanceStateCapacity)
	{
		return;
	}

	FRDGBuffer* InstanceStates = InstanceStateBuffer.ResizeAndClearBufferIfNeeded(GraphBuilder, int32(2 * NumNeededInstanceStates), INSTANCE_LOD_OVERRIDE_NOT_OVERRIDDEN);
	InstanceStateCapacity = InstanceStates->Desc.GetSize() / INSTANCE_LOD_OVERRIDE_NUM_INSTANCE_BYTES;
}

void FSkinningCacheInstances::CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::CaptureVisibilityFeedback);

	if (!VisibilityFeedbackBuffer)
	{
		return;
	}

	FRDGBufferRef Buffer = GraphBuilder.RegisterExternalBuffer(VisibilityFeedbackBuffer);

	if (bHasVisibilityFeedbackReaders && GSkinningInstanceLODVisibility != 0 && VisibilityFeedbackReadbacks.Num() < MaxVisibilityFeedbackReadbacks)
	{
		TUniquePtr<FVisibilityFeedbackReadback> Feedback = MakeUnique<FVisibilityFeedbackReadback>();
		Feedback->Seconds = SceneUpdateSeconds;
		Feedback->NumWords = VisibilityFeedbackBuffer->Desc.NumElements;

		// The readback belongs to the layout this graph's upload writes.
		GraphBuilder.AddPostExecuteCallback([this, FeedbackPtr = Feedback.Get()]()
		{
			FeedbackPtr->LayoutGeneration = UploadedLayoutGeneration;
		});

		AddEnqueueCopyPass(GraphBuilder, &Feedback->Readback, Buffer, Feedback->NumWords * sizeof(uint32));
		VisibilityFeedbackReadbacks.Add(MoveTemp(Feedback));
	}

	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Buffer, PF_R32_UINT), 0u);
}

FSkinningCacheInstances::FStateBuffers FSkinningCacheInstances::GetStateBuffers(FRDGBuilder& GraphBuilder) const
{
	FStateBuffers Result;

	if (!InstanceStateBuffer.GetPooledBuffer().IsValid())
	{
		return Result;
	}

	Result.InstanceStates = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(InstanceStateBuffer.GetPooledBuffer()));
	Result.NumInstanceStates = InstanceStateCapacity;
	return Result;
}

#if !UE_BUILD_SHIPPING
uint32 FSkinningCacheInstances::FindPublishedInstanceId(int32 PrimitiveIndex, uint32 InstanceIndex) const
{
	if (!StateRanges.IsValidIndex(PrimitiveIndex))
	{
		return NoInstanceId;
	}

	const FPublishedRange& Range = StateRanges[PrimitiveIndex];
	return (InstanceIndex < Range.NumInstanceIds) ? Range.FirstInstanceId + InstanceIndex : NoInstanceId;
}
#endif
