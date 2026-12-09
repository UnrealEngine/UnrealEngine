// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/genepool/JointBehaviorPool.h"

#include "genesplicer/TypeDefs.h"
#include "genesplicer/splicedata/genepool/SingleJointBehavior.h"
#include "genesplicer/splicedata/rawgenes/JointGroupOutputIndicesMerger.h"
#include "genesplicer/splicedata/rawgenes/RawGenesUtils.h"
#include "genesplicer/types/Aliases.h"
#include "genesplicer/types/BlockStorage.h"
#include "genesplicer/types/Matrix.h"
#include "genesplicer/types/VariableWidthMatrix.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

JointBehaviorPool::JointBehaviorPool(MemoryResource* memRes_) :
    memRes{memRes_},
    jointValues{memRes},
    inIndices{memRes},
    outIndices{memRes},
    LODs{memRes} {
}

JointBehaviorPool::JointBehaviorPool(const Reader* deltaArchetype, ConstArrayView<const Reader*> dnas, MemoryResource* memRes_) :
    memRes{memRes_},
    jointValues{memRes},
    inIndices{memRes},
    outIndices{memRes},
    LODs{memRes} {

    const std::size_t jointGroupCount = deltaArchetype->getJointGroupCount();
    if (jointGroupCount == 0) {
        return;
    }
    LODs.reserve(jointGroupCount, jointGroupCount * deltaArchetype->getDBMaxLOD());
    const auto rawControlCount = static_cast<std::size_t>(deltaArchetype->getRawControlCount());
    const auto psdCount = static_cast<std::size_t>(deltaArchetype->getPSDCount());
    inIndices.reserve(jointGroupCount, rawControlCount + psdCount);
    const std::size_t jointCount = deltaArchetype->getJointCount();
    const std::size_t maxOutputCount = jointCount * 9ul;
    outIndices.reserve(jointGroupCount, maxOutputCount);
    jointValues.resize(jointCount);

    Vector<std::uint16_t> outputIndicesHolder{maxOutputCount, {}, memRes};

    for (std::uint16_t jntGroupIdx = 0; jntGroupIdx < jointGroupCount; jntGroupIdx++) {
        inIndices.appendRow(deltaArchetype->getJointGroupInputIndices(jntGroupIdx));
        LODs.appendRow(deltaArchetype->getJointGroupLODs(jntGroupIdx).size());
        JointGroupOutputIndicesMerger merger{deltaArchetype->getJointGroupJointIndices(jntGroupIdx), memRes};
        for (auto dna : dnas) {
            merger.add(dna->getJointGroupOutputIndices(jntGroupIdx), dna->getJointGroupLODs(jntGroupIdx));
        }
        merger.add(deltaArchetype->getJointGroupOutputIndices(jntGroupIdx), deltaArchetype->getJointGroupLODs(jntGroupIdx));
        merger.merge(outputIndicesHolder.begin(), LODs[jntGroupIdx].end());
        outIndices.appendRow({outputIndicesHolder.data(), LODs[jntGroupIdx][0u]});

        for (auto outIdx : outIndices[jntGroupIdx]) {
            auto archValues = getJointValuesForOutputIndex(deltaArchetype, jntGroupIdx, outIdx);
            Vector<ConstArrayView<float>> dnaBlock{dnas.size(), {}, memRes};
            std::transform(dnas.begin(), dnas.end(), dnaBlock.begin(), [jntGroupIdx, outIdx](const Reader* dna) {
                return getJointValuesForOutputIndex(dna, jntGroupIdx, outIdx);
            });
            auto inputCount = static_cast<std::uint16_t>(inIndices[jntGroupIdx].size());
            auto outPos = static_cast<std::uint8_t>(outIdx % 9);
            auto jointIndex = static_cast<std::uint16_t>(outIdx / 9);
            jointValues[jointIndex].setValues(inputCount, outPos, archValues, {dnaBlock.data(), dnaBlock.size()});
        }
    }

    LODs.shrinkToFit();
    inIndices.shrinkToFit();
    outIndices.shrinkToFit();
}

