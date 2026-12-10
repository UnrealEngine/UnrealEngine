// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/Common.h>
#include <raf/RegionAffiliationBinaryStreamReader.h>
#include <raf/RegionAffiliationBinaryStreamWriter.h>

#include <map>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

void SaveRegionNamesToRaf(const pma::ScopedPtr<raf::RegionAffiliationBinaryStreamReader>& rafReader,
                          const std::vector<std::string>& regionNames,
                          pma::ScopedPtr<raf::RegionAffiliationBinaryStreamWriter>& rafWriter)
{
    const auto meshCount = rafReader->getMeshCount();
    const auto regionCount = rafReader->getRegionCount();

    if (regionNames.size() != regionCount)
    {
        CARBON_CRITICAL("Failed reading raf, incorrect number of regions.");
    }

    for (uint16_t meshId = 0; meshId < meshCount; meshId++)
    {
        const auto vertexCount = rafReader->getVertexCount(meshId);
        for (uint16_t vtxId = 0; vtxId < vertexCount; vtxId++)
        {
            const auto values = rafReader->getVertexRegionAffiliation(meshId, vtxId);
            const auto indices = rafReader->getVertexRegionIndices(meshId, vtxId);

            rafWriter->setVertexRegionAffiliation(meshId, vtxId, values.data(), (uint16_t)values.size());
            rafWriter->setVertexRegionIndices(meshId, vtxId, indices.data(), (uint16_t)indices.size());
        }
    }

    const auto jointCount = rafReader->getJointCount();
    for (uint16_t jntId = 0; jntId < jointCount; jntId++)
    {
        const auto values = rafReader->getJointRegionAffiliation(jntId);
        const auto indices = rafReader->getJointRegionIndices(jntId);

        rafWriter->setJointRegionAffiliation(jntId, values.data(), (uint16_t)values.size());
        rafWriter->setJointRegionIndices(jntId, indices.data(), (uint16_t)indices.size());
    }

    for (uint16_t regId = 0; regId < regionCount; regId++)
    {
        rafWriter->setRegionName(regId, regionNames[regId].c_str());
    }
}

/**
 * Determines which regions are self-symmetric (e.g mouth) and which ones are symmetric (e.g. eye_L and eye_R) based on the suffix _L/R.
 */
void ExtractSymmetricRegions(const std::vector<std::string>& regions,
                             std::map<std::string, int>& selfSymmetricRegions,
                             std::map<std::string, std::pair<int,
                                                             int>>& symmetricRegions)
{
    selfSymmetricRegions.clear();
    symmetricRegions.clear();

    for (size_t i = 0; i < regions.size(); ++i)
    {
        const std::string& regionName = regions[i];
        const std::string& regionNameNoSuffix = regionName.substr(0, regionName.size() - 2);
        const std::string& suffix = regionName.substr(regionName.size() - 2);
        if ((suffix == "_L") || (suffix == "_R"))
        {
            if (symmetricRegions.count(regionNameNoSuffix) == 0)
            {
                const std::string& otherSuffix = (suffix == "_L" ? "_R" : "_L");
                auto other = std::find(regions.begin(), regions.end(), regionNameNoSuffix + otherSuffix);
                if (other != regions.end())
                {
                    if (suffix == "_L")
                    {
                        const int otherI = int(std::distance(regions.begin(), other));
                        symmetricRegions[regionNameNoSuffix] = std::pair<int, int>(int(i), otherI);
                    }
                }
                else
                {
                    CARBON_CRITICAL("region {} does not have the symmetric counterpart", regionName);
                }
            }
        }
        else
        {
            selfSymmetricRegions[regionName] = (int)i;
        }
    }
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
