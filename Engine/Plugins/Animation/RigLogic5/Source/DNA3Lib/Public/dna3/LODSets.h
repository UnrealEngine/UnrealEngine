// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"
#include "dna3/views/Descriptor.h"

#include <n2io/TypeDefs.h>

#include <arrayview/ArrayView.h>

#include <cstddef>
#include <cstdint>

namespace dna3 {

// The span of no LOD: what a chunk stating no LOD states.
constexpr LODRange kNoLOD{1u, 0u};

// One chunk's set: the LODs of `span` but its `gaps`, canonical - ascending,
// each inside the span, not reversed, past its predecessor by a LOD at
// least. `gaps` ends with the LODSets that handed it.
struct LODSet {
    LODRange span;
    av::ConstArrayView<LODRange> gaps;

    bool activeAt(std::uint32_t lod) const {
        if (lod < span.first || lod > span.last) {
            return false;
        }
        for (const LODRange& gap : gaps) {
            if (lod < gap.first) {
                return true;
            }
            if (lod <= gap.last) {
                return false;
            }
        }
        return true;
    }
};

// The descriptor's LOD columns read once, interpreted as each chunk's set.
// It points into the image: a structural edit, clean, fetch, evict or load
// of the fragment ends it - take it again. A typed read, as a column is.
class LODSets {
public:
    // States nothing: no descriptor held Ready.
    LODSets() = default;
    // The one resolution; creates nothing. A read-write descriptor converts
    // to the read-only one this takes (the view's access narrowing).
    DNA3API explicit LODSets(const Descriptor<ReadOnly>& descriptor);

    // The length of lodSpans: the chunks a set is stated for.
    std::size_t numChunks() const {
        return lodSpans_.size();
    }

    // Chunk `chunk`'s set, kNoLOD past lodSpans. False, `*set` kNoLOD, where
    // its gaps cannot be read: a gap column empty beside the other or ending
    // before the chunk, a slice not inside lodGaps, more than kMaxNumLODs
    // gaps, or no canonical list - so any gap under a span stating no LOD. A
    // null `set`: false.
    bool setOf(n2io::UnitId chunk, LODSet* set) const {
        if (set == nullptr) {
            return false;
        }
        *set = LODSet{kNoLOD, {}};
        if (chunk >= lodSpans_.size()) {
            return true;
        }
        const LODRange span = lodSpans_[chunk];
        if (lodGapLengths_.size() == 0u) {
            if (lodGapOffsets_.size() != 0u) {
                return false;
            }
            set->span = span;
            return true;
        }
        if (chunk >= lodGapOffsets_.size() || chunk >= lodGapLengths_.size()) {
            return false;
        }
        const std::uint32_t offset = lodGapOffsets_[chunk];
        const std::uint32_t length = lodGapLengths_[chunk];
        const std::size_t pool = lodGaps_.size();
        // More than kMaxNumLODs gaps is refused: the bound keeps each read of a
        // set within it where unpacked columns alias every chunk onto one long
        // slice.
        if (offset > pool || length > pool - offset || length > kMaxNumLODs) {
            return false;
        }
        const av::ConstArrayView<LODRange> gaps{lodGaps_.data() + offset, length};
        std::uint64_t floor = span.first;
        for (const LODRange& gap : gaps) {
            if (gap.first > gap.last || gap.first <= floor || gap.last >= span.last) {
                return false;
            }
            floor = std::uint64_t{gap.last} + 1u;
        }
        *set = LODSet{span, gaps};
        return true;
    }

    // setOf of every chunk of lodSpans.
    bool readable() const {
        if (lodGapOffsets_.size() == 0u && lodGapLengths_.size() == 0u) {
            return true;
        }
        LODSet set{};
        for (std::size_t chunk = 0u; chunk < lodSpans_.size(); ++chunk) {
            if (!setOf(static_cast<n2io::UnitId>(chunk), &set)) {
                return false;
            }
        }
        return true;
    }

private:
    av::ConstArrayView<LODRange> lodSpans_;
    av::ConstArrayView<LODRange> lodGaps_;
    av::ConstArrayView<std::uint32_t> lodGapOffsets_;
    av::ConstArrayView<std::uint32_t> lodGapLengths_;
};

}  // namespace dna3
