// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"

namespace UE::AssetProvenanceUI
{
/** One action of a manifest, as the lineage displays it. Empty texts hide their line, and empty tooltips hide their tooltip. */
struct FLineageActionItem
{
	/** Counts down within the manifest: the newest action has the highest number. */
	int32 Number = 0;
	FText NumberTooltip;

	/** What was done, e.g. "Edited". */
	FText ActionName;
	FText ActionTooltip;

	/** How the work was performed, e.g. "Altered existing content". */
	FText SourceType;
	FText SourceTypeTooltip;

	/** The AI model of an AI action. */
	FText ModelName;
	FText ModelTooltip;

	/** The prompt of an AI action, otherwise the description of the action. A single line. */
	FText Detail;
	FText DetailTooltip;

	TOptional<FDateTime> TimeUtc;
};
}
