// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/Common.h>
#include <rig/RigGeometry.h>
#include <nrr/VertexWeights.h>
#include <carbon/io/JsonIO.h>
#include <nls/geometry/SnapConfig.h>

#include <map>
#include <string>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)


/**
* load in a set of neck falloff masks from neckFalloffMaskJsonFilenameh json file, for the supplied (head) rigGeometry, and return as a vector of pts to VertexWeights for each lod
* @param[in] neckFalloffMaskJson: the json element containing the falloff mask for each lod, and each vertex for each lod
* @param[in] rigGeometry: the rig geometry for the head rig
* @param[in] neckBodySnapConfig: the neck seam snap configs, which pick the head mesh of each lod as UpdateHeadMeshSkinningWeightsFromBody does (HeadMeshIndexForSkinningWeightUpdate)
* @param[out] headVertexSkinningWeightsMasks: on completion contains a vector of ptrs to VertexWeights for each lod. The weights are the amount of weight per vertex (0-1) which should be applied to the 
* body skinning weights
* @returns true if successfully loaded, false otherwise
*/
template <class T>
bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<T>& rigGeometry,
    const std::map<std::string, std::pair<int, SnapConfig<T>>>& neckBodySnapConfig, std::vector<std::shared_ptr<VertexWeights<T>>>& headVertexSkinningWeightsMasks);

/**
* The previous form, kept for existing callers (e.g. titan_apps' generate_skinning_weights): the head mesh of each lod is head_lod<n>_mesh, otherwise mesh 0,
* and every lod must have a mask. Use the overload with the snap configs for rigs with a fallback head mesh (e.g. head_mesh), so that the masks match the meshes
* UpdateHeadMeshSkinningWeightsFromBody updates.
*/
template <class T>
bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<T>& rigGeometry, std::vector<std::shared_ptr<VertexWeights<T>>>& headVertexSkinningWeightsMasks);


CARBON_NAMESPACE_END(TITAN_NAMESPACE)
