// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"

namespace UE::AssetProvenanceUI
{
/** One ingredient an action names, as the lineage displays it. Empty texts hide their line. */
struct FLineageIngredientItem
{
	/** The ingredient's label, else its manifest's title, else "Untitled ingredient". Never empty. */
	FText Title;

	/** How the ingredient relates to the asset, e.g. "Placed into the content". */
	FText Relationship;
	FText RelationshipTooltip;

	/** Quoted, and a single line. */
	FText Description;

	/** The description as the manifest records it, line breaks included. Empty when Description is. */
	FString DescriptionFullText;

	/** The manifest the ingredient carries, as an index into the viewer's reader, or INDEX_NONE if it carries none. */
	int32 ManifestIndex = INDEX_NONE;
};
}
