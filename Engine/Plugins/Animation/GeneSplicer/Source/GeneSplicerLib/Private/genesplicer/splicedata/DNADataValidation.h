// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// GenePoolInterface is an alias for GenePool::Impl, so it cannot be forward declared.
#include "genesplicer/dna/DNA.h"
#include "genesplicer/splicedata/genepool/GenePoolInterface.h"
#include "genesplicer/types/Aliases.h"

#include <cstdint>

namespace gs4 {

class RawGenes;

// The DNA reader bounds-checks its access arguments but not the stored index contents or the length parity between the
// separately stored arrays it returns. A crafted .dna can therefore drive out-of-bounds reads and writes while raw
// genes or gene pools are built from it. This validates that a single reader is internally self-consistent - every
// stored index stays within the count the same reader reports, and parallel arrays share a length - so consumers can
// build from it without going out of bounds. Returns false for a null or malformed reader.
bool dnaReaderDataValid(const Reader* reader);

// Self-consistency of each side is not enough for the joint behavior splice: it takes its loop bound and its
// destination row geometry from the base archetype while taking the write extent and every per-joint buffer from the
// pool, and neither reader knows about the other. This validates that pairing - a base archetype and one gene pool
// that each passed their own checks can still be unspliceable together. The base archetype must already be
// accustomized against the pool, because a group's row count only becomes final then. Returns false if splicing the
// pair would write outside the base archetype's joint group values or read past the pool's per-joint arrays.
bool baseArchetypeCompatible(const RawGenes& baseArchetype, const GenePoolInterface* genePool, MemoryResource* memRes);

// The blend shape splice walks the pool's buckets by the base archetype's targets and offsets each target's delta
// buffers by bucket vertex indices the pool bounds by its own vertex count. Returns false unless the mesh's targets
// are as many as the pool's and each holds the pool's vertex count of deltas: such a pool is left out of the mesh,
// by the splice and by the merge of its vertex indices into the base archetype alike.
bool blendShapeTargetsCompatible(ConstArrayView<RawBlendShapeTarget> baseTargets,
                                 const GenePoolInterface* genePool,
                                 std::uint16_t meshIndex);

// Pools registered on one SpliceData are spliced together, and the skin weight splice reads every pool's blocks with
// the first pool's per-vertex joint layout. Returns false if the two pools would be admitted to the same mesh (equal
// skin row counts) with different per-vertex joint indices there.
bool skinWeightLayoutsCompatible(const GenePoolInterface* lhs, const GenePoolInterface* rhs);

}  // namespace gs4
