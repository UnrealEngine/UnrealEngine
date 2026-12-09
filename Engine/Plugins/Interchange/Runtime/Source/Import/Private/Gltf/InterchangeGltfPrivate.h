// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

class UInterchangeBaseNodeContainer;
struct FMeshDescription;

namespace GLTF
{
	struct FAsset;
	struct FAnimation;
	struct FMesh;
	struct FNode;
	struct FSkinInfo;
}

namespace UE::Interchange
{
	struct FAnimationPayloadData;
	struct FMeshPayloadData;

	namespace Gltf::Private
	{
		static float GltfUnitConversionMultiplier = 100.f;

		// Animation related functions
		bool GetTransformAnimationPayloadData(const FString& PayLoadKey, const GLTF::FAsset& GltfAsset, FAnimationPayloadData& OutPayloadData);
		bool GetMorphTargetAnimationPayloadData(const FString& PayLoadKey, const GLTF::FAsset& GltfAsset, FAnimationPayloadData& OutPayloadData);
		void GetT0Transform(const GLTF::FAnimation& GltfAnimation, const GLTF::FNode& AnimatedNode, const TArray<int32>& ChannelIndices, FTransform& OutTransform);
		bool GetBakedAnimationTransformPayloadData(const FString& PayLoadKey, const GLTF::FAsset& GltfAsset, FAnimationPayloadData& PayloadData);
		// 

		// Mesh related functions
		int32 GetRootNodeIndex(const GLTF::FAsset& GltfAsset, const TArray<int32>& NodeIndices);

		// The material slot name for one ordinal of a mesh. A shared mesh gets MaterialSlot_<ordinal>, the
		// engine's own spelling for an ordinal-named slot, so the several glTF meshes sharing this geometry can
		// all address the same slots; an unshared mesh keeps the glTF material name, which is what every
		// existing import already produced. An unshared slot with no material falls back to the bare index
		// string FMeshFactory wrote, leaving that slot exactly as today's import leaves it.
		FString MakeMaterialSlotName(const GLTF::FAsset& GltfAsset, const GLTF::FMesh& GltfMesh, int32 SlotOrdinal);

		// OutWarningMessages receives the warnings about bone influences UE can't use in full: above the import limit (dropped) and above
		// the project's skeletal mesh build limit (kept in the source data, unused by the build).
		bool GetSkeletalMeshDescriptionForPayLoadKey(const GLTF::FAsset& GltfAsset, const FString& PayLoadKey, const FTransform& MeshGlobalTransform,
			FMeshDescription& MeshDescription, TArray<FString>* OutJointUniqueNames, TArray<FText>* OutWarningMessages = nullptr);

		bool GetStaticMeshPayloadDataForPayLoadKey(const GLTF::FAsset& GltfAsset, const FString& PayLoadKey, const FTransform& MeshGlobalTransform
		, FMeshDescription& MeshDescription);
		//

		//Process/Handle GLTF Animations:
		void HandleGLTFAnimations(UInterchangeBaseNodeContainer& NodeContainer,
			TArray<GLTF::FAnimation> Animations,
			const TArray<GLTF::FNode>& GLTFNodes,
			const TArray<GLTF::FSkinInfo>& GLTFSkins,
			const TMap<const GLTF::FNode*, FString>& GLTFNodeToInterchangeUidMap);
	}
}