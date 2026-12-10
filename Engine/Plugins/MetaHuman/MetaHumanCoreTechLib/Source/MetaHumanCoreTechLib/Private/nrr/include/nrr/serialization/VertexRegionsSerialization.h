// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>
#include <nrr/VertexWeights.h>

#include <raf/RegionAffiliationBinaryStreamReader.h>
#include <raf/RegionAffiliationBinaryStreamWriter.h>
#include <pma/resources/DefaultMemoryResource.h>
#include <trio/streams/FileStream.h>

#include <exception>
#include <map>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T, class ... Args>
pma::ScopedPtr<T> ReadAndCloseStream(std::string path, Args&&... args)
{
    pma::DefaultMemoryResource defMemRes {};
    auto stream = trio::FileStream::create(path.c_str(),
                                           trio::FileStream::AccessMode::Read,
                                           trio::FileStream::OpenMode::Binary,
                                           &defMemRes);
    pma::ScopedPtr<T> reader = pma::makeScoped<T>(stream, std::forward<Args>(args)...);
    reader->read();
    trio::FileStream::destroy(stream);
    return reader;
}

//! false, with the reason logged, when the region affiliation file @p filename did not read (missing, unreadable or
//! malformed: the reader then holds empty or partial data)
inline bool RafReadOk(const std::string& filename)
{
    if (!raf::Status::isOk())
    {
        LOG_ERROR("failed to read region affiliation file {}: {}", filename, raf::Status::get().message);
        return false;
    }
    return true;
}

/**
 * Loads the region names and weights from a json file.
 *
 * format of regions.json:
 * [
 *   { "regionName1": [vertex_weight_0, vertex_weight_1, ...] },
 *   { "regionName2": [vertex_weight_0, vertex_weight_1, ...] },
 *   ...
 * ]
 */
template <class T>
bool LoadRegionNamesAndVertexWeights(const std::string& filename, const int numVertices, std::vector<std::string>& regions,
                                     std::vector<std::vector<std::pair<int, T>>>& vertexWeights, const std::vector<std::string>& rafRegionOrdering = {})
{
    const TITAN_NAMESPACE::JsonElement json = TITAN_NAMESPACE::ReadJson(TITAN_NAMESPACE::ReadFile(filename));
    if (!json.IsObject())
    {
        CARBON_CRITICAL("json weight file is not a dictionary");
        return false;
    }

    regions.clear();
    vertexWeights.clear();

    if (!rafRegionOrdering.empty())
    {
        if (json.Size() != rafRegionOrdering.size())
        {
            CARBON_CRITICAL("size mismatch input regions vs defined raf regions");
            return false;
        }
        for (const auto& regionName : rafRegionOrdering)
        {
            regions.push_back(regionName);
            vertexWeights.push_back(VertexWeights<T>(json, regionName, numVertices).NonzeroVerticesAndWeights());
        }
    }
    else
    {
        for (const auto& [regionName, _] : json.Map())
        {
            regions.push_back(regionName);
            vertexWeights.push_back(VertexWeights<T>(json, regionName, numVertices).NonzeroVerticesAndWeights());
        }
    }

    return true;
}

template <class T>
std::pair<std::vector<std::string>, std::vector<std::vector<std::pair<int, T>>>> LoadVertexWeightsFromRaf(raf::RegionAffiliationBinaryStreamReader* raf)
{
    std::vector<std::vector<std::pair<int, T>>> vertexWeights;
    std::vector<std::string> regionNames;

    const auto vertexCount = raf->getVertexCount(0);
    const auto regionCount = raf->getRegionCount();
    vertexWeights.resize(regionCount);

    for (uint16_t i = 0; i < regionCount; ++i)
    {
        auto regionName = std::string(raf->getRegionName(i));
        if (regionName.empty())
        {
            LOG_WARNING("Region with index {} does not have defined name. Setting default.", i);
            regionName = "region" + std::to_string(i);
        }

        regionNames.push_back(regionName);
    }


    for (uint16_t n = 0; n < vertexCount; ++n)
    {
        auto weights = raf->getVertexRegionAffiliation(0, n);
        auto ids = raf->getVertexRegionIndices(0, n);
        uint16_t numIds = (uint16_t)ids.size();

        for (uint16_t i = 0; i < numIds; ++i)
        {
            if (weights[i] > 0)
            {
                vertexWeights[ids[i]].push_back(std::pair<int, T>((int)n, (T)weights[i]));
            }
        }
    }

    if (regionNames.size() != vertexWeights.size())
    {
        return std::pair<std::vector<std::string>, std::vector<std::vector<std::pair<int, T>>>> {};
    }

    return std::pair<std::vector<std::string>, std::vector<std::vector<std::pair<int, T>>>>(regionNames, vertexWeights);
}

