// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Expression.h"
#include "rdf/TypeDefs.h"
#include "rdf/utils/Extd.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <unordered_map>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rdf {

template<class Reader>
struct CachedCalculatedData {
    Vector<String<char>> dnaJointGroupNames;
    Matrix<std::uint16_t> dnaJointGroupJointIndices;
    Matrix<std::uint16_t> jointsAffectedByExpressions;
    Matrix<std::uint16_t> sumExpressionFunctionExpressionIndicesWithCorrectives;
    Matrix<float> sumExpressionFunctionExpressionMultipliersWithCorrectives;

    explicit CachedCalculatedData(MemoryResource* memRes_) :
        dnaJointGroupNames{memRes_},
        dnaJointGroupJointIndices{memRes_},
        jointsAffectedByExpressions{memRes_},
        sumExpressionFunctionExpressionIndicesWithCorrectives{memRes_},
        sumExpressionFunctionExpressionMultipliersWithCorrectives{memRes_},
        mappings{memRes_},
        correctiveToSplitMappings{memRes_},
        memRes{memRes_} {
    }

    void populateDNAJointGroups(const Reader* source) {
        const auto regionCount = source->getRegionCount();
        const auto jointGroupCount = source->getJointGroupCount();
        // This vector initially holds only regions read from the RDF. From there, additional groups are formed and added to
        // it. These groups are generated based on the contents of the vector as well as joint group info read from RDF. In
        // the end, the vector will contain groups representing DNA joint groups.
        Vector<JointGroupData> regions{memRes};
        for (std::uint16_t regionIndex = 0; regionIndex < regionCount; ++regionIndex) {
            JointGroupData region{memRes};
            region.name = source->getRegionName(regionIndex);
            const auto& indices = source->getRegionJointIndices(regionIndex);
            region.indices.assign(indices.begin(), indices.end());
            regions.push_back(std::move(region));
        }

        // Mapping count corresponds to region count.
        mappings.reserve(regionCount);

        // DNA joint groups are generated based on regions and joint groups.
        for (std::uint16_t jointGroupIndex = 0; jointGroupIndex < jointGroupCount; ++jointGroupIndex) {
            Vector<JointGroupData> calculatedJointGroups{memRes};
            const auto jointGroupJointIndices = source->getJointGroupJointIndices(jointGroupIndex);
            Vector<std::uint16_t> sortedJointGroupJointIndices{jointGroupJointIndices.begin(),
                                                               jointGroupJointIndices.end(),
                                                               memRes};
            std::sort(sortedJointGroupJointIndices.begin(), sortedJointGroupJointIndices.end());
            for (const auto& region : regions) {
                Vector<std::uint16_t> intersectionJoints{memRes};
                Vector<std::uint16_t> differenceJoints{memRes};
                Vector<std::uint16_t> sortedRegionJointIndices{region.indices.begin(), region.indices.end(), memRes};
                std::sort(sortedRegionJointIndices.begin(), sortedRegionJointIndices.end());
                intersectionJoints.reserve(std::min(sortedJointGroupJointIndices.size(), sortedRegionJointIndices.size()));
                differenceJoints.reserve(sortedRegionJointIndices.size());
                std::set_intersection(sortedRegionJointIndices.begin(),
                                      sortedRegionJointIndices.end(),
                                      sortedJointGroupJointIndices.begin(),
                                      sortedJointGroupJointIndices.end(),
                                      std::back_inserter(intersectionJoints));
                std::set_difference(sortedRegionJointIndices.begin(),
                                    sortedRegionJointIndices.end(),
                                    sortedJointGroupJointIndices.begin(),
                                    sortedJointGroupJointIndices.end(),
                                    std::back_inserter(differenceJoints));
                if (!intersectionJoints.empty() && !differenceJoints.empty()) {
                    JointGroupData intersection{memRes};
                    intersection.name = region.name;
                    intersection.indices = region.indices;
                    extd::filter(intersection.indices, extd::byValue(intersectionJoints));

                    JointGroupData difference{memRes};
                    difference.name = region.name;
                    difference.indices = region.indices;
                    extd::filter(difference.indices, extd::byValue(differenceJoints));

                    calculatedJointGroups.push_back(std::move(intersection));
                    calculatedJointGroups.push_back(std::move(difference));
                } else {
                    JointGroupData regionData{memRes};
                    regionData.name = region.name;
                    regionData.indices = region.indices;
                    calculatedJointGroups.push_back(std::move(regionData));
                }
            }
            regions = std::move(calculatedJointGroups);
        }

        std::sort(regions.begin(), regions.end(), [](const JointGroupData& lhs, const JointGroupData& rhs) {
            return extd::minOf(lhs.indices) < extd::minOf(rhs.indices);
        });
        assert(regions.size() > 0);

        const auto findRegionIndexByName = [source](const char* regionName) {
            for (std::uint16_t i = 0; i < source->getRegionCount(); ++i) {
                if (!std::strcmp(source->getRegionName(i).c_str(), regionName)) {
                    return i;
                }
            }
            return std::numeric_limits<std::uint16_t>::max();
        };

        const auto updateRegionDNAJointGroupMapping = [&](const char* regionName, std::uint16_t dnaJointGroupIndex) {
            const auto regionIndex = findRegionIndexByName(regionName);
            assert(regionIndex != std::numeric_limits<std::uint16_t>::max());

            const auto remappedRegionIndex = remapRegionIndex(regionIndex);
            if (remappedRegionIndex == std::numeric_limits<std::uint16_t>::max()) {
                mappings.emplace_back(regionIndex, Vector<std::uint16_t>{1u, dnaJointGroupIndex, memRes});
                return;
            }
            mappings[remappedRegionIndex].dnaJointGroupIndices.push_back(dnaJointGroupIndex);
        };

        String<char> previousName = "";
        std::unordered_map<String<char>,
                           std::uint16_t,
                           StringHash,
                           std::equal_to<String<char>>,
                           PolyAllocator<std::pair<const String<char>, std::uint16_t>>>
            counters{memRes};
        for (std::uint16_t i = 0; i < regions.size(); ++i) {
            if (counters.find(regions[i].name) == counters.end()) {
                counters[regions[i].name] = 0;
            }
            auto& counter = counters[regions[i].name];
            String<char> dnaJointGroupName = regions[i].name + std::to_string(counter).c_str();
            updateRegionDNAJointGroupMapping(regions[i].name.c_str(), i);
            regions[i].name = std::move(dnaJointGroupName);
            ++counter;
        }

        Vector<std::uint16_t> jointsSortedByLodsReversed{memRes};
        UnorderedSet<std::uint16_t> insertedJoints{memRes};

        for (std::uint16_t i = source->getLODCount(); i > 0; --i) {
            const auto& indices = source->getLODJointIndices(static_cast<std::uint16_t>(i - 1u));
            for (const auto idx : indices) {
                if (insertedJoints.insert(idx).second) {
                    jointsSortedByLodsReversed.push_back(idx);
                }
            }
        }

        UnorderedMap<std::uint16_t, std::uint16_t> jointsSortedByLodsReversedMap{memRes};
        for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(jointsSortedByLodsReversed.size()); ++i) {
            jointsSortedByLodsReversedMap[jointsSortedByLodsReversed[i]] = i;
        }

