// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UEdGraph;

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

/** Runs the Format Graph layout on a graph without a focused editor, a selection, or any input. */
class FBlueprintGraphFormatterApi
{
public:
	/**
	 * Formats the whole graph and marks its Blueprint package dirty when anything changed. Never saves.
	 * Measures nodes from the open graph panel when one exists, else from node widgets built off screen. Sizes are
	 * estimated only when Slate cannot render (commandlets), and that is logged.
	 */
	BLUEPRINTGRAPHFORMATTER_API static FGraphFormatReport FormatGraph(UEdGraph* Graph);
};
