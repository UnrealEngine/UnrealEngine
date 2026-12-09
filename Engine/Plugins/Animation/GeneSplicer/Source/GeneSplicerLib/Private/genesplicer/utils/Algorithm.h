// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "genesplicer/TypeDefs.h"
#include "genesplicer/types/Aliases.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstdint>
#include <iterator>
#include <type_traits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

template<typename T, typename OutIter, typename std::enable_if<std::is_unsigned<T>::value, bool>::type = true>
OutIter mergeIndices(ConstArrayView<ConstArrayView<T>> multipleIndices,
                     T maximumIndex,
                     OutIter outputIter,
                     MemoryResource* memRes) {
    // In size_t: for a 16-bit index type an inclusive maximum of 65535 is the whole space, and T would wrap it to 0.
    const std::size_t maximumSize = static_cast<std::size_t>(maximumIndex) + 1u;
    DynArray<char> contains{maximumSize, cFalse, memRes};
    // Callers merge index arrays from two independently sized sources (a gene pool and the base archetype DNA), each
    // validated against its own bound, and nothing cross-checks the two - so an index can legitimately pass its own
    // validator and still fall outside this buffer. Dropping it is correct: there is no slot it could refer to.
    const auto mark = [&contains, maximumSize](T index) {
        if (index < maximumSize) {
            contains[index] = cTrue;
        }
    };
    for (auto indices : multipleIndices) {
        std::for_each(indices.begin(), indices.end(), mark);
    }
    auto dest = outputIter;
    for (std::size_t i = 0u; i < maximumSize; i++) {
        if (contains[i]) {
            *dest = static_cast<T>(i);
            ++dest;
        }
    }
    return dest;
}

// Same merge, but skips every index already recorded in `merged` and records the ones it emits. Callers that merge
// the same index space in several passes (one per LOD) use this so an index emitted by an earlier pass is not emitted
// again, which would both duplicate it and overrun a destination sized for the union.
template<typename T, typename OutIter, typename std::enable_if<std::is_unsigned<T>::value, bool>::type = true>
OutIter mergeIndices(ConstArrayView<ConstArrayView<T>> multipleIndices,
                     T maximumIndex,
                     OutIter outputIter,
                     DynArray<char>& merged,
                     MemoryResource* memRes) {
    // In size_t: for a 16-bit index type an inclusive maximum of 65535 is the whole space, and T would wrap it to 0.
    const std::size_t maximumSize = static_cast<std::size_t>(maximumIndex) + 1u;
    // The caller sizes `merged` for the same index space, but an assert is no guard in release: grow it instead of
    // indexing past it.
    if (merged.size() < maximumSize) {
        merged.resize(maximumSize, cFalse);
    }
    DynArray<char> contains{maximumSize, cFalse, memRes};
    const auto mark = [&contains, maximumSize](T index) {
        if (index < maximumSize) {
            contains[index] = cTrue;
        }
    };
    for (auto indices : multipleIndices) {
        std::for_each(indices.begin(), indices.end(), mark);
    }
    auto dest = outputIter;
    for (std::size_t i = 0u; i < maximumSize; i++) {
        if (contains[i] && !merged[i]) {
            merged[i] = cTrue;
            *dest = static_cast<T>(i);
            ++dest;
        }
    }
    return dest;
}

template<typename T, typename OutIter, typename std::enable_if<std::is_unsigned<T>::value, bool>::type = true>
OutIter mergeIndices(ConstArrayView<T> indices,
                     ConstArrayView<T> otherIndices,
                     T maximumIndex,
                     OutIter outputIter,
                     MemoryResource* memRes) {
    std::array<ConstArrayView<T>, 2u> multipleIndices{indices, otherIndices};
    return mergeIndices({multipleIndices.data(), multipleIndices.size()}, maximumIndex, outputIter, memRes);
}

template<typename T>
static void inverseMapping(ConstArrayView<T> indices, ArrayView<T> inverseIndices) {
    assert(indices.size() == 0 || *std::max_element(indices.begin(), indices.end()) < inverseIndices.size());
    for (std::uint16_t i = 0; i < indices.size(); i++) {
        inverseIndices[indices[i]] = i;
    }
}

inline fmat4 extractTranslationMatrix(const fmat4& transformationMatrix) {
    auto t = fmat4::identity();
    t(3, 0) = transformationMatrix(3, 0);
    t(3, 1) = transformationMatrix(3, 1);
    t(3, 2) = transformationMatrix(3, 2);
    return t;
}

inline fmat4 extractRotationMatrix(const fmat4& transformationMatrix) {
    auto r = transformationMatrix;
    r(3, 0) = 0.0f;
    r(3, 1) = 0.0f;
    r(3, 2) = 0.0f;
    return r;
}

inline fvec3 extractTranslationVector(const fmat4& transformationMatrix) {
    return {transformationMatrix(3, 0), transformationMatrix(3, 1), transformationMatrix(3, 2)};
}

inline frad3 extractRotationVector(const fmat4& transformationMatrix) {
    frad3 angle{};
    const auto r = extractRotationMatrix(transformationMatrix);
    const auto r02 = r(0, 2);
    if (r02 < 1.0f) {
        if (r02 > -1.0f) {
            angle[0] = tdm::frad{std::atan2(r(1, 2), r(2, 2))};
            angle[1] = tdm::frad{std::asin(-r02)};
            angle[2] = tdm::frad{std::atan2(r(0, 1), r(0, 0))};
        } else {
            angle[0] = tdm::frad{std::atan2(-r(2, 1), r(1, 1))};
            angle[1] = tdm::frad{static_cast<float>(tdm::pi() / 2.0f)};
            angle[2] = tdm::frad{0};
        }
    } else {
        angle[0] = tdm::frad{-std::atan2(-r(2, 1), r(1, 1))};
        angle[1] = tdm::frad{static_cast<float>(-tdm::pi() / 2.0f)};
        angle[2] = tdm::frad{0};
    }
    return angle;
}

}  // namespace gs4
