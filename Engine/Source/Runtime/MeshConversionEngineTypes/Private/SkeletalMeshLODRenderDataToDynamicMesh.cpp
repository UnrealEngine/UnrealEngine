// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshLODRenderDataToDynamicMesh.h"
#include "SkeletalMeshLODRenderDataMeshAdapter.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightProfile.h"
#include "Animation/MorphTarget.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshAttributes.h"
#include "DynamicMesh/DynamicBoneAttribute.h"
#include "ReferenceSkeleton.h"

using namespace UE::Geometry;

namespace UE::Geometry::SkeletalMeshLODRenderDataToDynamicMeshLocals
{
	// Morph target names and the list of skin weight profiles live on the USkeletalMesh, outside its RenderData
	struct FMeshAssetData
	{
		TConstArrayView<FName> MorphTargetNames;
		TConstArrayView<FSkinWeightProfileInfo> SkinWeightProfiles;
	};
}

static bool ConvertLODRenderData(
	const FSkeletalMeshLODRenderData* SkeletalMeshResources,
	const FReferenceSkeleton& RefSkeleton,
	const SkeletalMeshLODRenderDataToDynamicMeshLocals::FMeshAssetData& AssetData,
	const FSkeletalMeshLODRenderDataToDynamicMesh::ConversionOptions& Options,
	FDynamicMesh3& OutputMesh,
	bool bHasVertexColors,
	TFunctionRef<FColor(int32)> GetVertexColorFromLODVertexIndex)
{
	if (!ensureMsgf(SkeletalMeshResources && SkeletalMeshResources->StaticVertexBuffers.StaticMeshVertexBuffer.GetAllowCPUAccess(), TEXT("bAllowCPUAccess must be set to true for SkeletalMesh before calling FSkeletalMeshLODRenderDataToDynamicMesh::Convert(), otherwise the mesh geometry data isn't accessible!")))
	{
		return false;
	}

	FSkeletalMeshLODRenderDataMeshAdapter Adapter(SkeletalMeshResources);

	Adapter.SetBuildScale(Options.BuildScale, false);

	OutputMesh = FDynamicMesh3();
	OutputMesh.EnableTriangleGroups();
	const bool bWantMorphTargets = Options.bWantMorphTargets && !AssetData.MorphTargetNames.IsEmpty();
	const bool bWantSkinWeightProfiles = Options.bWantSkinWeights && Options.bWantSkinWeightProfiles && !AssetData.SkinWeightProfiles.IsEmpty();
	if (Options.bWantNormals || Options.bWantTangents || Options.bWantUVs || Options.bWantVertexColors || Options.bWantMaterialIDs || bWantMorphTargets || bWantSkinWeightProfiles)
	{
		OutputMesh.EnableAttributes();
	}

	// map from FSkeletalMeshLODRenderData triangle ID to DynamicMesh TID
	TArray<int32> ToDstTriID;

	/**
	* map from DynamicMesh vertex Id to FSkeletalMeshLODRenderData vertex id.
	* NB: due to vertex splitting, multiple DynamicMesh vertex ids
	* may map to the same FSkeletalMeshLODRenderData vertex id.
	*  ( a vertex split is a result of reconciling non-manifold MeshDescription vertex )
	*/
	TArray<int32> ToSrcVID;

	// Copy vertices. LODMesh is dense so this should be 1-1
	int32 SrcVertexCount = Adapter.VertexCount();
	ToSrcVID.SetNumUninitialized(SrcVertexCount);
	for (int32 SrcVertID = 0; SrcVertID < SrcVertexCount; ++SrcVertID)
	{
		FVector3d Position = Adapter.GetVertex(SrcVertID);
		int32 DstVertID = OutputMesh.AppendVertex(Position);
		ToSrcVID[DstVertID] = SrcVertID;

		if (DstVertID != SrcVertID)
		{
			// should only happen in the source mesh is missing vertices. 
			OutputMesh.Clear();
			ensure(false);
			return false;
		}
	}

	// Copy triangles. LODMesh is dense so this should be 1-1 unless there is a duplicate tri or non-manifold edge 
	int32 SrcTriangleCount = Adapter.TriangleCount();
	ToDstTriID.Init(FDynamicMesh3::InvalidID, SrcTriangleCount);
	for (int32 SrcTriID = 0; SrcTriID < SrcTriangleCount; ++SrcTriID)
	{
		FIndex3i Tri = Adapter.GetTriangle(SrcTriID);
		int32 DstTriID = OutputMesh.AppendTriangle(Tri.A, Tri.B, Tri.C);

		if (DstTriID == FDynamicMesh3::DuplicateTriangleID || DstTriID == FDynamicMesh3::InvalidID)
		{
			continue;
		}

		// split verts on the non-manifold edge(s)
		if (DstTriID == FDynamicMesh3::NonManifoldID)
		{
			int e01 = OutputMesh.FindEdge(Tri[0], Tri[1]);
			int e12 = OutputMesh.FindEdge(Tri[1], Tri[2]);
			int e20 = OutputMesh.FindEdge(Tri[2], Tri[0]);

			// determine which verts need to be duplicated
			bool bToSplit[3] = { false, false, false };
			if (e01 != FDynamicMesh3::InvalidID && OutputMesh.IsBoundaryEdge(e01) == false)
			{
				bToSplit[0] = true;
				bToSplit[1] = true;
			}
			if (e12 != FDynamicMesh3::InvalidID && OutputMesh.IsBoundaryEdge(e12) == false)
			{
				bToSplit[1] = true;
				bToSplit[2] = true;
			}
			if (e20 != FDynamicMesh3::InvalidID && OutputMesh.IsBoundaryEdge(e20) == false)
			{
				bToSplit[2] = true;
				bToSplit[0] = true;
			}
			for (int32 i = 0; i < 3; ++i)
			{
				if (bToSplit[i])
				{
					const int32 SrcVID = Tri[i];
					const FVector3d Position = Adapter.GetVertex(SrcVID);
					const int32 NewDstVertIdx = OutputMesh.AppendVertex(Position);
					Tri[i] = NewDstVertIdx;
					ToSrcVID.SetNumUninitialized(NewDstVertIdx + 1);
					ToSrcVID[NewDstVertIdx] = SrcVID;
				}
			}

			DstTriID = OutputMesh.AppendTriangle(Tri[0], Tri[1], Tri[2]);
		}

		ToDstTriID[SrcTriID] = DstTriID;

	}

	// transfer sections to PolyGroups and MaterialIDs
	FDynamicMeshMaterialAttribute* MaterialIDs = nullptr;
	if (Options.bWantMaterialIDs)
	{
		OutputMesh.Attributes()->EnableMaterialID();
		MaterialIDs = OutputMesh.Attributes()->GetMaterialID();
	}
	for (int32 SectionIdx = 0; SectionIdx < SkeletalMeshResources->RenderSections.Num(); ++SectionIdx)
	{
		const FSkelMeshRenderSection& Section = SkeletalMeshResources->RenderSections[SectionIdx];
		for (uint32 TriIdx = 0; TriIdx < Section.NumTriangles; ++TriIdx)
		{
			int32 SrcTriangleID = (int32)(Section.BaseIndex / 3 + TriIdx);
			int32 DstTriID = ToDstTriID[SrcTriangleID];
			if (DstTriID != FDynamicMesh3::InvalidID)
			{
				OutputMesh.SetTriangleGroup(DstTriID, SectionIdx);
				if (MaterialIDs != nullptr)
				{
					int32 MaterialIndex = (int32)Section.MaterialIndex;
					MaterialIDs->SetValue(DstTriID, MaterialIndex);
				}
			}
		}
	}

	// Helper to copy a per-vertex attribute to an overlay
	auto CopyPerVertexOverlay = [SrcTriangleCount, &ToSrcVID, &ToDstTriID, &OutputMesh](auto* Overlay, auto GetElement)
		{
			const int32 DstVertexCount = ToSrcVID.Num();
			for (int32 DstVertID = 0; DstVertID < DstVertexCount; ++DstVertID)
			{
				const int32 SrcVID = ToSrcVID[DstVertID];
				auto Element = GetElement(SrcVID);
				int32 ElemID = Overlay->AppendElement(Element);
				check(ElemID == DstVertID);
			}

			for (int32 SrcTriID = 0; SrcTriID < SrcTriangleCount; ++SrcTriID)
			{
				const int32 DstTriID = ToDstTriID[SrcTriID];
				if (DstTriID != FDynamicMesh3::InvalidID)
				{
					FIndex3i Tri = OutputMesh.GetTriangle(DstTriID);
					Overlay->SetTriangle(DstTriID, FIndex3i(Tri.A, Tri.B, Tri.C));
				}
			}
		};

	// copy overlay normals
	if (Adapter.HasNormals() && Options.bWantNormals)
	{
		FDynamicMeshNormalOverlay* Normals = OutputMesh.Attributes()->PrimaryNormals();
		if (Normals != nullptr)
		{
			CopyPerVertexOverlay(Normals, [&](int32 SrcVID)->FVector3f { return Adapter.GetNormal(SrcVID); });
		}
	}

	// copy overlay tangents
	if (Adapter.HasNormals() && Options.bWantTangents)
	{
		OutputMesh.Attributes()->EnableTangents();
		FDynamicMeshNormalOverlay* TangentsX = OutputMesh.Attributes()->PrimaryTangents();
		if (TangentsX != nullptr)
		{
			CopyPerVertexOverlay(TangentsX, [&](int32 SrcVID)->FVector3f { return Adapter.GetTangentX(SrcVID); });
		}

		FDynamicMeshNormalOverlay* TangentsY = OutputMesh.Attributes()->PrimaryBiTangents();
		if (TangentsY != nullptr)
		{
			CopyPerVertexOverlay(TangentsY, [&](int32 SrcVID)->FVector3f { return Adapter.GetTangentY(SrcVID); });
		}
	}

	// copy UV layers
	if (Adapter.HasUVs() && Options.bWantUVs)
	{
		int32 NumUVLayers = Adapter.NumUVLayers();
		if (NumUVLayers > 0)
		{
			OutputMesh.Attributes()->SetNumUVLayers(NumUVLayers);
			for (int32 UVLayerIndex = 0; UVLayerIndex < NumUVLayers; ++UVLayerIndex)
			{
				FDynamicMeshUVOverlay* UVOverlay = OutputMesh.Attributes()->GetUVLayer(UVLayerIndex);
				CopyPerVertexOverlay(UVOverlay, [&](int32 SrcVID)->FVector2f { return Adapter.GetUV(SrcVID, UVLayerIndex); });
			}
		}
	}

	// copy overlay colors
	if (bHasVertexColors && Options.bWantVertexColors)
	{
		OutputMesh.Attributes()->EnablePrimaryColors();
		FDynamicMeshColorOverlay* Colors = OutputMesh.Attributes()->PrimaryColors();

		CopyPerVertexOverlay(Colors, [&](int32 SrcVID)->FVector4f { return GetVertexColorFromLODVertexIndex(SrcVID).ReinterpretAsLinear(); });
	}

	// copy skin weights
	if (Adapter.HasSkinWeights() && Options.bWantSkinWeights)
	{
		auto CopyPerVertexSkinWeights = [&ToSrcVID, &OutputMesh, &Adapter](FDynamicMeshVertexSkinWeightsAttribute* Overlay)
		{
			const int32 DstVertexCount = ToSrcVID.Num();
			for (int32 DstVertID = 0; DstVertID < DstVertexCount; ++DstVertID)
			{
				const int32 SrcVID = ToSrcVID[DstVertID];
				const FSkinWeightInfo WeightInfo = Adapter.GetSkinWeightInfo(SrcVID);;
				const UE::AnimationCore::FBoneWeights Weights = UE::AnimationCore::FBoneWeights::Create(WeightInfo.InfluenceBones, WeightInfo.InfluenceWeights);
				Overlay->SetValue(DstVertID, Weights);
			}
		};

		
		FDynamicMeshVertexSkinWeightsAttribute* SkinAttribute = new FDynamicMeshVertexSkinWeightsAttribute(&OutputMesh);

		CopyPerVertexSkinWeights(SkinAttribute);
		
		SkinAttribute->SetName(FSkeletalMeshAttributes::DefaultSkinWeightProfileName);

		OutputMesh.Attributes()->AttachSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName, SkinAttribute);

		// populate bones attribute
		const int32 NumBones = RefSkeleton.GetRawBoneNum();
		if (NumBones)
		{
			OutputMesh.Attributes()->EnableBones(NumBones);
			FDynamicMeshBoneNameAttribute* BoneNameAttrib = OutputMesh.Attributes()->GetBoneNames();
			FDynamicMeshBoneParentIndexAttribute* BoneParentIndices = OutputMesh.Attributes()->GetBoneParentIndices();
			FDynamicMeshBonePoseAttribute* BonePoses = OutputMesh.Attributes()->GetBonePoses();
			FDynamicMeshBoneColorAttribute* BoneColors = OutputMesh.Attributes()->GetBoneColors();

			for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
			{
				BoneNameAttrib->SetValue(BoneIdx, RefSkeleton.GetRawRefBoneInfo()[BoneIdx].Name);
				BoneParentIndices->SetValue(BoneIdx, RefSkeleton.GetRawRefBoneInfo()[BoneIdx].ParentIndex);
				BonePoses->SetValue(BoneIdx, RefSkeleton.GetRawRefBonePose()[BoneIdx]);
				BoneColors->SetValue(BoneIdx, FVector4f::One());
			}
		}
	}

	// copy skin weight profiles
	// Skip them if a profile was applied into the base buffer at runtime. Other profiles fall back to the original base weights.
	if (Adapter.HasSkinWeights() && bWantSkinWeightProfiles && !SkeletalMeshResources->SkinWeightProfilesData.IsStaticOverridden())
	{
		// Profile overrides are packed with the base buffer's bone index and weight sizes
		const FSkinWeightVertexBuffer& BaseBuffer = SkeletalMeshResources->SkinWeightVertexBuffer;
		const uint32 BoneIndexByteSize = BaseBuffer.Use16BitBoneIndex() ? sizeof(FBoneIndex16) : sizeof(FBoneIndex8);
		const uint32 BoneWeightByteSize = BaseBuffer.Use16BitBoneWeight() ? sizeof(uint16) : sizeof(uint8);

		TArray<const FSkelMeshRenderSection*> SrcVertexSections;
		SrcVertexSections.Init(nullptr, SrcVertexCount);
		for (const FSkelMeshRenderSection& Section : SkeletalMeshResources->RenderSections)
		{
			for (uint32 SectionVertex = 0; SectionVertex < Section.NumVertices; ++SectionVertex)
			{
				const int32 SrcVID = static_cast<int32>(Section.BaseVertexIndex + SectionVertex);
				if (SrcVertexSections.IsValidIndex(SrcVID))
				{
					SrcVertexSections[SrcVID] = &Section;
				}
			}
		}

		for (const FSkinWeightProfileInfo& ProfileInfo : AssetData.SkinWeightProfiles)
		{
			// Skip profiles named None or Default (in any case). A "Default" profile would replace the base weights.
			if (!FSkeletalMeshAttributes::IsValidSkinWeightProfileName(ProfileInfo.Name))
			{
				continue;
			}

			const FRuntimeSkinWeightProfileData* ProfileData = SkeletalMeshResources->SkinWeightProfilesData.GetOverrideData(ProfileInfo.Name);
			if (!ProfileData || ProfileData->NumWeightsPerVertex == 0)
			{
				continue;
			}

			// Skip stale profile data packed for a different bone index size
			if (ProfileData->BoneIDs.Num() * BoneWeightByteSize != ProfileData->BoneWeights.Num() * BoneIndexByteSize)
			{
				continue;
			}

			const uint32 NumWeightsPerVertex = ProfileData->NumWeightsPerVertex;
			const int32 NumInfluences = FMath::Min<int32>(NumWeightsPerVertex, MAX_TOTAL_INFLUENCES);

			FDynamicMeshVertexSkinWeightsAttribute* ProfileAttribute = new FDynamicMeshVertexSkinWeightsAttribute(&OutputMesh);
			for (int32 DstVID = 0; DstVID < ToSrcVID.Num(); ++DstVID)
			{
				const int32 SrcVID = ToSrcVID[DstVID];
				const uint32* InfluenceOffset = ProfileData->VertexIndexToInfluenceOffset.Find(static_cast<uint32>(SrcVID));
				const uint32 FirstInfluence = InfluenceOffset ? *InfluenceOffset * NumWeightsPerVertex : 0;
				const FSkelMeshRenderSection* Section = SrcVertexSections[SrcVID];
				const bool bHasOverride = InfluenceOffset && Section
					&& (static_cast<int64>(FirstInfluence) + NumWeightsPerVertex) * BoneWeightByteSize <= ProfileData->BoneWeights.Num();

				FSkinWeightInfo WeightInfo = {};
				if (bHasOverride)
				{
					for (int32 InfluenceIndex = 0; InfluenceIndex < NumInfluences; ++InfluenceIndex)
					{
						const uint8* BoneID = &ProfileData->BoneIDs[(FirstInfluence + InfluenceIndex) * BoneIndexByteSize];
						const uint8* BoneWeight = &ProfileData->BoneWeights[(FirstInfluence + InfluenceIndex) * BoneWeightByteSize];

						FBoneIndexType SectionBoneIndex = 0;
						if (BoneIndexByteSize == sizeof(FBoneIndexType))
						{
							FMemory::Memcpy(&SectionBoneIndex, BoneID, sizeof(FBoneIndexType));
						}
						else
						{
							SectionBoneIndex = *BoneID;
						}

						uint16 Weight = 0;
						if (BoneWeightByteSize == sizeof(uint16))
						{
							FMemory::Memcpy(&Weight, BoneWeight, sizeof(uint16));
						}
						else
						{
							// Expand 8-bit weights the same way FSkinWeightVertexBuffer reads them
							Weight = static_cast<uint16>((*BoneWeight << 8) | *BoneWeight);
						}

						if (Section->BoneMap.IsValidIndex(SectionBoneIndex))
						{
							WeightInfo.InfluenceBones[InfluenceIndex] = Section->BoneMap[SectionBoneIndex];
							WeightInfo.InfluenceWeights[InfluenceIndex] = Weight;
						}
					}
				}
				else
				{
					WeightInfo = Adapter.GetSkinWeightInfo(SrcVID);
				}
				ProfileAttribute->SetValue(DstVID, UE::AnimationCore::FBoneWeights::Create(WeightInfo.InfluenceBones, WeightInfo.InfluenceWeights));
			}

			ProfileAttribute->SetName(ProfileInfo.Name);
			OutputMesh.Attributes()->AttachSkinWeightsAttribute(ProfileInfo.Name, ProfileAttribute);
		}
	}

	// copy morph targets
	if (bWantMorphTargets)
	{
		const FVector3f BuildScale(Options.BuildScale);
		TArray<FVector3f> SrcDeltas;
		for (int32 MorphIndex = 0; MorphIndex < AssetData.MorphTargetNames.Num(); ++MorphIndex)
		{
			const FName MorphName = AssetData.MorphTargetNames[MorphIndex];
			if (MorphName == NAME_None || !SkeletalMeshResources->HasMorphTargetData(MorphIndex))
			{
				continue;
			}

			// Cooked builds keep CPU deltas only when CPU access is enabled; Convert runs on the game thread before stream-out advances PendingFirstLODIdx.
			FMorphTargetDeltaIterator DeltaIterator = SkeletalMeshResources->GetMorphTargetDeltaIterator(MorphIndex);
			if (DeltaIterator.AtEnd())
			{
				continue;
			}

			SrcDeltas.Init(FVector3f::ZeroVector, SrcVertexCount);
			for (; !DeltaIterator.AtEnd(); ++DeltaIterator)
			{
				if (DeltaIterator->SourceIdx < static_cast<uint32>(SrcVertexCount))
				{
					SrcDeltas[DeltaIterator->SourceIdx] = BuildScale * DeltaIterator->PositionDelta;
				}
			}

			FDynamicMeshMorphTargetAttribute* MorphTargetAttribute = new FDynamicMeshMorphTargetAttribute(&OutputMesh);
			for (int32 DstVID = 0; DstVID < ToSrcVID.Num(); ++DstVID)
			{
				MorphTargetAttribute->SetValue(DstVID, SrcDeltas[ToSrcVID[DstVID]]);
			}
			OutputMesh.Attributes()->AttachMorphTargetAttribute(MorphName, MorphTargetAttribute);
		}
	}


	return true;
}


