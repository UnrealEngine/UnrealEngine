// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "ProvenanceLineage/ViewModels/LineageActionItem.h"

namespace UE::AssetProvenanceUI
{
/** One manifest on the asset's parent chain, as the lineage displays it. */
struct FLineageManifestItem
{
	/** "Manifest 5 (latest)", "Manifest 4", ..., "Manifest 1 (base)". */
	FText Name;

	TOptional<FText> Title;

	/** The newest time among the manifest's actions. */
	TOptional<FDateTime> TimeUtc;

	/** Whether this is the manifest still being built, whose changes no signature covers yet. */
	bool bIsUnsigned = false;

	/** Newest first. Excludes hidden action types. */
	TArray<FLineageActionItem> Actions;
};
}
