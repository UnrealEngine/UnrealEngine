// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "genesplicer/types/Aliases.h"

namespace gs4 {

// The DNA reader bounds-checks its access arguments but not the stored index contents or the length parity between the
// separately stored arrays it returns. A crafted .dna can therefore drive out-of-bounds reads and writes while raw
// genes or gene pools are built from it. This validates that a single reader is internally self-consistent - every
// stored index stays within the count the same reader reports, and parallel arrays share a length - so consumers can
// build from it without going out of bounds. Returns false for a null or malformed reader.
bool dnaReaderDataValid(const Reader* reader);

}  // namespace gs4