ConstArrayView<SingleJointBehavior> JointBehaviorPool::getJointValues() const {
    return {jointValues.data(), jointValues.size()};
}

const VariableWidthMatrix<std::uint16_t>& JointBehaviorPool::getInputIndices() const {
    return inIndices;
}

const VariableWidthMatrix<std::uint16_t>& JointBehaviorPool::getOutputIndices() const {
    return outIndices;
}

const VariableWidthMatrix<std::uint16_t>& JointBehaviorPool::getLODs() const {
    return LODs;
}

std::uint16_t JointBehaviorPool::getJointGroupCount() const {
    return static_cast<std::uint16_t>(inIndices.rowCount());
}

bool JointBehaviorPool::isValid(std::uint32_t jointCount, std::uint16_t dnaCount) const {
    // Validate independently serialized row layouts before using group counts or slices.
    if (!outIndices.hasValidRowRange()) {
        return false;
    }
    // Splicing counts input groups; accustomizing counts output groups.
    if (!inIndices.hasValidRowRange() || (inIndices.rowCount() != outIndices.rowCount())) {
        return false;
    }
    // Merging indexes LODs per output group and subtracts adjacent bounds to slice the output rows.
    if (!LODs.hasValidRowRange() || (LODs.rowCount() < outIndices.rowCount())) {
        return false;
    }
    for (std::size_t grpIdx = 0u; grpIdx < outIndices.rowCount(); grpIdx++) {
        std::size_t previousLOD = outIndices[grpIdx].size();
        for (const auto lod : LODs[grpIdx]) {
            if (lod > previousLOD) {
                return false;
            }
            previousLOD = lod;
        }
    }
    // Each output index selects both a joint value and a row in the jointCount-wide offsets table.
    const std::uint32_t valuesCount = static_cast<std::uint32_t>(jointValues.size());
    const std::uint32_t jointBound = (valuesCount < jointCount) ? valuesCount : jointCount;
    const std::uint32_t outputIndexBound = jointBound * 9u;
    for (std::size_t grpIdx = 0u; grpIdx < outIndices.rowCount(); grpIdx++) {
        for (const auto outIndex : outIndices[grpIdx]) {
            if (outIndex >= outputIndexBound) {
                return false;
            }
        }
    }
    // Masked-out behavior has no groups; otherwise the splicer visits every joint.
    if (inIndices.rowCount() > 0u) {
        if (jointValues.size() < jointCount) {
            return false;
        }
        constexpr std::uint8_t outputOffsetCount = 9u;
        for (const auto& jointValue : jointValues) {
            const auto outputOffsets = jointValue.getOutputOffsets();
            const std::size_t valueBlockCount = jointValue.getValues().size();
            if (jointValue.getTranslationCount() > outputOffsets.size()) {
                return false;
            }
            // Unused positions remain empty; populated positions must cover every DNA column.
            for (const auto& valueBlocks : jointValue.getValues()) {
                if (!valueBlocks.hasValidShape()) {
                    return false;
                }
                if ((valueBlocks.rowCount() != 0u) && (valueBlocks.columnCount() < dnaCount)) {
                    return false;
                }
            }
            bool seenOffsets[outputOffsetCount]{};
            for (const auto outputOffset : outputOffsets) {
                if ((outputOffset >= outputOffsetCount) || (outputOffset >= valueBlockCount)) {
                    return false;
                }
                // Each position is applied once; duplicates can also overflow the splicer's uint8_t loop counter.
                if (seenOffsets[outputOffset]) {
                    return false;
                }
                seenOffsets[outputOffset] = true;
                // A named empty block underflows the kernel's partial-tail block bound.
                if (jointValue.getValues()[outputOffset].rowCount() == 0u) {
                    return false;
                }
            }
        }
    }
    return true;
}

}  // namespace gs4
