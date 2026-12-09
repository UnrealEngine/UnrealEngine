// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "genesplicer/TypeDefs.h"
#include "genesplicer/dna/Aliases.h"
#include "genesplicer/splicedata/rawgenes/RawGenesUtils.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstdint>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

struct JointGroupOutputIndicesMerger {
public:
    JointGroupOutputIndicesMerger(ConstArrayView<std::uint16_t> jointIndices_, MemoryResource* memRes_) :
        memRes{memRes_},
        jointIndices{jointIndices_},
        outputIndices{memRes_},
        lods{memRes_} {
    }

    void add(const RawJointGroup& jointGroup) {
        add(ConstArrayView<std::uint16_t>{jointGroup.outputIndices}, ConstArrayView<std::uint16_t>{jointGroup.lods});
    }

    void add(ConstArrayView<std::uint16_t> outputIndices_, ConstArrayView<std::uint16_t> lods_) {
        outputIndices.push_back(outputIndices_);
        lods.push_back(lods_);
    }

    void reserve(std::uint16_t size) {
        outputIndices.reserve(size);
        lods.reserve(size);
    }

    template<typename TOutputIndicesOuputIter, typename ULODReverseOutputIter>
    TOutputIndicesOuputIter merge(TOutputIndicesOuputIter outputIndicesIter, ULODReverseOutputIter lodsOnePastLast) {
        Vector<ConstArrayView<std::uint16_t>> outputIndicesForLODVec{outputIndices.size(), {}, memRes};
        ArrayView<ConstArrayView<std::uint16_t>> outputIndicesForLOD{outputIndicesForLODVec};
        // jointIndices can be empty for a degenerate joint group; std::max_element would dereference end() (UB), so
        // treat an empty group as a zero-width output-index space.
        // (max joint + 1) * 9 outgrows the uint16 output index space above joint 7280; the space itself is the bound
        // then, since no output index can name anything beyond it.
        const std::uint32_t outputSpace =
            jointIndices.size() == 0u
                ? 0u
                : (static_cast<std::uint32_t>(*std::max_element(jointIndices.begin(), jointIndices.end())) + 1u) * 9u;
        const auto maxOutputIndex =
            static_cast<std::uint16_t>(std::min<std::uint32_t>(outputSpace, std::numeric_limits<std::uint16_t>::max()));

        // Readers may place the same output index at different LODs. Each index is emitted once, at the lowest-detail
        // LOD any reader assigns it, so the merged list stays a set and never outgrows the union it was sized for.
        DynArray<char> merged{static_cast<std::size_t>(maxOutputIndex) + 1u, cFalse, memRes};
        auto onePastLastAdded = outputIndicesIter;
        for (std::size_t lodIdxPlusOne = lods[0].size(); lodIdxPlusOne > 0; --lodIdxPlusOne) {
            auto lodIdx = static_cast<std::uint16_t>(lodIdxPlusOne - 1u);

            for (std::uint16_t i = 0; i < outputIndices.size(); i++) {
                outputIndicesForLOD[i] = getOutputIndicesIntroducedByLOD(outputIndices[i], lods[i], lodIdx);
            }
            onePastLastAdded = mergeIndices({outputIndicesForLOD}, maxOutputIndex, onePastLastAdded, merged, memRes);
            lodsOnePastLast--;
            *lodsOnePastLast = static_cast<std::uint16_t>(std::distance(outputIndicesIter, onePastLastAdded));
        }
        return onePastLastAdded;
    }

private:
    MemoryResource* memRes;
    ConstArrayView<std::uint16_t> jointIndices;
    Vector<ConstArrayView<std::uint16_t>> outputIndices;
    Vector<ConstArrayView<std::uint16_t>> lods;
};

}  // namespace gs4
