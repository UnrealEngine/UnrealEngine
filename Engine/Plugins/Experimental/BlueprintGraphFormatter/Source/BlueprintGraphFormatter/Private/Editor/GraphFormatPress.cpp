// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GraphFormatPress.h"

#include "ActiveGraphResolver.h"
#include "GraphFormatterApplier.h"
#include "Layout/GraphFormatterCore.h"
#include "Layout/GraphSnapshotBuilder.h"
#include "SlateGraphGeometryProvider.h"

FGraphFormatPressResult FGraphFormatPress::Run(const FActiveGraphContext& Context, const FFormatParams& Params)
{
	FGraphFormatPressResult Press;

	// Without a panel the provider builds node widgets off screen, and only estimates when Slate cannot render.
	FSlateGraphGeometryProvider Geometry(Context.Panel);
	FGraphSnapshotBuilder::Build(Context.Graph, Context.Selection, Geometry, Press.Snapshot);
	for (const FFormatNode& Node : Press.Snapshot.Nodes)
	{
		Press.NumEstimated += Node.bUsedHeuristicGeometry ? 1 : 0;
	}
	if (Press.Snapshot.Nodes.IsEmpty())
	{
		return Press;
	}

	FGraphFormatterCore::Format(Press.Snapshot, Params, Press.Layout);
	Press.NumChanged = FGraphFormatterApplier::Apply(Context, Press.Snapshot, Press.Layout);
	return Press;
}
