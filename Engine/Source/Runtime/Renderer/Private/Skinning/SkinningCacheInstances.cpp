// Copyright Epic Games, Inc. All Rights Reserved.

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

	// A variable reference, so it has no render thread copy.
	static int32 GetSkeletalMeshLODBias()
	{
		static IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkeletalMeshLODBias"));
		return CVar ? CVar->GetInt() : 0;
	}

	constexpr int32 InstancesPerSelectionRange = 1024;
	// CSV instance counts per LOD: LODs 0 to 2, then 3 and coarser together.
	constexpr int32 NumLODStats = 4;
	constexpr uint32 StateDataReservedBytes = 80u << 20;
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
	: StateDataBuffer(1024, TEXT("Skinning.InstanceStateData"))
{
#if !UE_BUILD_SHIPPING
	StateDataBuffer.SetExtraUsage(EBufferUsageFlags::SourceCopy); // SourceCopy needed for validation readback.
#endif
	StateDataBuffer.SetReservedSize(UE::SkinningCacheInstances::Private::StateDataReservedBytes);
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

void FSkinningCacheInstances::SetStateRange(int32 PrimitiveIndex, uint32 FirstState, uint32 NumStates)
{
	if (StateRanges.Num() <= PrimitiveIndex)
	{
		StateRanges.SetNumZeroed(PrimitiveIndex + 1);
	}

	StateRanges[PrimitiveIndex] = FUintVector2(FirstState, NumStates);
}

TArrayView<uint32> FSkinningCacheInstances::PublishStates(int32 PrimitiveIndex, const FInstanceRange& Range)
{
	SetStateRange(PrimitiveIndex, Range.FirstInstance, Range.NumInstances);
	return MakeArrayView(StateWords).Slice(int32(Range.FirstInstance), int32(Range.NumInstances));
}

void FSkinningCacheInstances::UnpublishStates(int32 PrimitiveIndex)
{
	SetStateRange(PrimitiveIndex, 0, 0);
}

void FSkinningCacheInstances::SelectLODs(TConstArrayView<FViewSnapshot> Views, TArrayView<FSelection> Selections, FGetInstanceData GetInstanceData)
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
	const int32 LODBias = GetSkeletalMeshLODBias();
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

UE::Tasks::FTask FSkinningCacheInstances::Upload(FRDGBuilder& GraphBuilder, const FLayoutBounds& Bounds, const UE::Tasks::FTask& FillTask)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::Upload);

	const uint32 NumStateRangesBound = Bounds.NumStateRanges;
	const int32 NumStatesBound = Bounds.NumStates;

	// One buffer: each primitive's state range (two words), then the state words. The ranges' capacity only grows (powers of two); when it
	// grows the states move up, so everything is uploaded again.
	const uint32 RangeCapacity = FMath::Max(UploadedRangeCapacity, FMath::RoundUpToPowerOfTwo(FMath::Max(NumStateRangesBound, 64u)));
	const bool bUploadsAll = (RangeCapacity != UploadedRangeCapacity);
	const int32 FirstStateWord = int32(2u * RangeCapacity);
	const uint32 NumPreviousStateRanges = NumUploadedStateRanges;

	UploadedRangeCapacity = RangeCapacity;
	NumUploadedStateRanges = NumStateRangesBound;

	// Every range below the bound holds its value (zero when unpublished): instance culling reads up to the bound.
	TAsyncByteAddressBufferScatterUploader<uint32>* Uploader = TAsyncByteAddressBufferScatterUploader<uint32>::Allocate(GraphBuilder);

	const UE::Tasks::FTask UploadTask = GraphBuilder.AddSetupTask([this, Uploader, NumStateRangesBound, NumStatesBound, NumPreviousStateRanges, FirstStateWord, bUploadsAll]()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::FillUpload);

		const int32 NumRanges = int32(NumStateRangesBound);
		StateRanges.SetNumZeroed(FMath::Max(StateRanges.Num(), NumRanges), EAllowShrinking::No);
		UploadedStateRanges.SetNumZeroed(NumRanges, EAllowShrinking::No);

		for (int32 PrimitiveIndex = 0; PrimitiveIndex < NumRanges; ++PrimitiveIndex)
		{
			const bool bIsNew = bUploadsAll || (PrimitiveIndex >= int32(NumPreviousStateRanges));
			if (!bIsNew && UploadedStateRanges[PrimitiveIndex] == StateRanges[PrimitiveIndex])
			{
				continue;
			}

			Uploader->Add(StateRanges[PrimitiveIndex].X, 2 * PrimitiveIndex);
			Uploader->Add(StateRanges[PrimitiveIndex].Y, 2 * PrimitiveIndex + 1);
			UploadedStateRanges[PrimitiveIndex] = StateRanges[PrimitiveIndex];
		}

		const int32 NumRangeScatters = Uploader->GetNumScatters();

		for (int32 StateIndex = 0; StateIndex < NumStatesBound; ++StateIndex)
		{
			if (!bUploadsAll && !StatesToUpload[StateIndex] && UploadedStateWords[StateIndex] == StateWords[StateIndex])
			{
				continue;
			}

			Uploader->Add(StateWords[StateIndex], FirstStateWord + StateIndex);
			UploadedStateWords[StateIndex] = StateWords[StateIndex];
			StatesToUpload[StateIndex] = false;
		}

		CSV_CUSTOM_STAT(SkinningVisibility, UploadedStates, Uploader->GetNumScatters() - NumRangeScatters, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(SkinningVisibility, TrackedInstances, StateAllocator.GetSparselyAllocatedSize(), ECsvCustomStatOp::Set);

		NumUploadedStates = NumStatesBound;
		UploadedLayoutGeneration = LayoutGeneration;

	}, MakeArrayView({ FillTask }));

	Uploader->ResizeAndUploadToAsync(GraphBuilder, StateDataBuffer, FirstStateWord + FMath::Max(NumStatesBound, 1));

	// One seen bit per state; a size change starts a new buffer (cleared).
	const uint32 NumSeenWords = FMath::Max(uint32(FMath::DivideAndRoundUp(NumStatesBound, 32)), 1u);

	if (!VisibilityFeedbackBuffer || VisibilityFeedbackBuffer->Desc.NumElements != NumSeenWords)
	{
		// SourceCopy: CaptureVisibilityFeedback copies the bits to a readback buffer.
		FRDGBufferDesc Desc = FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NumSeenWords);
		Desc.Usage |= EBufferUsageFlags::SourceCopy;
		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(Desc, TEXT("Skinning.InstanceSeen"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Buffer), 0u);
		VisibilityFeedbackBuffer = GraphBuilder.ConvertToExternalBuffer(Buffer);
	}

	return UploadTask;
}

void FSkinningCacheInstances::CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCacheInstances::CaptureVisibilityFeedback);

	if (!VisibilityFeedbackBuffer)
	{
		return;
	}

	FRDGBufferRef Buffer = GraphBuilder.RegisterExternalBuffer(VisibilityFeedbackBuffer);

	if (GSkinningInstanceLODVisibility != 0 && VisibilityFeedbackReadbacks.Num() < MaxVisibilityFeedbackReadbacks)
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

	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Buffer), 0u);
}

FSkinningCacheInstances::FStateBuffers FSkinningCacheInstances::GetStateBuffers(FRDGBuilder& GraphBuilder) const
{
	FStateBuffers Result;

	if (!StateDataBuffer.GetPooledBuffer().IsValid())
	{
		return Result;
	}

	Result.StateData = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(StateDataBuffer.GetPooledBuffer()));
	Result.NumStateRanges = NumUploadedStateRanges;
	Result.FirstStateWord = 2u * UploadedRangeCapacity;
	return Result;
}
