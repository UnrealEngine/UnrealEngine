// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Containers/ArrayView.h"

namespace UE::Mutable::Private
{
    class FMesh;

	/** Extract all vertices that have a layout block from the passed list on the given channel. */
    void MeshExtractLayoutBlock(FMesh* Result, const FMesh* Source, uint32 LayoutIndex, TArrayView<uint64> BlockIds, bool& bOutSuccess);

	/** Extract all vertices that have a valid layout block on the given channel. */
	void MeshExtractLayoutBlock(FMesh* Result, const FMesh* Source, uint32 LayoutIndex, bool& bOutSuccess);
}
