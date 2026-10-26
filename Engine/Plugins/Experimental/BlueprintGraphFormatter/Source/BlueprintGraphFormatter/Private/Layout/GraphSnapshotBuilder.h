// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GraphSnapshot.h"

class IGraphGeometryProvider;
class UEdGraph;
class UEdGraphNode;

/** Reads a UEdGraph into the plain snapshot the layout core works on. The only Layout file that touches UObjects. */
class FGraphSnapshotBuilder
{
public:
	/** An empty selection means every node is movable. */
	static void Build(const UEdGraph* Graph, const TSet<UEdGraphNode*>& Selection, IGraphGeometryProvider& Geometry, FGraphSnapshot& OutSnapshot);
};
