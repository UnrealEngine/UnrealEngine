// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HeadMeshFromRenderData.h"
#include "TextureSynthesisTypes.h"
#include "UObject/NameTypes.h"

#define UE_API TEXTURESYNTHESISEDITOR_API

class USkeletalMesh;

namespace UE::TextureSynthesis
{
/**
 * Copies the head section of a face skeletal mesh into a triangle soup (FHeadMesh of TextureSynthesisTypes.h), the
 * input of FTextureModel::SetHeadMesh and UpdateHeadMesh through FHeadMesh::GetView.
 *
 * Reads the imported model of LOD 0 (USkeletalMesh::GetImportedModel()->LODModels[0]): every section whose material
 * slot has the given name, its part of the LOD index buffer, and per soft vertex the position and UVs[0]. It does not
 * read the mesh description: the sculpt tool (MetaHumanSkeletalMeshEditTool) writes the positions into the imported model and the render data
 * while it edits, and leaves the mesh description at the state of the last mesh generation. It does not read the
 * normals of the imported model: they depend on the state of the asset (the sculpt tool and the engine build compute
 * them by different rules), and the texture model computes its own normals from the positions. No transform is
 * applied. Each array holds three entries per triangle, in the corner order of the index buffer; positions are
 * mesh-local centimeters in the reference pose, UVs are UV channel 0 (image row y increases with V).
 *
 * Editor only, game thread, because the imported model is editor-only data and the sculpt tool writes it on the game
 * thread.
 *
 * @param FaceMesh              The face mesh, for example a character's copy of a face archetype mesh.
 * @param HeadMaterialSlotName  Slot name of the head section. NAME_None means GetDefaultHeadMaterialSlotName().
 *                              The name is compared with MaterialSlotName and then with ImportedMaterialSlotName.
 * @param Out                   Reset, then filled. Empty on failure.
 * @param OutError              Reason of a failure: no mesh, no imported LOD 0, no or an ambiguous slot of that name,
 *                              no section with that slot, no triangles, no UV channel, an index out of range, or a
 *                              value that is not finite.
 * @return true on success.
 */
UE_API bool MakeHeadMeshFromSkeletalMesh(const USkeletalMesh* FaceMesh, FName HeadMaterialSlotName, FHeadMesh& Out,
	FString& OutError);
}

#undef UE_API