bool FSkeletalMeshLODRenderDataToDynamicMesh::Convert(
	const FSkeletalMeshLODRenderData* SkeletalMeshResources,
	const FReferenceSkeleton& RefSkeleton,
	const ConversionOptions& Options,
	FDynamicMesh3& OutputMesh,
	bool bHasVertexColors,
	TFunctionRef<FColor(int32)> GetVertexColorFromLODVertexIndex)
{
	return ConvertLODRenderData(SkeletalMeshResources, RefSkeleton, {}, Options, OutputMesh, bHasVertexColors, GetVertexColorFromLODVertexIndex);
}


bool FSkeletalMeshLODRenderDataToDynamicMesh::Convert(
	const FSkeletalMeshLODRenderData* SkeletalMeshResources,
	const FReferenceSkeleton& RefSkeleton,
	const ConversionOptions& Options,
	FDynamicMesh3& OutputMesh)
{
	bool bHasVertexColors = SkeletalMeshResources && SkeletalMeshResources->StaticVertexBuffers.ColorVertexBuffer.GetAllowCPUAccess();
	return Convert(SkeletalMeshResources, RefSkeleton, Options, OutputMesh, bHasVertexColors,
		[SkeletalMeshResources](int32 VID)
		{
			return SkeletalMeshResources->StaticVertexBuffers.ColorVertexBuffer.VertexColor(VID);
		});
}


