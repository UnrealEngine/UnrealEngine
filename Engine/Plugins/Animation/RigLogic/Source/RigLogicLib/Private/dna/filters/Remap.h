// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dna/TypeDefs.h"
#include "dna/utils/Extd.h"

namespace dna {

template<typename T>
inline void remap(T originalCount, const UnorderedSet<T>& keptIndices, UnorderedMap<T, T>& mapping) {
    for (T oldIndex{}, newIndex{}; oldIndex < originalCount; ++oldIndex) {
        if (extd::contains(keptIndices, oldIndex)) {
            mapping.insert({oldIndex, newIndex});
            ++newIndex;
        }
    }
}

// The index `oldIndex` was remapped to. A file can name an index the mapping holds no entry for: the lookup then
// answers 0 and sets `malformed`, which refuses the read.
template<typename T>
inline T remapped(const UnorderedMap<T, T>& mapping, T oldIndex, bool& malformed) {
    const auto it = mapping.find(oldIndex);
    if (it == mapping.end()) {
        malformed = true;
        return {};
    }
    return it->second;
}

}  // namespace dna