template <class T>
std::pair<std::vector<std::string>, std::vector<std::vector<std::pair<int, T>>>> LoadVertexWeightsFromRaf(const std::string& filename)
{
    const auto raf = ReadAndCloseStream<raf::RegionAffiliationBinaryStreamReader>(filename);

    return LoadVertexWeightsFromRaf<T>(raf.get());
}

template <class T>
bool LoadVertexWeightsFromRaf(const std::string& filename,
                              const std::vector<std::string>& regionOrderedNames,
                              std::map<std::string, VertexWeights<T>> &vertexWeights) 
{
    auto raf = ReadAndCloseStream<raf::RegionAffiliationBinaryStreamReader>(filename);
    if (!RafReadOk(filename))
    {
        return false;
    }
    if (regionOrderedNames.size() != raf->getRegionCount()) {
        CARBON_CRITICAL("size mismatch input regions vs defined raf regions");
        return false;
    }

    auto vertexCount = raf->getVertexCount(0);
    vertexWeights.clear();

    std::vector<Eigen::VectorX<T>> weightsVector(raf->getRegionCount());
    for (int i = 0; i < weightsVector.size(); ++i) {
        weightsVector[i] = Eigen::VectorX<T>::Zero(vertexCount);
    }

    for (auto n = 0; n < static_cast<int>(vertexCount); ++n) {
        auto weights = raf->getVertexRegionAffiliation(0, n);
        auto ids = raf->getVertexRegionIndices(0, n);
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            weightsVector[ids[i]][n] = (T)weights[i];
        }
    }

    for (int i = 0; i < weightsVector.size(); ++i) {
        vertexWeights[regionOrderedNames[i]] = VertexWeights<T>(weightsVector[i]); 
    }

    return true;
}

template <class T>
bool LoadJointWeightsFromRaf(raf::RegionAffiliationBinaryStreamReader* raf,
                             std::vector<VertexWeights<T>> &jointWeights,
                             std::vector<std::string>& regionNames)
{
    const auto jointCount = raf->getJointCount();
    jointWeights.clear();
    regionNames.clear();

    const auto testRegionName = raf->getRegionName(0);
    if (!std::string(testRegionName).empty()) {
        regionNames.resize(raf->getRegionCount());
        for (int i = 0; i < (int)raf->getRegionCount(); i++) {
            regionNames[i] = std::string(raf->getRegionName((uint16_t)i));
        }
    }

    std::vector<Eigen::VectorX<T>> jointWeightsVector(raf->getRegionCount());
    for (size_t i = 0; i < jointWeightsVector.size(); ++i)
    {
        jointWeightsVector[i] = Eigen::VectorX<T>::Zero(jointCount);
    }

    for (uint16_t n = 0; n < jointCount; ++n) {
        auto weights = raf->getJointRegionAffiliation(n);
        auto ids = raf->getJointRegionIndices(n);
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            jointWeightsVector[ids[i]][n] = (T)weights[i];
        }
    }
    jointWeights.resize(raf->getRegionCount());

    for (uint16_t i = 0; i < raf->getRegionCount(); ++i) {
        jointWeights[i] = VertexWeights<T>(jointWeightsVector[i]);
    }

    return true;
}

