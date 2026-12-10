// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GraphCompiler.h"

#if WITH_EDITOR
/**
 * Streaming filters apply to whole cells, so a cell must not mix entities with different filters. Splits every cell
 * that does into one cell per set of filter groups, then records on every cell the filters of its entities
 * (FCellNode::Filters).
 *
 * Runs on composed cells (after FProcLHGrid) and before any processor that moves content between cells
 * (FProcMergeAssets).
 */
class FProcSplitFilters : public FGraphCompiler::IProcessor
{
public:
	virtual bool Execute(const FGraphCompiler& InCompiler, FGraphCompiler::FIntermediateGraphTree& InOutIGT) override;
};
#endif // WITH_EDITOR
