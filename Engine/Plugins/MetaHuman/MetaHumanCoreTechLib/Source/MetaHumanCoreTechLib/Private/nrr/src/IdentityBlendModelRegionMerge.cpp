// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <nrr/IdentityBlendModelRegionMerge.h>

#include <unordered_map>
#include <utility>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

namespace
{

//! Index of the region named @p name, or -1.
template <class T>
int FindRegion(const IdentityBlendModel<T>& model, const std::string& name)
{
    for (int i = 0; i < model.NumRegions(); ++i)
    {
        if (model.RegionName(i) == name)
        {
            return i;
        }
    }

    return -1;
}

} // namespace

template <class T>
RegionMergeResult MergeRegionModesIntoIdentityModel(IdentityBlendModel<T>& mainModel,
                                                    const IdentityBlendModel<T>& donorModel,
                                                    const std::string& regionName)
{
    using RegionData = typename IdentityBlendModel<T>::RegionData;

    RegionMergeResult result;

    const int mainRegion = FindRegion(mainModel, regionName);
    if (mainRegion < 0)
    {
        return result; // bRegionFound stays false; the caller logs and carries on unmerged
    }

    // Prefer the donor's like-named region, but fall back to its first: a single-region model built
    // for this purpose need not have bothered naming it.
    int donorRegion = FindRegion(donorModel, regionName);
    if ((donorRegion < 0) && (donorModel.NumRegions() > 0))
    {
        donorRegion = 0;
    }

    if (donorRegion < 0)
    {
        return result; // donor is empty; treat as a no-op rather than an error
    }

    result.bRegionFound = true;
    result.regionIndex = mainRegion;

    const Eigen::VectorXi& mainVertexIds = mainModel.RegionVertexIds(mainRegion);
    const Eigen::VectorXi& donorVertexIds = donorModel.RegionVertexIds(donorRegion);
    const Eigen::Matrix<T, -1, -1>& donorModes = donorModel.RegionModes(donorRegion);

    const int numMainVerts = static_cast<int>(mainVertexIds.size());
    const int numModes = static_cast<int>(donorModes.cols());
    result.regionVertices = numMainVerts;
    result.modesReplaced = numModes;

    std::unordered_map<int, int> donorVertexIdToRow;
    donorVertexIdToRow.reserve(static_cast<size_t>(donorVertexIds.size()));
    for (int q = 0; q < static_cast<int>(donorVertexIds.size()); ++q)
    {
        donorVertexIdToRow[donorVertexIds[q]] = q;
    }

    // Permute the donor's modes into the main region's vertex order. Zero rows are meaningful:
    // a main vertex the donor never saw simply does not move under the new modes.
    Eigen::Matrix<T, -1, -1> newModes = Eigen::Matrix<T, -1, -1>::Zero(3 * numMainVerts, numModes);
    for (int j = 0; j < numMainVerts; ++j)
    {
        const auto it = donorVertexIdToRow.find(mainVertexIds[j]);
        if (it != donorVertexIdToRow.end())
        {
            newModes.block(3 * j, 0, 3, numModes) = donorModes.block(3 * it->second, 0, 3, numModes);
            ++result.matched;
        }
        else
        {
            ++result.unmatched;
        }
    }

    // Rebuild the whole region set, swapping only this region's modes and mode names. Vertex ids,
    // weights and the mean are carried across untouched -- that is what keeps the blend a partition
    // of unity and the neutral mesh unchanged.
    std::vector<RegionData> regionsData;
    regionsData.reserve(static_cast<size_t>(mainModel.NumRegions()));
    for (int i = 0; i < mainModel.NumRegions(); ++i)
    {
        RegionData regionData;
        regionData.regionName = mainModel.RegionName(i);
        regionData.vertexIDs = mainModel.RegionVertexIds(i);
        regionData.weights = mainModel.RegionWeights(i);
        if (i == mainRegion)
        {
            regionData.modes = std::move(newModes);
            regionData.modeNames = donorModel.ModeNames(donorRegion);
        }
        else
        {
            regionData.modes = mainModel.RegionModes(i);
            regionData.modeNames = mainModel.ModeNames(i);
        }
        regionsData.push_back(std::move(regionData));
    }

    Eigen::Matrix<T, 3, -1> mean = mainModel.Base(); // unchanged
    mainModel.SetModel(std::move(mean), std::move(regionsData));

    return result;
}

template RegionMergeResult MergeRegionModesIntoIdentityModel(IdentityBlendModel<float>&,
                                                             const IdentityBlendModel<float>&,
                                                             const std::string&);
template RegionMergeResult MergeRegionModesIntoIdentityModel(IdentityBlendModel<double>&,
                                                             const IdentityBlendModel<double>&,
                                                             const std::string&);

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