template <class T>
bool LoadVertexAndJointWeightsFromRaf(const std::string& filename,
                                      std::vector<VertexWeights<T>> &vertexWeights,
                                      std::vector<VertexWeights<T>> &jointWeights,
                                      std::vector<std::string>& regionNames)
{
    auto raf = ReadAndCloseStream<raf::RegionAffiliationBinaryStreamReader>(filename);
    if (!RafReadOk(filename))
    {
        return false;
    }

    const auto vertexCount = raf->getVertexCount(0);
    const auto jointCount = raf->getJointCount();
    vertexWeights.clear();
    jointWeights.clear();
    regionNames.clear();

    const auto testRegionName = raf->getRegionName(0);
    if (!std::string(testRegionName).empty()) {
        regionNames.resize(raf->getRegionCount());
        for (int i = 0; i < (int)raf->getRegionCount(); i++) {
            regionNames[i] = std::string(raf->getRegionName(i));
        }
    }

    std::vector<Eigen::VectorX<T>> vertexWeightsVector(raf->getRegionCount());
    std::vector<Eigen::VectorX<T>> jointWeightsVector(raf->getRegionCount());
    for (int i = 0; i < vertexWeightsVector.size(); ++i) {
        vertexWeightsVector[i] = Eigen::VectorX<T>::Zero(vertexCount);
        jointWeightsVector[i] = Eigen::VectorX<T>::Zero(jointCount);
    }

    for (auto n = 0; n < static_cast<int>(vertexCount); ++n) {
        auto weights = raf->getVertexRegionAffiliation(0, n);
        auto ids = raf->getVertexRegionIndices(0, n);
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            vertexWeightsVector[ids[i]][n] = (T)weights[i];  
        }
    }

    for (auto n = 0; n < jointCount; ++n) {
        auto weights = raf->getJointRegionAffiliation(n);
        auto ids = raf->getJointRegionIndices(n);
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            jointWeightsVector[ids[i]][n] = (T)weights[i];
        }
    }
    vertexWeights.resize(raf->getRegionCount());
    jointWeights.resize(raf->getRegionCount());

    for (int i = 0; i < raf->getRegionCount(); ++i) {
        vertexWeights[i] = VertexWeights<T>(vertexWeightsVector[i]);
        jointWeights[i] = VertexWeights<T>(jointWeightsVector[i]); 
    }

    return true;
}

/**
* @brief Load vertices weights from RAF file. Output has one entry per region
* 
* @param[in]  filename      - name of the raf file
* @param[in]  meshIdx       - mesh index
* @param[out] vertexWeights - loaded vertex weights
*/
template<class T>
bool LoadVertexWeightsFromRaf(raf::RegionAffiliationBinaryStreamReader* raf, const int meshIdx, std::vector<VertexWeights<T>> &vertexWeights)
{
    //Init the output to the number of regions
    vertexWeights.clear();
    vertexWeights.resize(raf->getRegionCount());

    const auto vertexCount = raf->getVertexCount((uint16_t)meshIdx);

    // vertexWeightsVector are going to have one item per region, and this item will haev one entry per vertex 
    std::vector<Eigen::VectorX<T>> vertexWeightsVector(raf->getRegionCount());
    for (int i = 0; i < static_cast<int>(vertexWeightsVector.size()); ++i)
    {
        vertexWeightsVector[i] = Eigen::VectorX<T>::Zero(vertexCount);
    }

    for (auto n = 0; n < static_cast<int>(vertexCount); ++n)
    {
        // RAF file saves only the nonzero weights, thus we need to put them to appropriate indices (ids)
        auto weights = raf->getVertexRegionAffiliation((uint16_t)meshIdx, n);
        auto ids = raf->getVertexRegionIndices((uint16_t)meshIdx, n);
        for (int i = 0; i < static_cast<int>(ids.size()); ++i)
        {
            vertexWeightsVector[ids[i]][n] = (T)weights[i];
        }
    }

    // put the loaded weights to output structure
    for (int i = 0; i < (int)raf->getRegionCount(); ++i)
    {
        vertexWeights[i] = VertexWeights<T>(vertexWeightsVector[i]);
    }

    return true;
}

template <class T>
bool LoadJointWeightsFromRaf(const std::string& filename,
                             std::vector<VertexWeights<T>> &jointWeights,
                             std::vector<std::string>& regionNames)
{
    auto raf = ReadAndCloseStream<raf::RegionAffiliationBinaryStreamReader>(filename);
    return RafReadOk(filename) && LoadJointWeightsFromRaf<T>(raf.get(), jointWeights, regionNames);
}

template<class T>
bool LoadVertexWeightsFromRaf(const std::string &filename, const int meshIdx, std::vector<VertexWeights<T>> &vertexWeights)
{
    // Load the raf file
    auto raf = ReadAndCloseStream<raf::RegionAffiliationBinaryStreamReader>(filename);
    return RafReadOk(filename) && LoadVertexWeightsFromRaf<T>(raf.get(), meshIdx, vertexWeights);
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
