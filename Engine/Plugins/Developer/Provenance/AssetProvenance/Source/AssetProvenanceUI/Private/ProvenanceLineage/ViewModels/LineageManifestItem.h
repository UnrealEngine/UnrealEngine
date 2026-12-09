// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** What the manifest states about listing every action, e.g. "stated complete". Empty hides it, as for an unstated claim. */
	FText AllActionsIncluded;
	FText AllActionsIncludedTooltip;

	/** Newest first. Excludes hidden action types. */
	TArray<FLineageActionItem> Actions;
};
}
