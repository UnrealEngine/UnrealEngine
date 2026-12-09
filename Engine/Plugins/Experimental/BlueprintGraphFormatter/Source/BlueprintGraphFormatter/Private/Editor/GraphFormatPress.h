// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/GraphSnapshot.h"

struct FActiveGraphContext;

/** What one Format Graph press measured, computed and wrote. */
struct FGraphFormatPressResult
{
	FGraphSnapshot Snapshot;
	FLayoutResult Layout;
	/** Nodes the press changed. Zero when nothing was written. */
	int32 NumChanged = 0;
	/** Nodes whose size or pin positions were estimated because no widget could be measured. */
	int32 NumEstimated = 0;
};

/**
 * The one Format Graph pipeline: measure, lay out, write back. The key, the toolbar, the console command and every
 * MCP tool run it, so each of them produces the same graph, reroutes included.
 */
class FGraphFormatPress
{
public:
	/** Formats Context.Graph, scoped to Context.Selection when it is not empty. Writes nothing for an empty graph. */
	static FGraphFormatPressResult Run(const FActiveGraphContext& Context, const FFormatParams& Params);
};
