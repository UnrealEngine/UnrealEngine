// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraph.h"

#include "UAFAnimTreeEdGraph.generated.h"

#define UE_API UAFANIMNODEUNCOOKEDONLY_API

class UUAFAnimTreeEdGraphOutputNode;

namespace UE::UAF
{
	class UUAFAnimTree;
}

/**
 * The node graph an anim tree is authored in
 *
 * Owned by UUAFAnimTree_EditorData, so it is editor-only and never cooks. The graph is the authoritative
 * description of the tree; compilation bakes it down into the asset's NodeDesc for the runtime to read.
 */
UCLASS(MinimalAPI)
class UUAFAnimTreeEdGraph : public UEdGraph
{
	GENERATED_BODY()

public:
	/** Whether the graph has been edited since it was last baked into the asset's NodeDesc. */
	UPROPERTY()
	bool bModifiedSinceCompile = false;

	/** The non-deletable output node, or null on a graph whose default nodes have not been created yet. */
	UE_API UUAFAnimTreeEdGraphOutputNode* FindOutputNode() const;

	/** The anim tree this graph compiles into. */
	UE_API UE::UAF::UUAFAnimTree* GetAnimTree() const;

	/**
	 * Records that the graph no longer matches the baked NodeDesc, and asks the asset to recompile if auto compile
	 * is on. Prefer this over setting bModifiedSinceCompile directly - on its own that flag only updates the toolbar.
	 */
	UE_API void MarkModifiedForCompile();

	// UObject interface
	UE_API virtual void PostEditUndo() override;
};

#undef UE_API
