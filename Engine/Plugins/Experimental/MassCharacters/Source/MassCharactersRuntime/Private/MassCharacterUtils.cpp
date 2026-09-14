// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterUtils.h"

#include "Algo/Transform.h"
#include "BoneIndices.h"
#include "MassCharacterTypes.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "RenderingThread.h"
#include "SkeletalMeshTypes.h"
#include "Templates/UniquePtr.h"

namespace UE::MassCharacters
{
	struct FUnifiedBoneMapConversionData
	{
		TObjectPtr<USkeletalMesh> Mesh;
		FSkeletalMeshRenderData* RenderData = nullptr;
		TArray<FBoneIndexType> UnifiedMap;
		TArray<uint16> MeshToUnifiedMap;
		int32 NumMeshBones = 0;
	};

	void SkeletalMeshUtils::ConvertToUnifiedBoneMap(TArrayView<TObjectPtr<USkeletalMesh>> Meshes)
	{
		TArray<FUnifiedBoneMapConversionData> MeshDatas;
		MeshDatas.Reserve(Meshes.Num());

		// Filter out any meshes that already have a unified bone map, and begin releasing SkinWeight GPU resources for modification, if necessary
		bool bAnyResourcesReleased = false;
		for (const TObjectPtr<USkeletalMesh>& Mesh : Meshes)
		{
			if (!Mesh)
			{
				continue;
			}

			FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
			if (RenderData == nullptr || RenderData->HasUnifiedBoneMap())
			{
				continue;
			}

			// All LODs need CPU access to skin weight for the conversion
			bool bHasCpuAccess = true;
			for (int32 LODIndex = 0; LODIndex < RenderData->LODRenderData.Num(); ++LODIndex)
			{
				if (!RenderData->LODRenderData[LODIndex].SkinWeightVertexBuffer.GetNeedsCPUAccess())
				{
					bHasCpuAccess = false;
					break;
				}
			}

			if (!bHasCpuAccess)
			{
				continue;
			}

			// SkinWeightVertexBuffer need to be released if it was initialized already.
			if (RenderData->IsInitialized())
			{
				bAnyResourcesReleased = true;
				for (int32 LODIndex = 0; LODIndex < RenderData->LODRenderData.Num(); ++LODIndex)
				{
					// Release existing GPU skin weight resources so we can re-upload after converting bone indices.
					RenderData->LODRenderData[LODIndex].SkinWeightVertexBuffer.BeginReleaseResources();
				}
			}

			// Create an entry but don't generate the maps yet.
			// All of the maps will be built together in a separate loop to maximize latency between the last mesh to call BeginReleaseResources above and FlushRenderingCommands below.
			FUnifiedBoneMapConversionData& MeshData = MeshDatas.Emplace_GetRef();
			MeshData.Mesh = Mesh;
			MeshData.RenderData = RenderData;
			MeshData.NumMeshBones = Mesh->GetRefSkeleton().GetNum();
		}

		// Build the maps for all meshes
		for (FUnifiedBoneMapConversionData& MeshData : MeshDatas)
		{
			// Build a single unified bone map as the sorted union of ALL section BoneMaps across ALL LODs (matching the cook pipeline's approach).
			for (int32 LODIndex = 0; LODIndex < MeshData.RenderData->LODRenderData.Num(); ++LODIndex)
			{
				for (const FSkelMeshRenderSection& Section : MeshData.RenderData->LODRenderData[LODIndex].RenderSections)
				{
					for (const FBoneIndexType BoneIndex : Section.BoneMap)
					{
						MeshData.UnifiedMap.AddUnique(BoneIndex);
					}
				}
			}

			MeshData.UnifiedMap.Sort();

			// Build a reverse map of bone indices to their indices in the unified map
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

		// Tear down render state for any component actively using any of these meshes
		TOptional<FSkinnedMeshComponentRecreateRenderStateContext> RecreateRenderStateContext;
		if (MeshDatas.Num() > 0)
		{
			//TODO store conversion data in SoA to avoid copy?
			TArray<USkinnedAsset*> ModifiedMeshes;
			ModifiedMeshes.Reserve(MeshDatas.Num());
			Algo::Transform(MeshDatas, ModifiedMeshes, &FUnifiedBoneMapConversionData::Mesh);

			RecreateRenderStateContext.Emplace(MakeArrayView(ModifiedMeshes));
		}

		// Flush rendering commands if we released any SkinWeight buffers just before modifying and re-uploading them.
		// NOTE: FSkinnedMeshComponentRecreateRenderStateContext will call FlushRenderingCommands internally if any components are found. Skip this one if that happened
		if (bAnyResourcesReleased && (!RecreateRenderStateContext.IsSet() || (RecreateRenderStateContext->NumComponents() == 0)))
		{
			FlushRenderingCommands();
		}

		// Remap vertex bone weight indices for all sections in all LODs, upload our new data to the GPU.
		TArray<uint16> Remap;
		for (FUnifiedBoneMapConversionData& MeshData : MeshDatas)
		{
			for (int32 LODIndex = 0; LODIndex < MeshData.RenderData->LODRenderData.Num(); ++LODIndex)
			{
				FSkeletalMeshLODRenderData& LODData = MeshData.RenderData->LODRenderData[LODIndex];
				TArray<FSkelMeshRenderSection>& Sections = LODData.RenderSections;
				FSkinWeightVertexBuffer& SkinWeights = LODData.SkinWeightVertexBuffer;

				for (int32 SectionIdx = 0; SectionIdx < Sections.Num(); ++SectionIdx)
				{
					FSkelMeshRenderSection& Section = Sections[SectionIdx];
					const TArray<FBoneIndexType>& OldBoneMap = Section.BoneMap;

					// Build section-local -> unified remapping via the section's BoneMap.
					Remap.Reset(OldBoneMap.Num());
					Remap.AddUninitialized(OldBoneMap.Num());
					for (int32 LocalIdx = 0; LocalIdx < OldBoneMap.Num(); ++LocalIdx)
					{
						const FBoneIndexType MeshBone = OldBoneMap[LocalIdx];
						Remap[LocalIdx] = (MeshBone < MeshData.NumMeshBones) ? MeshData.MeshToUnifiedMap[MeshBone] : 0;
					}

					// Remap vertex bone indices from section-local to unified.
					const uint32 BaseVertex = Section.BaseVertexIndex;
					const uint32 NumVerts = Section.NumVertices;
					const uint32 MaxInfluences = Section.MaxBoneInfluences;
					for (uint32 VertIdx = 0; VertIdx < NumVerts; ++VertIdx)
					{
						const uint32 GlobalVertIdx = BaseVertex + VertIdx;
						for (uint32 Inf = 0; Inf < MaxInfluences; ++Inf)
						{
							//TODO Assumes indiecs will fit into the buffer, which may be a problem when 16-bit indices are disabled. Warn/skip meshes where this will cause problems
							const uint32 LocalBone = SkinWeights.GetBoneIndex(GlobalVertIdx, Inf);
							if (LocalBone < static_cast<uint32>(Remap.Num()))
							{
								SkinWeights.SetBoneIndex(GlobalVertIdx, Inf, Remap[LocalBone]);
							}
						}
					}

					// Replace section's BoneMap with the unified map.
					Section.BoneMap = MeshData.UnifiedMap;
					Section.bUnifiedBoneMap = true;
				}

				// Point LOD's unified bone map view at first section's BoneMap (owns the data).
				if (Sections.Num() > 0)
				{
					LODData.UnifiedBoneMap = Sections[0].BoneMap;
				}

				// Re-upload the modified skin weight data to the GPU.
				if (MeshData.RenderData->IsInitialized())
				{
					SkinWeights.BeginInitResources();
				}
			}

			MeshData.RenderData->InitUnifiedBoneMapFromLODs();

			UE_LOGF(LogMassCharacters, Verbose, "Converted SkeletalMesh '%ls' to a unified bone map (%d unified bones, %d mesh bones)",
				*MeshData.RenderData->OwnerName.ToString(), MeshData.RenderData->GetUnifiedBoneMap().Num(), MeshData.NumMeshBones);
		}

		// Recreate render state for all components using these meshes
		RecreateRenderStateContext.Reset();

		UE_LOGF(LogMassCharacters, Verbose, "Converted %d/%d SkeletalMesh assets to unified bone maps", MeshDatas.Num(), Meshes.Num());
	}
}