        // Sort joints in DNA joint groups by LODs (backwards, from max LOD to min LOD).
        // Body joints are not in any LOD, so they are not in the map - leave them in place
        // by only sorting the mapped joints among themselves, in their original positions.
        for (auto& region : regions) {
            Vector<std::size_t> mappedPositions{memRes};
            Vector<std::uint16_t> mappedIndices{memRes};
            for (std::size_t i = 0; i < region.indices.size(); ++i) {
                if (jointsSortedByLodsReversedMap.count(region.indices[i])) {
                    mappedPositions.push_back(i);
                    mappedIndices.push_back(region.indices[i]);
                }
            }
            std::sort(mappedIndices.begin(), mappedIndices.end(), [&](std::uint16_t a, std::uint16_t b) {
                return jointsSortedByLodsReversedMap.at(a) < jointsSortedByLodsReversedMap.at(b);
            });
            for (std::size_t i = 0; i < mappedPositions.size(); ++i) {
                region.indices[mappedPositions[i]] = mappedIndices[i];
            }
        }

        const auto dnaJointGroupCount = static_cast<std::uint16_t>(regions.size());
        dnaJointGroupNames.resize(dnaJointGroupCount);
        dnaJointGroupJointIndices.resize(dnaJointGroupCount);
        for (std::uint16_t i = 0; i < dnaJointGroupCount; ++i) {
            dnaJointGroupNames[i] = std::move(regions[i].name);
            dnaJointGroupJointIndices[i] = std::move(regions[i].indices);
        }
    }

    void populateJointsAffectedByExpressions(const Reader* source) {
        if ((dnaJointGroupNames.size() == 0) || (dnaJointGroupJointIndices.size() == 0)) {
            populateDNAJointGroups(source);
        }
        const auto expressionCount = source->getExpressionCount();
        jointsAffectedByExpressions.resize(expressionCount);

        const auto getJointsInExpression = [source, this](ConstArrayView<std::uint16_t> expressionRegionIndices) {
            Vector<std::uint16_t> joints{memRes};
            for (const auto regionIndex : expressionRegionIndices) {
                const auto remappedRegionIndex = remapRegionIndex(regionIndex);
                assert(remappedRegionIndex < mappings.size());
                for (const auto dnaJointGroupIndex : mappings[remappedRegionIndex].dnaJointGroupIndices) {
                    const auto jointIndices = source->getDNAJointGroupJointIndices(dnaJointGroupIndex);
                    joints.insert(joints.end(), jointIndices.begin(), jointIndices.end());
                }
            }
            // Sort and remove duplicates.
            std::sort(joints.begin(), joints.end());
            joints.erase(std::unique(joints.begin(), joints.end()), joints.end());

            return joints;
        };

        for (std::uint16_t exprIndex = 0; exprIndex < expressionCount; ++exprIndex) {
            const auto exprType = source->getExpressionType(exprIndex);
            if (exprType == ExpressionType::Main) {
                const auto exprRegionIndices = source->getExpressionRegionIndices(exprIndex);
                const auto affectedJoints = getJointsInExpression(exprRegionIndices);
                jointsAffectedByExpressions[exprIndex].reserve(affectedJoints.size());
                for (const auto jointIndex : affectedJoints) {
                    jointsAffectedByExpressions[exprIndex].push_back(jointIndex);
                }
            } else if (exprType == ExpressionType::Split) {
                const auto funcIndex = source->getExpressionFunctionIndex(exprIndex);
                const auto srcExprIndex = source->getSplitExpressionFunctionSourceExpressionIndex(funcIndex);
                const auto exprRegionIndices = source->getExpressionRegionIndices(srcExprIndex);
                const auto splitJointIndices = source->getSplitExpressionFunctionSplitJointsIndices(funcIndex);
                Vector<std::uint16_t> splitJointsJointGroupIndices{memRes};
                Vector<float> splitJointsMultipliers{memRes};
                splitJointsJointGroupIndices.reserve(splitJointIndices.size());
                for (const auto spi : splitJointIndices) {
                    splitJointsJointGroupIndices.push_back(source->getSplitJointsJointGroupIndex(spi));
                    splitJointsMultipliers.push_back(source->getSplitJointsMultiplier(spi));
                }

                auto affectedJoints = getJointsInExpression(exprRegionIndices);

                applySplitJoints(affectedJoints, splitJointsJointGroupIndices, splitJointsMultipliers, source);
                jointsAffectedByExpressions[exprIndex].reserve(affectedJoints.size());
                for (const auto jointIndex : affectedJoints) {
                    jointsAffectedByExpressions[exprIndex].push_back(jointIndex);
                }
            } else if ((exprType == ExpressionType::Corrective) &&
                       (source->getExpressionFunctionType(exprIndex) == ExpressionFunctionType::Split)) {
                const auto funcIndex = source->getExpressionFunctionIndex(exprIndex);
                const auto corExprIndex = source->getSplitExpressionFunctionSourceExpressionIndex(funcIndex);
                assert(source->getExpressionType(corExprIndex) == ExpressionType::Corrective &&
                       source->getExpressionFunctionType(corExprIndex) == ExpressionFunctionType::Subtract);
                if (!source->getExpressionExportedToRig(corExprIndex)) {
                    const auto remappedCorrectiveIndex = remapCorrectiveExpressionIndex(corExprIndex);
                    if (remappedCorrectiveIndex == std::numeric_limits<std::uint16_t>::max()) {
                        correctiveToSplitMappings.emplace_back(corExprIndex, Vector<std::uint16_t>{1u, exprIndex, memRes});
                        continue;
                    }
                    correctiveToSplitMappings[remappedCorrectiveIndex].splitExpressionIndices.push_back(exprIndex);
                }
            }
        }

        const auto psdDefCount = source->getPSDDefinitionCount();
        for (std::uint16_t psdDefIndex = 0; psdDefIndex < psdDefCount; ++psdDefIndex) {
            const auto cmxExprIndex = source->getPSDDefinitionComplexExpressionIndex(psdDefIndex);
            const auto tgtExprIndex = source->getPSDDefinitionTargetExpressionIndex(psdDefIndex);
            const auto corExprIndex = source->getPSDDefinitionCorrectiveExpressionIndex(psdDefIndex);
            const auto sumFuncIndex = source->getExpressionFunctionIndex(cmxExprIndex);
            const auto sumEpressionIndices = source->getSumExpressionFunctionExpressionIndices(sumFuncIndex);
            Vector<std::uint16_t> allAffectedJoints{memRes};
            for (const auto sei : sumEpressionIndices) {
                if (source->getExpressionType(sei) != ExpressionType::Corrective) {
                    const auto exprRegionIndices = source->getExpressionRegionIndices(sei);
                    const auto affectedJoints = getJointsInExpression(exprRegionIndices);
                    allAffectedJoints.insert(allAffectedJoints.end(), affectedJoints.begin(), affectedJoints.end());
                }
            }

            // Sort and remove duplicates.
            std::sort(allAffectedJoints.begin(), allAffectedJoints.end());
            allAffectedJoints.erase(std::unique(allAffectedJoints.begin(), allAffectedJoints.end()), allAffectedJoints.end());

            jointsAffectedByExpressions[cmxExprIndex].reserve(allAffectedJoints.size());
            jointsAffectedByExpressions[tgtExprIndex].reserve(allAffectedJoints.size());
            for (const auto jointIndex : allAffectedJoints) {
                jointsAffectedByExpressions[cmxExprIndex].push_back(jointIndex);
                jointsAffectedByExpressions[tgtExprIndex].push_back(jointIndex);
            }

            jointsAffectedByExpressions[corExprIndex].reserve(allAffectedJoints.size());
            for (const auto jointIndex : allAffectedJoints) {
                jointsAffectedByExpressions[corExprIndex].push_back(jointIndex);
            }

            // Go over corrective expression's split expressions.
            if (!source->getExpressionExportedToRig(corExprIndex)) {
                const auto remappedCorIndex = remapCorrectiveExpressionIndex(corExprIndex);
                if (remappedCorIndex >= correctiveToSplitMappings.size()) {
                    // This corrective expression does not have split expressions.
                    // TODO: Should this be valid behaviour or not?
                    continue;
                }
                const auto& splitExpressions = correctiveToSplitMappings[remappedCorIndex].splitExpressionIndices;
                for (const auto splitExpressionIndex : splitExpressions) {
                    const auto corFuncIndex = source->getExpressionFunctionIndex(splitExpressionIndex);
                    const auto splitJointIndices = source->getSplitExpressionFunctionSplitJointsIndices(corFuncIndex);
                    Vector<std::uint16_t> splitJointsJointGroupIndices{memRes};
                    Vector<float> splitJointsMultipliers{memRes};
                    splitJointsJointGroupIndices.reserve(splitJointIndices.size());
                    splitJointsMultipliers.reserve(splitJointIndices.size());
                    for (const auto spi : splitJointIndices) {
                        splitJointsJointGroupIndices.push_back(source->getSplitJointsJointGroupIndex(spi));
                        splitJointsMultipliers.push_back(source->getSplitJointsMultiplier(spi));
                    }

                    auto splitAffectedJoints = allAffectedJoints;
                    applySplitJoints(splitAffectedJoints, splitJointsJointGroupIndices, splitJointsMultipliers, source);

                    jointsAffectedByExpressions[splitExpressionIndex].reserve(splitAffectedJoints.size());
                    for (const auto jointIndex : splitAffectedJoints) {
                        jointsAffectedByExpressions[splitExpressionIndex].push_back(jointIndex);
                    }
                }
            }
        }
    }

    void populateSumExpressionFunctionDataWithCorrectives(const Reader* source) {
        populateSumExpressionFunctionDataMappings(source);
        const auto cmxFunctionCount = source->getSumExpressionFunctionCount();
        sumExpressionFunctionExpressionIndicesWithCorrectives.resize(cmxFunctionCount);
        sumExpressionFunctionExpressionMultipliersWithCorrectives.resize(cmxFunctionCount);
        for (std::uint16_t i = 0; i < cmxFunctionCount; ++i) {
            const auto& indices = source->getSumExpressionFunctionExpressionIndices(i);
            const auto& multipliers = source->getSumExpressionFunctionMultipliers(i);
            sumExpressionFunctionExpressionIndicesWithCorrectives[i].assign(indices.begin(), indices.end());
            sumExpressionFunctionExpressionMultipliersWithCorrectives[i].assign(multipliers.begin(), multipliers.end());
            const auto& allSubsets = generateAllSubsets(indices);
            for (const auto& subset : allSubsets) {
                // If there is a corrective expression for a subset of expressions that make up the complex expression,
                // add it to the list of expressions that should be turned on when this complex expression is on.
                if (sumExpressionFunctionDataMappings.find(subset) != sumExpressionFunctionDataMappings.end()) {
                    const auto& data = sumExpressionFunctionDataMappings[subset];
                    const auto correctiveExpressionIndex = data.correctiveExpressionIndex;
                    sumExpressionFunctionExpressionIndicesWithCorrectives[i].push_back(correctiveExpressionIndex);
                    const auto& subsetIndices = stringToExpressionIndices(subset);
                    const float correctiveMultiplier =
                        calculateCorrectiveExpressionMultiplier(subsetIndices, data.expressionMultipliers, indices, multipliers);
                    sumExpressionFunctionExpressionMultipliersWithCorrectives[i].push_back(correctiveMultiplier);
                }
            }
        }
    }

