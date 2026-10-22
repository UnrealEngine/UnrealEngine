// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"

namespace UE::Doodle
{

struct FDoodleErasers;
struct FGeometryPrimitiveCache;

/** Hashes everything BuildPrimitiveErase reads of the erasers at the given indices. Returns 0 only when there are none. */
uint32 HashErasers(const FDoodleErasers& InErasers, TConstArrayView<int32> InEraserIndices);

/**
 * Builds the erase field of one primitive into its cache entry, from the erasers at the given indices.
 * The erasers must all erase that primitive, in the order they were made. The entry's geometry must already be built.
 * The hash must be HashErasers of all the given erasers.
 */
void BuildPrimitiveErase(FGeometryPrimitiveCache& InOutEntry, const FDoodleErasers& InErasers, TConstArrayView<int32> InEraserIndices, uint32 InEraseHash);

} // UE::Doodle
