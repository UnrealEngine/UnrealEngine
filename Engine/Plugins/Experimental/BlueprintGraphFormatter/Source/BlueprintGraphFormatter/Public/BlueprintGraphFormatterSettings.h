// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "BlueprintGraphFormatterSettings.generated.h"

/** How pure input nodes are arranged around the node that consumes them. */
UENUM()
enum class EBlueprintGraphFormatterInputMode : uint8
{
	/** Inputs sit left of their consumer in a dependency tree, level with the pin they feed. */
	Expanded,
	/** Inputs form left-aligned columns below and left of their consumer, in pin order. */
	Stacked,
};

/**
 * Tunable parameters for the Blueprint graph formatter.
 * Spacing values are in grid units unless the tooltip says otherwise.
 */
UCLASS(config = EditorPerProjectUserSettings, MinimalAPI, meta = (DisplayName = "Blueprint Graph Formatter"))
class UBlueprintGraphFormatterSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UBlueprintGraphFormatterSettings();

	//~ UDeveloperSettings
	virtual FName GetContainerName() const override { return TEXT("Editor"); }
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
	virtual FName GetSectionName() const override { return TEXT("BlueprintGraphFormatter"); }
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;

	/** Graph units per grid cell. Every formatted node position is a multiple of this (LAYOUT-002). */
	UPROPERTY(config, EditAnywhere, Category = "Grid and Spacing", meta = (ClampMin = 1, UIMin = 1, UIMax = 64))
	int32 GridSize = 16;

	/** Gap between a node's right edge and the next node on its execution chain (LAYOUT-003). */
	UPROPERTY(config, EditAnywhere, Category = "Grid and Spacing", meta = (ClampMin = 0, UIMin = 0, UIMax = 16))
	int32 ExecGapX = 2;

	/** Gap between an input node's right edge and the left edge of the node it feeds (LAYOUT-006). */
	UPROPERTY(config, EditAnywhere, Category = "Grid and Spacing", meta = (ClampMin = 0, UIMin = 0, UIMax = 16))
	int32 InputGapX = 2;

	/** Vertical gap between nodes stacked in a column: stacked inputs and overlap pushes (LAYOUT-004). */
	UPROPERTY(config, EditAnywhere, Category = "Grid and Spacing", meta = (ClampMin = 0, UIMin = 0, UIMax = 16))
	int32 StackGapY = 1;

	/** Vertical gap between stacked execution branches: a Branch's second output or a Sequence's later outputs below the chain above them (LAYOUT-004). */
	UPROPERTY(config, EditAnywhere, Category = "Grid and Spacing", meta = (ClampMin = 0, UIMin = 0, UIMax = 16))
	int32 BranchGapY = 5;

	/** Snap every formatted node to the grid (LAYOUT-002). Exec-straightened Y values stay exact. */
	UPROPERTY(config, EditAnywhere, Category = "Features")
	bool bSnapToGrid = true;

	/** Walk execution chains from each event and lay nodes out left to right with straight exec wires (LAYOUT-001/003, WIRE-001). */
	UPROPERTY(config, EditAnywhere, Category = "Features")
	bool bLayoutExecChains = true;

	/** Place pure and getter input nodes relative to the nodes that consume them (LAYOUT-006/007, WIRE-002). */
	UPROPERTY(config, EditAnywhere, Category = "Features")
	bool bPlaceInputs = true;

	/** Expanded or stacked input placement for every consumer; in expanded mode the last node of an exec chain still hangs its getters below it. */
	UPROPERTY(config, EditAnywhere, Category = "Features", meta = (EditCondition = "bPlaceInputs"))
	EBlueprintGraphFormatterInputMode InputPlacementMode = EBlueprintGraphFormatterInputMode::Expanded;

	/** Push overlapping input nodes and reroutes down until nothing intersects (LAYOUT-005). */
	UPROPERTY(config, EditAnywhere, Category = "Features")
	bool bResolveOverlaps = true;

	/** Resize comment boxes to their contained nodes plus padding (COMMENT-002). */
	UPROPERTY(config, EditAnywhere, Category = "Features")
	bool bFitCommentBoxes = true;

	/** Turn on the zoomed-out bubble on every fitted comment box (COMMENT-004). */
	UPROPERTY(config, EditAnywhere, Category = "Features", meta = (EditCondition = "bFitCommentBoxes"))
	bool bShowCommentBubbles = true;

	/** Left-align event blocks and their comment boxes into one column (LAYOUT-008, COMMENT-005). */
	UPROPERTY(config, EditAnywhere, Category = "Features")
	bool bStackEventBlocks = true;

	/** Order event blocks top to bottom by the team's categories: initialization and destruct, input overrides, gameplay, user input, visualization (LAYOUT-009). Off keeps the current vertical order. */
	UPROPERTY(config, EditAnywhere, Category = "Features", meta = (EditCondition = "bStackEventBlocks"))
	bool bSortEventsByCategory = true;

	/** Insert reroute nodes on any wire that would otherwise pass through a node, and move or remove reroutes the wire no longer needs; reroutes on a wire that reaches a node the format leaves in place are never touched (WIRE-003, WIRE-004). */
	UPROPERTY(config, EditAnywhere, Category = "Features")
	bool bRouteWiresWithReroutes = true;

	/**
	 * The most nodes one run of reroutes may span horizontally.
	 * A wire whose reroutes would span more, or overlap each other, is left direct and reported (WIRE-004).
	 */
	UPROPERTY(config, EditAnywhere, Category = "Features", meta = (EditCondition = "bRouteWiresWithReroutes", ClampMin = 0, UIMin = 0, UIMax = 8))
	int32 MaxRerouteSpanNodes = 2;

	/**
	 * Give each consumer farther than MaxRerouteSpanNodes from a single variable Get its own Get (WIRE-005), in one undo step.
	 * Literals, Validated Gets and Gets with input pins are never copied.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Features", meta = (EditCondition = "bRouteWiresWithReroutes"))
	bool bDuplicateSingleNodeGetters = true;

	/** Horizontal padding between contained nodes and the comment box edge. */
	UPROPERTY(config, EditAnywhere, Category = "Comment Boxes", meta = (ClampMin = 0, UIMin = 0, UIMax = 16))
	int32 CommentPaddingX = 2;

	/** Padding between the bottom of the title bar and the topmost contained node. */
	UPROPERTY(config, EditAnywhere, Category = "Comment Boxes", meta = (ClampMin = 0, UIMin = 0, UIMax = 16))
	int32 CommentPaddingTop = 2;

	/** Padding between the bottommost contained node and the comment box edge. */
	UPROPERTY(config, EditAnywhere, Category = "Comment Boxes", meta = (ClampMin = 0, UIMin = 0, UIMax = 16))
	int32 CommentPaddingBottom = 2;

	/** Vertical gap between consecutive comment boxes in the event column (COMMENT-005). */
	UPROPERTY(config, EditAnywhere, Category = "Event Blocks", meta = (ClampMin = 0, UIMin = 0, UIMax = 32))
	int32 CommentStackGapY = 4;

	/** Vertical gap between consecutive event blocks when either has no comment box (LAYOUT-008). */
	UPROPERTY(config, EditAnywhere, Category = "Event Blocks", meta = (ClampMin = 0, UIMin = 0, UIMax = 32))
	int32 EventColumnGapY = 4;

	/** Reserved for a future per-consumer mode switch. Not used in this version. */
	UPROPERTY(config, EditAnywhere, Category = "Inputs", AdvancedDisplay, meta = (ClampMin = 1))
	int32 StackInputsWhenMoreThan = 3;

	/** Log every block and every moved node in the Output Log. A one-line summary and warnings are always logged. */
	UPROPERTY(config, EditAnywhere, Category = "Diagnostics", AdvancedDisplay, meta = (DisplayName = "Detailed Log"))
	bool bLogSummary = false;
};
