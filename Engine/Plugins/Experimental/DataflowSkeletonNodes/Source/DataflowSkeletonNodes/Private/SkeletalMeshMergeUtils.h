// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"

class USkeletalMesh;
struct FDataflowNode;
struct FDataflowOutput;

namespace UE::Dataflow
{
	class FContext;
}

namespace DataflowSkeletonNodes
{
	/**
	 * Populates OutMesh's editor-side ImportedModel->LODModels by concatenating the
	 * source meshes' LODModels (sections, IndexBuffer, RequiredBones, etc).
	 *
	 * Call this AFTER FSkeletalMeshMerge::DoMerge() succeeds. The engine merge only
	 * fills LODRenderData (runtime data) and leaves ImportedModel->LODModels empty,
	 * which makes USkeletalMesh::ValidateAllLodMaterialIndexes() crash on PostLoad
	 * when the saved asset is later re-loaded by the editor.
	 *
	 * Preconditions:
	 *   - OutMesh has had FSkeletalMeshMerge::DoMerge() called successfully (so
	 *     LODInfo and Materials are populated).
	 *   - Every source mesh shares the same ref-skeleton as OutMesh (callers like
	 *     MergeMeshesUsingSkeleton enforce this via the retarget step; the BoneMap
	 *     remap is therefore unnecessary here).
	 *
	 * Limitations:
	 *   - Sections are NOT combined-by-material the way FSkeletalMeshMerge combines
	 *     them for LODRenderData. The ImportedModel may have more sections than the
	 *     render data - cosmetic in the Skeletal Mesh Editor, functionally correct.
	 *   - Morph targets, cloth, and skin weight profiles are not yet handled.
	 *
	 * Progress and problems are reported to Context on Node's Out.
	 */
	void PopulateImportedModelFromSources(UE::Dataflow::FContext& Context, const FDataflowNode* Node, const FDataflowOutput* Out, USkeletalMesh* OutMesh, const TArray<USkeletalMesh*>& Sources);
}
