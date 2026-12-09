// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BlueprintGraphFormatterApi.h"
#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "BlueprintGraphFormatterToolset.generated.h"

class UBlueprint;

/** Tally of what a format call did to each graph it considered. */
USTRUCT(BlueprintType)
struct FBlueprintGraphFormatSummary
{
	GENERATED_BODY()

	/** Graphs whose node positions or comment boxes changed. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatterToolset")
	int32 Formatted = 0;

	/** Graphs that already matched the standard. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatterToolset")
	int32 AlreadyFormatted = 0;

	/** Graphs that were not eligible, such as empty or read-only graphs. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatterToolset")
	int32 Skipped = 0;

	/** Graphs whose computed layout could not be written back. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatterToolset")
	int32 Failed = 0;

	/** One line per skipped or failed graph: the graph name and the reason. */
	UPROPERTY(BlueprintReadWrite, Category = "BlueprintGraphFormatterToolset")
	TArray<FString> Problems;
};

/**
 * Formats Blueprint graphs to the team coding standard, the same layout as the Format Graph key.
 * Works on any Blueprint asset, including Widget Blueprints and function libraries, without an open editor.
 */
UCLASS(BlueprintType, MinimalAPI)
class UBlueprintGraphFormatterToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Formats one event, function, or macro graph and marks the Blueprint dirty. Does not save.
	 * Lays out every block in the graph again. After adding nodes to a graph that already has a layout, call
	 * FormatNodes with the new nodes instead, so the blocks you did not touch stay where they are.
	 * @param Blueprint The Blueprint, Widget Blueprint, or function library that owns the graph.
	 * @param GraphName The graph's name, such as EventGraph or a function name.
	 * @return What happened to the graph.
	 */
	UFUNCTION(meta = (AICallable), Category = "BlueprintGraphFormatterToolset")
	static FBlueprintGraphFormatSummary FormatGraph(UBlueprint* Blueprint, const FString& GraphName);

	/**
	 * Formats every event, function, and macro graph in the Blueprint and marks it dirty. Does not save.
	 * Lays out every block in every graph again, so use it for a full reformat. After adding nodes to existing
	 * graphs, call FormatNodes on each graph you changed instead.
	 * @param Blueprint The Blueprint, Widget Blueprint, or function library to format.
	 * @return Per-outcome counts across all of its graphs.
	 */
	UFUNCTION(meta = (AICallable), Category = "BlueprintGraphFormatterToolset")
	static FBlueprintGraphFormatSummary FormatAllGraphs(UBlueprint* Blueprint);

	/**
	 * Formats only the execution blocks that contain the given nodes, the way the Format Graph key does with a
	 * selection. Every other block keeps its position, so adding to an existing graph leaves the rest of the diff
	 * untouched. Marks the Blueprint dirty. Does not save.
	 * @param Blueprint The Blueprint, Widget Blueprint, or function library that owns the graph.
	 * @param GraphName The graph's name, such as EventGraph or a function name.
	 * @param Nodes Nodes of that graph, typically the ones just added. One node per block to format is enough.
	 * @return What happened to the graph. Skipped, with the reason, when no execution block contains any of the nodes.
	 */
	UFUNCTION(meta = (AICallable), Category = "BlueprintGraphFormatterToolset")
	static FBlueprintGraphFormatSummary FormatNodes(UBlueprint* Blueprint, const FString& GraphName, const TArray<UEdGraphNode*>& Nodes);

	/**
	 * Measures every node of one graph the way the formatter does, without changing anything: drawn size, where
	 * wires attach to each pin, comment title bars and comment bubbles.
	 * @param Blueprint The Blueprint, Widget Blueprint, or function library that owns the graph.
	 * @param GraphName The graph's name, such as EventGraph or a function name.
	 * @return One entry per node, in the graph's node order.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "BlueprintGraphFormatterToolset")
	static TArray<FBlueprintGraphNodeLayout> GetNodeLayouts(UBlueprint* Blueprint, const FString& GraphName);
};
