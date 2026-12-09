// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "ProvenanceLineage/ViewModels/LineageIngredientItem.h"

namespace UE::AssetProvenanceUI
{
/** What the detail of an action shows. */
enum class ELineageDetailKind : uint8
{
	None,
	Prompt,
	Description
};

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

	/** None when Detail is empty. */
	ELineageDetailKind DetailKind = ELineageDetailKind::None;

	/** The prompt or description as the manifest records it, line breaks included. Empty when there is none, as for a withheld prompt. */
	FString DetailFullText;

	TOptional<FDateTime> TimeUtc;

	/** What the action names as its ingredients, except the version it continues and its prompt. Empty hides the expander. */
	TArray<FLineageIngredientItem> Ingredients;
};
}
