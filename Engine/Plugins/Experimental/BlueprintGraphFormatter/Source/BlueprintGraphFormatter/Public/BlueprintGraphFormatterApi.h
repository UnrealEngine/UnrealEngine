// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraphPin.h"

#include "BlueprintGraphFormatterApi.generated.h"

class UEdGraph;
class UEdGraphNode;

/** What formatting one graph did. */
enum class EGraphFormatOutcome : uint8
{
	/** Node positions or comment boxes changed. */
	Formatted,
	/** The graph already matched the standard. */
	AlreadyFormatted,
	/** The graph was not eligible: empty, read-only, or not a Blueprint graph. */
	Skipped,
	/** The layout was computed but could not be written back. */
	Failed,
};

struct FGraphFormatReport
{
	EGraphFormatOutcome Outcome = EGraphFormatOutcome::Skipped;

	/** Why the graph was skipped or failed. Empty otherwise. */
	FString Reason;
};

/** One drawn pin of a measured node. */
USTRUCT(BlueprintType)
struct FBlueprintGraphPinLayout
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	FString Name;

	/** Index among the node's pins of the same direction that are not hidden; the same id BlueprintToolset uses. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	int32 IndexId = 0;

	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	TEnumAsByte<EEdGraphPinDirection> Direction = EGPD_Input;

	/**
	 * Where wires meet the node, in graph units from its top-left corner: the node's left edge for inputs and right
	 * edge for outputs, on the pin's vertical center. A reroute's horizontal center.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	FVector2D AttachPoint = FVector2D::ZeroVector;
};

/** One node as the formatter sees it: the geometry the Format Graph layout works from. */
USTRUCT(BlueprintType)
struct FBlueprintGraphNodeLayout
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	TObjectPtr<UEdGraphNode> Node = nullptr;

	/** Top-left corner in graph units. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	FIntPoint Position = FIntPoint::ZeroValue;

	/** Drawn width and height in graph units. A comment box reports its stored box size. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	FVector2D Size = FVector2D::ZeroVector;

	/** Pins that are drawn. Empty for comment boxes. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	TArray<FBlueprintGraphPinLayout> Pins;

	/** Comment boxes only: height of the title bar measured down from the box's top edge. 0 elsewhere. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	float CommentTitleBarHeight = 0.0f;

	/** Height of the shown comment bubble, which hangs above the node's top edge. 0 when no bubble is shown. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	float BubbleHeight = 0.0f;

	/** True when the size or a pin row is a heuristic estimate because no widget could be measured. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatter")
	bool bEstimated = false;
};

/**
 * Runs Format Graph without a focused editor or any input, through the same pipeline as the Format Graph key.
 * The graph ends up exactly as a press leaves it, with the same reroutes added and removed.
 */
class FBlueprintGraphFormatterApi
{
public:
	/**
	 * Formats the whole graph and marks its Blueprint package dirty when anything changed. Never saves.
	 * Measures nodes from the open graph panel when one exists, else from node widgets built off screen. Sizes are
	 * estimated only when Slate cannot render (commandlets), and that is logged.
	 */
	BLUEPRINTGRAPHFORMATTER_API static FGraphFormatReport FormatGraph(UEdGraph* Graph);

	/**
	 * Formats only the execution blocks that contain a node in Selection, the way the Format Graph key does with
	 * selected nodes; every other block keeps its position. An empty Selection formats the whole graph.
	 * @return Skipped, with a reason, when no execution block contains any selected node.
	 */
	BLUEPRINTGRAPHFORMATTER_API static FGraphFormatReport FormatGraph(UEdGraph* Graph, const TSet<UEdGraphNode*>& Selection);

	/**
	 * Measures every node the way FormatGraph would, without changing the graph. Same sources: the open graph
	 * panel when one exists, else node widgets built off screen, else the heuristic (flagged per entry).
	 * @return One entry per valid node, in the graph's node order. Empty for a null graph.
	 */
	BLUEPRINTGRAPHFORMATTER_API static TArray<FBlueprintGraphNodeLayout> MeasureGraph(UEdGraph* Graph);
};
