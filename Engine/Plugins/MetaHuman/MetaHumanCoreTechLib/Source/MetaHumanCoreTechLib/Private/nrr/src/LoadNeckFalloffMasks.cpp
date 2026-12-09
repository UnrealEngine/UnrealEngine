// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <carbon/io/Utils.h>
#include <nrr/LoadNeckFalloffMasks.h>
#include <nrr/UpdateHeadMeshSkinningWeightsFromBody.h>


CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)


template<class T>
bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<T>& rigGeometry,
    const std::map<std::string, std::pair<int, SnapConfig<T>>>& neckBodySnapConfig, std::vector<std::shared_ptr<VertexWeights<T>>>& headVertexSkinningWeightsMasks)
{
    bool bLoaded = true;
    try
    {
        headVertexSkinningWeightsMasks = std::vector<std::shared_ptr<VertexWeights<T>>>(size_t(rigGeometry.NumLODs()));

        for (int lod = 0; lod < rigGeometry.NumLODs(); ++lod)
        {
            headVertexSkinningWeightsMasks[lod] = std::make_shared<VertexWeights<T>>();

            // the head mesh that UpdateHeadMeshSkinningWeightsFromBody updates, found by the same rule. A standard
            // head_lod<n>_mesh must have a mask; a lod without a head mesh, or whose fallback head mesh (e.g. head_mesh)
            // has none, keeps an empty mask, and the update decides whether that lod may be skipped
            const int headMeshIndex = HeadMeshIndexForSkinningWeightUpdate(rigGeometry, lod, neckBodySnapConfig);
            const bool bStandardHeadMesh = (headMeshIndex >= 0) && (headMeshIndex == rigGeometry.HeadMeshIndex(lod));
            if ((headMeshIndex < 0) || (!bStandardHeadMesh && !neckFalloffMaskJson.Contains(rigGeometry.GetMeshName(headMeshIndex))))
            {
                continue;
            }
            const std::string& headMeshName = rigGeometry.GetMeshName(headMeshIndex);

            headVertexSkinningWeightsMasks[lod]->Load(neckFalloffMaskJson, headMeshName, rigGeometry.GetMesh(headMeshIndex).NumVertices());
        }
    }
    catch (std::exception& e)
    {
        LOG_ERROR("Failed to load neck falloff masks with error: {}", e.what());
        bLoaded = false;
    }

    return bLoaded;
}


template<class T>
bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<T>& rigGeometry, std::vector<std::shared_ptr<VertexWeights<T>>>& headVertexSkinningWeightsMasks)
{
    bool bLoaded = true;
    try
    {
        headVertexSkinningWeightsMasks = std::vector<std::shared_ptr<VertexWeights<T>>>(size_t(rigGeometry.NumLODs()));

        for (int lod = 0; lod < rigGeometry.NumLODs(); ++lod)
        {
            headVertexSkinningWeightsMasks[lod] = std::make_shared<VertexWeights<T>>();

            const int headMeshIndex = std::max(rigGeometry.HeadMeshIndex(lod), 0);
            const std::string& headMeshName = rigGeometry.GetMeshName(headMeshIndex);

            headVertexSkinningWeightsMasks[lod]->Load(neckFalloffMaskJson, headMeshName, rigGeometry.GetMesh(headMeshIndex).NumVertices());
        }
    }
    catch (std::exception& e)
    {
        LOG_ERROR("Failed to load neck falloff masks with error: {}", e.what());
        bLoaded = false;
    }

    return bLoaded;
}


template bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<float>& rigGeometry, std::vector<std::shared_ptr<VertexWeights<float>>>& headVertexSkinningWeightsMasks);
template bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<double>& rigGeometry, std::vector<std::shared_ptr<VertexWeights<double>>>& headVertexSkinningWeightsMasks);
template bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<float>& rigGeometry,
    const std::map<std::string, std::pair<int, SnapConfig<float>>>& neckBodySnapConfig, std::vector<std::shared_ptr<VertexWeights<float>>>& headVertexSkinningWeightsMasks);
template bool LoadNeckFalloffMasks(const JsonElement& neckFalloffMaskJson, const RigGeometry<double>& rigGeometry,
    const std::map<std::string, std::pair<int, SnapConfig<double>>>& neckBodySnapConfig, std::vector<std::shared_ptr<VertexWeights<double>>>& headVertexSkinningWeightsMasks);


CARBON_NAMESPACE_END(TITAN_NAMESPACE)