bool FSkeletalMeshLODRenderDataToDynamicMesh::Convert(
	const USkeletalMesh* SkeletalMesh,
	int32 LODIndex,
	const ConversionOptions& Options,
	FDynamicMesh3& OutputMesh)
{
	const FSkeletalMeshRenderData* RenderData = SkeletalMesh ? SkeletalMesh->GetResourceForRendering() : nullptr;
	if (!RenderData || !RenderData->LODRenderData.IsValidIndex(LODIndex))
	{
		return false;
	}
	// Reject LODs that are not resident. An in-flight stream-in can write or release their buffers.
	if (LODIndex < RenderData->CurrentFirstLODIdx)
	{
		return false;
	}
	const FSkeletalMeshLODRenderData& LODRenderData = RenderData->LODRenderData[LODIndex];

	SkeletalMeshLODRenderDataToDynamicMeshLocals::FMeshAssetData AssetData;
	// Callers pass an up-to-date RenderData whose morph slots match GetMorphTargetNames() 1:1.
	AssetData.MorphTargetNames = SkeletalMesh->GetMorphTargetNames();
	AssetData.SkinWeightProfiles = SkeletalMesh->GetSkinWeightProfiles();

	const bool bHasVertexColors = LODRenderData.StaticVertexBuffers.ColorVertexBuffer.GetAllowCPUAccess();
	return ConvertLODRenderData(&LODRenderData, SkeletalMesh->GetRefSkeleton(), AssetData, Options, OutputMesh, bHasVertexColors,
		[&LODRenderData](int32 VID)
		{
			return LODRenderData.StaticVertexBuffers.ColorVertexBuffer.VertexColor(VID);
		});
}
