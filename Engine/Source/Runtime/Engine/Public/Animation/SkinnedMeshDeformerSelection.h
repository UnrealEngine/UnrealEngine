// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FSceneInterface;
class FSkeletalMeshRenderData;
class UMeshDeformer;
class USkinnedAsset;
struct FMeshDeformerSet;

namespace UE::MeshDeformer
{
	/**
	 * What a skinned mesh host knows about its deformer setup. Any host (a skinned mesh component, a Scene Graph mesh entity) fills it
	 * so that every host selects the same deformer for each LOD of the same mesh.
	 */
	struct FSkinnedMeshDeformerSelectionParams
	{
		/** The mesh being deformed. No deformer is selected without it. */
		const USkinnedAsset* SkinnedAsset = nullptr;

		/** The render data the host renders with. No deformer is selected without it. */
		const FSkeletalMeshRenderData* RenderData = nullptr;

		/** The scene the host renders in, which decides the shader platform. Null means the max RHI feature level. */
		const FSceneInterface* Scene = nullptr;

		/** Used instead of the asset default deformer when bUseHostDeformer is true, even when null. */
		UMeshDeformer* HostDeformer = nullptr;
		bool bUseHostDeformer = false;

		/** Fall back to the project default deformer when no deformer is set on the host or the asset. */
		bool bAlwaysUseMeshDeformer = false;

		/** Nanite skinned meshes do not run mesh deformers. */
		bool bNaniteSkinned = false;

		/** Highest LOD that may use a deformer requested by the host or the asset. Unset means the r.MeshDeformerMaxLOD rule. */
		TOptional<int32> MaxLOD;
	};

	/**
	 * Selects the deformer of each LOD: the host or asset deformer, else the project default deformer when the host always wants one
	 * or a LOD uses unlimited bone influences on a platform that requires a deformer for them.
	 * The max LOD and the per-LOD bAllowMeshDeformer flag of the asset limit requested deformers, not required ones.
	 */
	ENGINE_API FMeshDeformerSet SelectSkinnedMeshDeformers(const FSkinnedMeshDeformerSelectionParams& InParams);
}
