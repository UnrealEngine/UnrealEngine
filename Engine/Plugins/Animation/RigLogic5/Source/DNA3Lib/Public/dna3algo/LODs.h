// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dna3algo/Defs.h"
#include "dna3algo/Types.h"

#include <dna3/Fragment.h>
#include <dna3/LODSets.h>

#include <n2io/TypeDefs.h>

#include <cstdint>

namespace dna3algo {

// Writes `numLODs` (N) and the four LOD columns of `fragment`'s descriptor,
// creating the unit, in the standard layout, a pure function of N: chunk c
// below N states [0, c]; chunk N states dna3::kNoLOD (the objects no LOD
// uses keep their id); chunk N + l states [l, l] for 0 < l < N. No chunk has
// a gap: the gap columns are written empty, the packed form of a pool
// holding none. N = 0 states no chunk: the fragment's Partitioned units
// then are active at no LOD. It overwrites: whatever sets the fragment stated, it states these
// after the call; any other ranges are written through the raw columns of
// dna3::Descriptor. Ok with `data` the chunks stated, 2N; NullArgument for
// a null `fragment`, ImmutableBacking on a backing that is not Mutable and
// InvalidTarget for N past
// dna3::kMaxNumLODs, nothing written; ResizeFailed where a column cannot be
// resized, the descriptor then partly written.
DNA3ALGO_API Result setLODRanges(dna3::Fragment* fragment, std::uint32_t numLODs);

// The one order of chunks by the LODs they state, coarsest first: whether
// chunk `aId` stating `a` orders before chunk `bId` stating `b`. A set
// reaching the higher last LOD first, then the one whose first LOD is
// higher, then the higher unit id; a set stating no LOD after every set
// stating one, among themselves by unit id alone. The gaps take no part. A
// strict weak ordering over (set, unit id) pairs.
inline bool coarser(const dna3::LODSet& a, n2io::UnitId aId, const dna3::LODSet& b, n2io::UnitId bId) {
    const bool aAny = a.span.first <= a.span.last;
    const bool bAny = b.span.first <= b.span.last;
    if (aAny != bAny) {
        return aAny;
    }
    if (aAny && a.span.last != b.span.last) {
        return a.span.last > b.span.last;
    }
    if (aAny && a.span.first != b.span.first) {
        return a.span.first > b.span.first;
    }
    return aId > bId;
}

}  // namespace dna3algo
