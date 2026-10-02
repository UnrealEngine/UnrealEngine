// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UEdGraph;
class UEdGraphNode;

namespace UE::GraphDsl::BlueprintDsl
{
	class FBlueprintDslOps;

	/** Lay out a Blueprint graph with the shared layered engine. PinnedPaths never move;
	 *  RestrictIslandOf limits layout to one entry island anchored at AnchorPos. */
	bool LayoutGraph(FBlueprintDslOps& Ops, UEdGraph* Graph,
		const TArray<UEdGraphNode*>& EntryNodesInBandOrder, const TSet<FString>& PinnedPaths,
		UEdGraphNode* RestrictIslandOf, const TOptional<FIntPoint>& AnchorPos, FString& OutError);
}