private:
    struct JointGroupData {
        explicit JointGroupData(MemoryResource* memRes_ = nullptr) :
            name{memRes_},
            indices{memRes_} {
        }

        JointGroupData(String<char> name_, Vector<std::uint16_t> indices_) :
            name{std::move(name_)},
            indices{std::move(indices_)} {
        }

        String<char> name;
        Vector<std::uint16_t> indices;
        bool operator<(const JointGroupData& rhs) const {
            return indices < rhs.indices;
        }
    };

    struct RegionDNAJointGroupMapping {
        RegionDNAJointGroupMapping(std::uint16_t index, Vector<std::uint16_t> indices) :
            regionIndex{index},
            dnaJointGroupIndices{std::move(indices)} {
        }

        std::uint16_t regionIndex;
        Vector<std::uint16_t> dnaJointGroupIndices;
    };

    struct CorrectiveToSplitExpressionMapping {
        CorrectiveToSplitExpressionMapping(std::uint16_t index, Vector<std::uint16_t> indices) :
            correctiveExpressionIndex{index},
            splitExpressionIndices{std::move(indices)} {
        }

        std::uint16_t correctiveExpressionIndex;
        Vector<std::uint16_t> splitExpressionIndices;
    };

    // Mapping used for determining which joints are affected by an expression.
    Vector<RegionDNAJointGroupMapping> mappings;
    Vector<CorrectiveToSplitExpressionMapping> correctiveToSplitMappings;

    MemoryResource* memRes;

    std::uint16_t remapRegionIndex(std::uint16_t regionIndex) {
        for (std::uint16_t i = 0; i < mappings.size(); ++i) {
            if (mappings[i].regionIndex == regionIndex) {
                return i;
            }
        }
        return std::numeric_limits<std::uint16_t>::max();
    }

    std::uint16_t remapCorrectiveExpressionIndex(std::uint16_t correctiveExpressionIndex) {
        for (std::uint16_t i = 0; i < correctiveToSplitMappings.size(); ++i) {
            if (correctiveToSplitMappings[i].correctiveExpressionIndex == correctiveExpressionIndex) {
                return i;
            }
        }
        return std::numeric_limits<std::uint16_t>::max();
    }

    void applySplitJoints(Vector<std::uint16_t>& affectedJoints,
                          ConstArrayView<std::uint16_t> splitJointsJointGroupIndices,
                          ConstArrayView<float> splitJointsMultipliers,
                          const Reader* source) {
        Vector<std::uint16_t> nonZeroMultipliedJoints{memRes};
        Vector<std::uint16_t> zeroMultipliedJoints{memRes};
        assert(splitJointsMultipliers.size() == splitJointsJointGroupIndices.size());
        for (std::uint16_t index = 0; index < splitJointsJointGroupIndices.size(); ++index) {
            const auto joints = source->getJointGroupJointIndices(splitJointsJointGroupIndices[index]);
            if (splitJointsMultipliers[index] != 0.0f) {
                nonZeroMultipliedJoints.insert(nonZeroMultipliedJoints.end(), joints.begin(), joints.end());
            } else {
                zeroMultipliedJoints.insert(zeroMultipliedJoints.end(), joints.begin(), joints.end());
            }
        }

        // Sort and remove duplicates.
        std::sort(nonZeroMultipliedJoints.begin(), nonZeroMultipliedJoints.end());
        nonZeroMultipliedJoints.erase(std::unique(nonZeroMultipliedJoints.begin(), nonZeroMultipliedJoints.end()),
                                      nonZeroMultipliedJoints.end());
        std::sort(zeroMultipliedJoints.begin(), zeroMultipliedJoints.end());
        zeroMultipliedJoints.erase(std::unique(zeroMultipliedJoints.begin(), zeroMultipliedJoints.end()),
                                   zeroMultipliedJoints.end());

        Vector<std::uint16_t> difference{memRes};
        std::set_difference(nonZeroMultipliedJoints.begin(),
                            nonZeroMultipliedJoints.end(),
                            zeroMultipliedJoints.begin(),
                            zeroMultipliedJoints.end(),
                            std::inserter(difference, difference.begin()));
        Vector<std::uint16_t> output{memRes};
        std::set_intersection(difference.begin(),
                              difference.end(),
                              affectedJoints.begin(),
                              affectedJoints.end(),
                              std::inserter(output, output.begin()));
        affectedJoints = std::move(output);
    }

    struct StringHash {
        std::size_t operator()(const String<char>& k) const {
            std::uint32_t result = 2166136261u;
            for (std::size_t i = {}; i < k.size(); ++i) {
                result = result ^ static_cast<std::uint32_t>(k[i]);
                result *= 16777619u;
            }
            return result;
        }
    };

    struct SumExpressionFunctionData {
        SumExpressionFunctionData(std::uint16_t corIndex, Vector<float> multipliers) :
            correctiveExpressionIndex{corIndex},
            expressionMultipliers{std::move(multipliers)} {
        }

        explicit SumExpressionFunctionData(MemoryResource* memRes = nullptr) :
            correctiveExpressionIndex{},
            expressionMultipliers{memRes} {
        }

        std::uint16_t correctiveExpressionIndex;
        Vector<float> expressionMultipliers;
    };

    std::unordered_map<String<char>,
                       SumExpressionFunctionData,
                       StringHash,
                       std::equal_to<String<char>>,
                       PolyAllocator<std::pair<const String<char>, SumExpressionFunctionData>>>
        sumExpressionFunctionDataMappings;

    String<char> expressionIndicesString(ConstArrayView<std::uint16_t> expressionIndices) {
        String<char> output{memRes};
        for (std::uint16_t i = 0; i < expressionIndices.size(); ++i) {
            output += std::to_string(expressionIndices[i]).c_str();
            if (i != expressionIndices.size() - 1) {
                output += "_";
            }
        }
        return output;
    }

    void populateSumExpressionFunctionDataMappings(const Reader* source) {
        // Create a mapping between expressions that go into a complex expression, and their multipliers and the corrective
        // expression corresponding to that complex expression. List of expressions in the complex expressions is converted to
        // a string, with indices first being sorted.
        // (key, value) = (expressions string, corrective expression + expression multipliers)
        const auto psdDefCount = source->getPSDDefinitionCount();
        sumExpressionFunctionDataMappings.reserve(source->getSumExpressionFunctionCount());
        for (std::uint16_t i = 0; i < psdDefCount; ++i) {
            const auto cmxIndex = source->getPSDDefinitionComplexExpressionIndex(i);
            const auto corIndex = source->getPSDDefinitionCorrectiveExpressionIndex(i);
            const auto cmxFuncIndex = source->getExpressionFunctionIndex(cmxIndex);
            assert(source->getExpressionFunctionType(cmxIndex) == ExpressionFunctionType::Sum);
            const auto& expressionIndices = source->getSumExpressionFunctionExpressionIndices(cmxFuncIndex);
            Vector<std::uint16_t> sortedExpressionIndices{expressionIndices.begin(), expressionIndices.end(), memRes};
            std::sort(sortedExpressionIndices.begin(), sortedExpressionIndices.end());
            const auto& multipliers = source->getSumExpressionFunctionMultipliers(cmxFuncIndex);
            // Only indices in the string are sorted (used for comparisons later on), multipliers are not sorted.
            const auto key = expressionIndicesString(sortedExpressionIndices);
            if (sumExpressionFunctionDataMappings.find(key) == sumExpressionFunctionDataMappings.end()) {
                Vector<float> multipliersVec{memRes};
                multipliersVec.reserve(multipliers.size());
                multipliersVec.assign(multipliers.begin(), multipliers.end());
                SumExpressionFunctionData data{corIndex, std::move(multipliersVec)};
                sumExpressionFunctionDataMappings.emplace(key, data);
            }
        }
    }

    String<char> concatenate(const String<char>& prev, const String<char>& next) {
        return prev + "_" + next;
    }

    Vector<std::uint16_t> stringToExpressionIndices(const String<char>& expressionsString) {
        const char* delimiter = "_";
        std::size_t currentPos = 0;
        std::size_t currentDelimiterPos = expressionsString.find(delimiter);
        Vector<std::uint16_t> expressionIndices{memRes};
        while (currentDelimiterPos != std::string::npos) {
            const auto substr = expressionsString.substr(currentPos, currentDelimiterPos - currentPos);
            expressionIndices.push_back(static_cast<std::uint16_t>(std::strtoul(substr.c_str(), nullptr, 10)));
            currentPos = currentDelimiterPos + 1u;
            currentDelimiterPos = expressionsString.find(delimiter, currentPos);
        }
        const auto substr = expressionsString.substr(currentPos, currentDelimiterPos);
        expressionIndices.push_back(static_cast<std::uint16_t>(std::strtoul(substr.c_str(), nullptr, 10)));
        return expressionIndices;
    }

    void generateNextSubset(const String<char>& prevSubsetStr,
                            std::uint16_t succedingExpressionIndex,
                            ConstArrayView<std::uint16_t> expressionIndices,
                            Vector<String<char>>& subsets) {
        const auto expressionCount = static_cast<std::uint16_t>(expressionIndices.size());
        if (succedingExpressionIndex < expressionCount) {
            String<char> currentSubsetStr =
                concatenate(prevSubsetStr, std::to_string(expressionIndices[succedingExpressionIndex]).c_str());
            // Do not include the subset containing all expressions.
            if (stringToExpressionIndices(currentSubsetStr).size() == expressionIndices.size()) {
                return;
            }
            subsets.push_back(currentSubsetStr);
            for (std::uint16_t k = 1u; succedingExpressionIndex + k < expressionCount; ++k) {
                generateNextSubset(currentSubsetStr,
                                   static_cast<std::uint16_t>(succedingExpressionIndex + k),
                                   expressionIndices,
                                   subsets);
            }
        }
    }

    Vector<String<char>> generateAllSubsets(ConstArrayView<std::uint16_t> expressionIndices) {
        Vector<String<char>> subsets{memRes};
        const auto expressionCount = static_cast<std::uint16_t>(expressionIndices.size());

        // There are no PSD corrections to turn on if there are only two expressions.
        if (expressionCount < 3) {
            return subsets;
        }

        Vector<std::uint16_t> sortedExpressionIndices{expressionIndices.begin(), expressionIndices.end(), memRes};
        std::sort(sortedExpressionIndices.begin(), sortedExpressionIndices.end());

        // Generate all possible subsets of expressions, starting with 2 expressions, and excluding the subset containing them
        // all. For example:
        // Expressions: a, b, c, d
        // Subsets: ab, ac, ad, bc, bd, cd, abc, abd, acd, bcd
        for (std::uint16_t i = 0; i < expressionCount - 1u; ++i) {
            const auto currentExpression = sortedExpressionIndices[i];
            for (std::uint16_t succedingExpressionIndex = static_cast<std::uint16_t>(i + 1u);
                 succedingExpressionIndex < expressionCount;
                 ++succedingExpressionIndex) {
                generateNextSubset(std::to_string(currentExpression).c_str(),
                                   succedingExpressionIndex,
                                   sortedExpressionIndices,
                                   subsets);
            }
        }

        return subsets;
    }

    float calculateCorrectiveExpressionMultiplier(ConstArrayView<std::uint16_t> subset,
                                                  ConstArrayView<float> subsetMultipliers,
                                                  ConstArrayView<std::uint16_t> superset,
                                                  ConstArrayView<float> supersetMultipliers) {
        // In order to define how a multiplier for a corrective expression is calculated, we will introduce the following:
        // 'E1E2..Em_cor' - a corrective expression for a complex expression that is a combination of expressions: E1, E2, ...
        // Em (subset)
        // 'E1E2..En_cmx' - a complex expression that is a combination of expressions: E1, E2, ... En, m < n (superset)
        // for which the above corrective expression is turned on
        // 'meiE1E2..Ej' - a multiplier for expression Ei, in combination E1E2..Ej
        //
        // The multiplier for corrective expression 'E1E2..Em_cor', in complex expression 'E1E2..En_cmx' is calculated as:
        // me1e2..emE1E2..En = (me1E1E2..En / me1E1E2..Em) * (me2E1E2..En / me2E1E2..Em) * ... * (memE1E2..En / memE1E2..Em)
        // i.e. it is a product of multiplier values in the superset (E1, E2, .. En) for each expression in the subset (E1,
        // E2, .. Em),
        // mapped from range [0.0, multipler_value_for_expression_in_the_subset] to range [0.0, 1.0].
        //
        // Mapping a value from range [0.0, X] to range [0.0, 1.0] translates to multiplying that value with 1 / X,
        // i.e. 1 / multipler_value_for_expression_in_the_subset
        // For expression 'Ei' in the subset, its term in the product becomes:
        // meiE1E2..En / meiE1E2..Em
        //
        //
        // Example:
        // Complex expression: ABCD_cmx
        // Valid combinations: ABD_cor, AB_cor, BD_cor
        // ABCD_cmx = A * maABCD + B * mbABCD + C * mcABCD + D * mdABCD + ABD_cor * mabdABCD + AB_cor * mabABCD + BD_cor *
        // mbdABCD
        // 1. mabdABCD = (maABCD / maABD) * (mbABCD / mbABD) * (mdABCD / mdABD)
        // 2. mabABCD = (maABCD / maAB) * (mbABCD / mbAB)
        // 3. mbdABCD = (mbABCD / mbBD) * (mdABCD / mdBD)
        //
        // Superset multipliers: maABCD, mbABCD, mcABCD, mdABCD
        // Multipliers to calculate: mabdABCD, mabABCD, mbdABCD
        // Subset multiplers: maABD, mbABD, mdABD, maAB, mbAB, mbBD, mdBD
        float result = 1.0f;
        for (std::uint16_t i = 0; i < subset.size(); ++i) {
            for (std::uint16_t j = 0; j < superset.size(); ++j) {
                if (subset[i] == superset[j]) {
                    const float supersetMultiplier = supersetMultipliers[j];
                    const float subsetMultiplier = subsetMultipliers[i];
                    result *= (supersetMultiplier / subsetMultiplier);
                    break;
                }
            }
        }
        return result;
    }
};

}  // namespace rdf
