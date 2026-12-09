// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// HEADER_UNIT_SKIP - Deprecated

#include "BoneIndices.h"
#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "OutfitAssetUtility.h is deprecated, the render data merge functions moved to UE::Chaos::DeformableAssetBase in the ChaosDeformableBaseEngine module (DeformableRenderDataMerge.h).")

struct FReferenceSkeleton;
struct FMeshBoneInfo;
struct FSkinWeightInfo;
struct FSkelMeshRenderSection;
struct FMeshToMeshVertData;
struct FClothBufferIndexMapping;
class FMultiSizeIndexContainer;
class FPositionVertexBuffer;
class FStaticMeshVertexBuffer;
struct FStaticMeshVertexBuffers;
class FSkinWeightVertexBuffer;
class FSkeletalMeshVertexClothBuffer;

namespace UE::Chaos::OutfitAsset
{
	// Merge bone to a new skeleton and return its new index in the new skeleton
	UE_DEPRECATED(6.0, "No longer used, use UE::Chaos::DeformableAssetBase::MergeSkeletons instead.")
	CHAOSOUTFITASSETENGINE_API int32 MergeBoneToSkeleton(const int32 BoneIndex, const FReferenceSkeleton& InSkeleton, FReferenceSkeleton& InOutSkeleton);

	UE_DEPRECATED(6.0, "No longer used.")
	CHAOSOUTFITASSETENGINE_API TArray<int32> GetChildren(const TArray<FMeshBoneInfo>& MeshBoneInfos, const int32 ParentIndex);

	UE_DEPRECATED(6.0, "No longer used.")
	CHAOSOUTFITASSETENGINE_API void LogHierarchy(const TArray<FMeshBoneInfo>& MeshBoneInfos, const int32 ParentIndex = INDEX_NONE, int32 Indent = 0);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::MergeSkeletons instead.")
	CHAOSOUTFITASSETENGINE_API void MergeSkeletons(const FReferenceSkeleton& InSkeleton, FReferenceSkeleton& InOutSkeleton, TArray<int32>& OutBoneMap);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetIndices instead.")
	CHAOSOUTFITASSETENGINE_API TArray<uint32> GetIndices(const FMultiSizeIndexContainer& MultiSizeIndexContainer, int32 VertexOffset = 0);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetPositions instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FVector3f> GetPositions(const FPositionVertexBuffer& PositionVertexBuffer);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetTangents instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FVector4f> GetTangents(const FStaticMeshVertexBuffer& StaticMeshVertexBuffer, int Axis);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetVertexUVs instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FVector2f> GetVertexUVs(const FStaticMeshVertexBuffer& StaticMeshVertexBuffer, const uint32 MaxTexCoords);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetSkinWeights instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FSkinWeightInfo> GetSkinWeights(const FSkinWeightVertexBuffer& SkinWeightVertexBuffer, const bool bUse16BitBoneWeight);

	UE_DEPRECATED(6.0, "Skin weight bone indices are local to their render section's BoneMap and must not be remapped, use UE::Chaos::DeformableAssetBase::GetSkinWeights instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FSkinWeightInfo> GetSkinWeights(const FSkinWeightVertexBuffer& SkinWeightVertexBuffer, const bool bUse16BitBoneWeight, const TArray<int32>* const BoneMap);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetVertexColors instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FColor> GetVertexColors(const FStaticMeshVertexBuffers& StaticMeshVertexBuffers);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetClothMappingData instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FMeshToMeshVertData> GetClothMappingData(const TArray<FSkelMeshRenderSection>& RenderSections, const TArray<FGuid>* AssetGuids = nullptr);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::GetClothBufferIndexMappings instead.")
	CHAOSOUTFITASSETENGINE_API TArray<FClothBufferIndexMapping> GetClothBufferIndexMappings(
		const FSkeletalMeshVertexClothBuffer& ClothVertexBuffer,
		const TArray<FSkelMeshRenderSection>& RenderSections,
		const int32 VertexOffset = 0,
		const TArray<FGuid>* AssetGuids = nullptr);

	UE_DEPRECATED(6.0, "Use UE::Chaos::DeformableAssetBase::MergeBones instead.")
	CHAOSOUTFITASSETENGINE_API void MergeBones(const FReferenceSkeleton& ReferenceSkeleton, const TArray<int32>& BoneMap, const TArray<FBoneIndexType>& BoneIndices, TArray<FBoneIndexType>& OutBoneIndices);

}  // namespace UE::Chaos::OutfitAsset
