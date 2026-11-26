// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"

namespace UE::AssetProvenanceUI
{
/** One step of a navigation path. */
struct FProvenanceCrumb
{
	/** Index into the viewer's IProvenanceReader. */
	int32 ManifestIndex = INDEX_NONE;

	/** What the navigation bar shows for this step. */
	FText Title;
};

/** One entry of the navigation history. */
struct FProvenanceLocation
{
	/** Unique among the entries of one FProvenanceNavigationViewModel, and never reused. */
	int32 Id = INDEX_NONE;

	/** The root manifest first, the displayed manifest last. Never empty. */
	TArray<FProvenanceCrumb> Crumbs;
};
}
