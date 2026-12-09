// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterUtils.h"

#include "BoneIndices.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/UnrealMemory.h"
#include "MassCharacterTypes.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "RenderingThread.h"
#include "SkeletalMeshTypes.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MassCharacters
{
	struct FUnifiedBoneMapConversionData
	{
		TStrongObjectPtr<USkeletalMesh> Mesh;
		FSkeletalMeshRenderData* RenderData = nullptr;
		TArray<FBoneIndexType> UnifiedMap;
		TArray<uint16> MeshToUnifiedMap;
		TArray<TUniquePtr<FSkinWeightVertexBuffer>> SkinWeightBuffers;	// Empty during sync conversion
		int32 NumMeshBones = 0;
	};

	namespace Private
	{
		static FSkeletalMeshRenderData* GetConvertibleRenderData(USkeletalMesh* Mesh)
		{
			if (!Mesh)
			{
				return nullptr;
			}

			FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
			if (RenderData == nullptr || RenderData->HasUnifiedBoneMap())
			{
				return nullptr;
			}

			for (const FSkeletalMeshLODRenderData& LODData : RenderData->LODRenderData)
			{
				if (!LODData.SkinWeightVertexBuffer.GetNeedsCPUAccess())
				{
					return nullptr;
				}
			}

			return RenderData;
		}

		static void BuildUnifiedBoneMaps(FUnifiedBoneMapConversionData& MeshData)
		{
			// Match the cook pipeline's sorted union of section bone maps across all LODs.
			for (const FSkeletalMeshLODRenderData& LODData : MeshData.RenderData->LODRenderData)
			{
				for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
				{
					for (const FBoneIndexType BoneIndex : Section.BoneMap)
					{
						MeshData.UnifiedMap.AddUnique(BoneIndex);
					}
				}
			}

			MeshData.UnifiedMap.Sort();

			MeshData.MeshToUnifiedMap.Init(0xFFFF, MeshData.NumMeshBones);
			for (int32 UnifiedIdx = 0; UnifiedIdx < MeshData.UnifiedMap.Num(); ++UnifiedIdx)
			{
				const FBoneIndexType MeshBone = MeshData.UnifiedMap[UnifiedIdx];
				if (MeshBone < MeshData.NumMeshBones)
				{
					MeshData.MeshToUnifiedMap[MeshBone] = static_cast<uint16>(UnifiedIdx);
				}
			}
		}

		static bool BeginReleaseSkinWeightResources(FSkeletalMeshRenderData& RenderData)
		{
			if (!RenderData.IsInitialized())
			{
				return false;
			}

			for (FSkeletalMeshLODRenderData& LODData : RenderData.LODRenderData)
			{
				LODData.SkinWeightVertexBuffer.BeginReleaseResources();
			}

			return true;
		}

		static void RemapLODSkinWeightBoneIndices(
			const FUnifiedBoneMapConversionData& MeshData,
			FSkeletalMeshLODRenderData& LODData,
			FSkinWeightVertexBuffer* SkinWeightVertexBuffer = nullptr)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MassCharacters_RemapLODSkinWeightBoneIndices);

			if (!SkinWeightVertexBuffer)
			{
				SkinWeightVertexBuffer = &LODData.SkinWeightVertexBuffer;
			}

			TArray<uint16> Remap;
			for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
			{
				const TConstArrayView<FBoneIndexType> OldBoneMap = Section.BoneMap;
				Remap.Reset(OldBoneMap.Num());
				Remap.AddUninitialized(OldBoneMap.Num());
				for (int32 LocalIdx = 0; LocalIdx < OldBoneMap.Num(); ++LocalIdx)
				{
					const FBoneIndexType MeshBone = OldBoneMap[LocalIdx];
					Remap[LocalIdx] = (MeshBone < MeshData.NumMeshBones) ? MeshData.MeshToUnifiedMap[MeshBone] : 0;
				}

				for (uint32 VertIdx = 0; VertIdx < Section.NumVertices; ++VertIdx)
				{
					const uint32 GlobalVertIdx = Section.BaseVertexIndex + VertIdx;
					for (uint32 Inf = 0; Inf < static_cast<uint32>(Section.MaxBoneInfluences); ++Inf)
					{
						// TODO: Warn/skip meshes whose unified indices do not fit in an 8-bit buffer.
						const uint32 LocalBone = SkinWeightVertexBuffer->GetBoneIndex(GlobalVertIdx, Inf);
						if (LocalBone < static_cast<uint32>(Remap.Num()))
						{
							SkinWeightVertexBuffer->SetBoneIndex(GlobalVertIdx, Inf, Remap[LocalBone]);
						}
					}
				}
			}
		}

		static void ApplyUnifiedBoneMap(FSkeletalMeshLODRenderData& LODData, const FSkelMeshBoneMap& UnifiedMap)
		{
			for (FSkelMeshRenderSection& Section : LODData.RenderSections)
			{
				Section.BoneMap = UnifiedMap;
				Section.bUnifiedBoneMap = true;
			}
		}

		static TUniquePtr<FSkinWeightVertexBuffer> CopySkinWeightBuffer(const FSkinWeightVertexBuffer& Source)
		{
			TUniquePtr<FSkinWeightVertexBuffer> Copy = MakeUnique<FSkinWeightVertexBuffer>(Source);
			if (Source.GetVariableBonesPerVertex())
			{
				// The raw-copy API assumes maximum influences per vertex; pad the packed source to avoid an overread.
				TArray<uint8> PaddedWeightData;
				PaddedWeightData.SetNumZeroed(Source.GetNumVertices() * Source.GetConstantInfluencesVertexStride());
				if (Source.GetDataVertexBuffer()->GetVertexDataSize() > 0)
				{
					FMemory::Memcpy(PaddedWeightData.GetData(), Source.GetDataVertexBuffer()->GetWeightData(), Source.GetDataVertexBuffer()->GetVertexDataSize());
				}

				Copy->CopySkinWeightRawDataFromBuffer(PaddedWeightData.GetData(), Source.GetNumVertices());
			}
			else
			{
				Copy->CopySkinWeightRawDataFromBuffer(Source.GetDataVertexBuffer()->GetWeightData(), Source.GetNumVertices());
			}

			if (Source.GetLookupVertexBuffer()->GetNumVertices() > 0)
			{
				// Allocate lookup storage while the weight buffer still has maximum influences per vertex.
				Copy->RebuildLookupVertexBuffer();
				uint8* LookupData = const_cast<uint8*>(Copy->GetLookupVertexBuffer()->GetLookupData());
				FMemory::Memcpy(LookupData, Source.GetLookupVertexBuffer()->GetLookupData(), Source.GetLookupVertexBuffer()->GetVertexDataSize());
			}

			if (Source.GetVariableBonesPerVertex())
			{
				// Restore the packed allocation after using the fixed-stride raw-copy API.
				Copy->GetDataVertexBuffer()->Init(Source.GetDataVertexBuffer()->GetNumBoneWeights(), Source.GetNumVertices());
				if (Source.GetDataVertexBuffer()->GetVertexDataSize() > 0)
				{
					FMemory::Memcpy(Copy->GetDataVertexBuffer()->GetWeightData(), Source.GetDataVertexBuffer()->GetWeightData(), Source.GetDataVertexBuffer()->GetVertexDataSize());
				}
			}

			Copy->SetOwnerName(Source.GetDataVertexBuffer()->GetOwnerName());
			return Copy;
		}
	}

	FUnifiedBoneMapConversionTask::FUnifiedBoneMapConversionTask()
		: Data(MakeUnique<FUnifiedBoneMapConversionData>())
	{
	}

	FUnifiedBoneMapConversionTask::~FUnifiedBoneMapConversionTask() = default;

	const UE::Tasks::FTask& FUnifiedBoneMapConversionTask::GetTask() const
	{
		return Task;
	}

	void SkeletalMeshUtils::ConvertToUnifiedBoneMap(TArrayView<TObjectPtr<USkeletalMesh>> Meshes)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassCharacters_ConvertToUnifiedBoneMap);

		TArray<FUnifiedBoneMapConversionData> MeshDatas;
		MeshDatas.Reserve(Meshes.Num());

		bool bAnyResourcesReleased = false;
		for (const TObjectPtr<USkeletalMesh>& Mesh : Meshes)
		{
			FSkeletalMeshRenderData* RenderData = Private::GetConvertibleRenderData(Mesh);
			if (!RenderData)
			{
				continue;
			}

			bAnyResourcesReleased |= Private::BeginReleaseSkinWeightResources(*RenderData);

			FUnifiedBoneMapConversionData& MeshData = MeshDatas.Emplace_GetRef();
			MeshData.Mesh.Reset(Mesh);
			MeshData.RenderData = RenderData;
			MeshData.NumMeshBones = Mesh->GetRefSkeleton().GetNum();
		}

		// Build maps between releasing resources and flushing to give the render thread time to finish.
		for (FUnifiedBoneMapConversionData& MeshData : MeshDatas)
		{
			Private::BuildUnifiedBoneMaps(MeshData);
		}

		TOptional<FSkinnedMeshComponentRecreateRenderStateContext> RecreateRenderStateContext;
		if (MeshDatas.Num() > 0)
		{
			TArray<USkinnedAsset*> ModifiedMeshes;
			ModifiedMeshes.Reserve(MeshDatas.Num());
			for (const FUnifiedBoneMapConversionData& MeshData : MeshDatas)
			{
				ModifiedMeshes.Add(MeshData.Mesh.Get());
			}

			RecreateRenderStateContext.Emplace(MakeArrayView(ModifiedMeshes));

			// The context already flushes when it detaches components.
			if (bAnyResourcesReleased && RecreateRenderStateContext->NumComponents() == 0)
			{
				FlushRenderingCommands();
			}
		}

		for (FUnifiedBoneMapConversionData& MeshData : MeshDatas)
		{
			const FSkelMeshBoneMap SharedUnifiedMap(MoveTemp(MeshData.UnifiedMap));
			for (FSkeletalMeshLODRenderData& LODData : MeshData.RenderData->LODRenderData)
			{
				Private::RemapLODSkinWeightBoneIndices(MeshData, LODData);
				Private::ApplyUnifiedBoneMap(LODData, SharedUnifiedMap);
				if (MeshData.RenderData->IsInitialized())
				{
					LODData.SkinWeightVertexBuffer.BeginInitResources();
				}
			}

			MeshData.RenderData->InitUnifiedBoneMapFromLODs();
			UE_LOGF(LogMassCharacters, Verbose, "Converted SkeletalMesh '%ls' to a unified bone map (%d unified bones, %d mesh bones)",
				*MeshData.RenderData->OwnerName.ToString(), MeshData.RenderData->GetUnifiedBoneMap().Num(), MeshData.NumMeshBones);
		}

		RecreateRenderStateContext.Reset();

		UE_LOGF(LogMassCharacters, Verbose, "Converted %d/%d SkeletalMesh assets to unified bone maps", MeshDatas.Num(), Meshes.Num());
	}

	TSharedPtr<FUnifiedBoneMapConversionTask> SkeletalMeshUtils::StartConvertToUnifiedBoneMap(USkeletalMesh* Mesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassCharacters_StartConvertToUnifiedBoneMap);

		check(IsInGameThread());

		FSkeletalMeshRenderData* RenderData = Private::GetConvertibleRenderData(Mesh);
		if (!RenderData)
		{
			return nullptr;
		}

		TSharedPtr<FUnifiedBoneMapConversionTask> Instance = MakeShareable(new FUnifiedBoneMapConversionTask());
		FUnifiedBoneMapConversionData& MeshData = *Instance->Data;
		MeshData.Mesh.Reset(Mesh);
		MeshData.RenderData = RenderData;
		MeshData.NumMeshBones = Mesh->GetRefSkeleton().GetNum();
		Private::BuildUnifiedBoneMaps(MeshData);

		Instance->Data->SkinWeightBuffers.Reserve(RenderData->LODRenderData.Num());
		for (const FSkeletalMeshLODRenderData& LODData : RenderData->LODRenderData)
		{
			Instance->Data->SkinWeightBuffers.Add(Private::CopySkinWeightBuffer(LODData.SkinWeightVertexBuffer));
		}

		// The async work here is remapping bone indices in the vertex buffers
		Instance->Task = UE::Tasks::Launch(TEXT("MassCharacters.ConvertToUnifiedBoneMap"), [Instance]()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MassCharacters_ConvertToUnifiedBoneMapAsync_Worker);

			const FUnifiedBoneMapConversionData& ConversionData = *Instance->Data;
			for (int32 LODIndex = 0; LODIndex < ConversionData.RenderData->LODRenderData.Num(); ++LODIndex)
			{
				Private::RemapLODSkinWeightBoneIndices(ConversionData, ConversionData.RenderData->LODRenderData[LODIndex], ConversionData.SkinWeightBuffers[LODIndex].Get());
			}
		});

		return Instance;
	}

	void SkeletalMeshUtils::FinalizeConvertToUnifiedBoneMap(TArrayView<TSharedPtr<FUnifiedBoneMapConversionTask>> Instances)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassCharacters_FinalizeConvertToUnifiedBoneMap);

		check(IsInGameThread());

		TArray<FUnifiedBoneMapConversionTask*> PendingInstances;
		TArray<USkinnedAsset*> ModifiedMeshes;
		PendingInstances.Reserve(Instances.Num());
		ModifiedMeshes.Reserve(Instances.Num());

		bool bAnyResourcesReleased = false;
		for (const TSharedPtr<FUnifiedBoneMapConversionTask>& Instance : Instances)
		{
			if (!Instance || !Instance->Data)
			{
				continue;
			}

			Instance->Task.Wait();

			FUnifiedBoneMapConversionData& MeshData = *Instance->Data;
			if (MeshData.RenderData->HasUnifiedBoneMap())
			{
				Instance->Data.Reset();
				continue;
			}

			if (ModifiedMeshes.Contains(Instance->Data->Mesh.Get()))
			{
				continue;
			}

			PendingInstances.Add(Instance.Get());
			ModifiedMeshes.Add(Instance->Data->Mesh.Get());

			bAnyResourcesReleased |= Private::BeginReleaseSkinWeightResources(*MeshData.RenderData);
		}

		if (PendingInstances.IsEmpty())
		{
			return;
		}

		{
			FSkinnedMeshComponentRecreateRenderStateContext RecreateRenderStateContext(MakeArrayView(ModifiedMeshes));

			// The context already flushes when it detaches components.
			if (bAnyResourcesReleased && RecreateRenderStateContext.NumComponents() == 0)
			{
				FlushRenderingCommands();
			}

			for (FUnifiedBoneMapConversionTask* Instance : PendingInstances)
			{
				FUnifiedBoneMapConversionData& MeshData = *Instance->Data;
				const FSkelMeshBoneMap SharedUnifiedMap(MoveTemp(MeshData.UnifiedMap));
				for (int32 LODIndex = 0; LODIndex < MeshData.RenderData->LODRenderData.Num(); ++LODIndex)
				{
					FSkeletalMeshLODRenderData& LODData = MeshData.RenderData->LODRenderData[LODIndex];
					Swap(LODData.SkinWeightVertexBuffer, *Instance->Data->SkinWeightBuffers[LODIndex]);
					Private::ApplyUnifiedBoneMap(LODData, SharedUnifiedMap);
					if (MeshData.RenderData->IsInitialized())
					{
						LODData.SkinWeightVertexBuffer.BeginInitResources();
					}
				}

				MeshData.RenderData->InitUnifiedBoneMapFromLODs();
				UE_LOGF(LogMassCharacters, Verbose, "Converted SkeletalMesh '%ls' to a unified bone map (%d unified bones, %d mesh bones)",
					*MeshData.RenderData->OwnerName.ToString(), MeshData.RenderData->GetUnifiedBoneMap().Num(), MeshData.NumMeshBones);
			}
		}

		for (const TSharedPtr<FUnifiedBoneMapConversionTask>& Instance : Instances)
		{
			if (Instance)
			{
				Instance->Data.Reset();
			}
		}

		UE_LOGF(LogMassCharacters, Verbose, "Converted %d/%d SkeletalMesh assets to unified bone maps asynchronously", PendingInstances.Num(), Instances.Num());
	}

	void SkeletalMeshUtils::ConvertToUnifiedBoneMapAsync(TArrayView<TObjectPtr<USkeletalMesh>> Meshes, TFunction<void()> CompletionCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassCharacters_ConvertToUnifiedBoneMapAsync);

		check(IsInGameThread());

		TArray<TSharedPtr<FUnifiedBoneMapConversionTask>> Instances;
		TArray<UE::Tasks::FTask> Tasks;
		Instances.Reserve(Meshes.Num());
		Tasks.Reserve(Meshes.Num());
		for (const TObjectPtr<USkeletalMesh>& Mesh : Meshes)
		{
			TSharedPtr<FUnifiedBoneMapConversionTask> Instance = StartConvertToUnifiedBoneMap(Mesh);
			if (Instance)
			{
				Tasks.Add(Instance->GetTask());
				Instances.Add(MoveTemp(Instance));
			}
		}

		// Wait for all of the launched tasks to complete before finalizing on the GameThread
		UE::Tasks::Launch(TEXT("MassCharacters.UnifiedBoneMapCoversionAsyncComplete"),
			[Instances = MoveTemp(Instances), CompletionCallback = MoveTemp(CompletionCallback)]() mutable
			{
				ExecuteOnGameThread(TEXT("MassCharacters.FinalizeUnifiedBoneMapConversion"),
					[Instances = MoveTemp(Instances), CompletionCallback = MoveTemp(CompletionCallback)]() mutable
					{
						FinalizeConvertToUnifiedBoneMap(Instances);
						if (CompletionCallback)
						{
							CompletionCallback();
						}
					});
			}, UE::Tasks::Prerequisites(Tasks));
	}
}
