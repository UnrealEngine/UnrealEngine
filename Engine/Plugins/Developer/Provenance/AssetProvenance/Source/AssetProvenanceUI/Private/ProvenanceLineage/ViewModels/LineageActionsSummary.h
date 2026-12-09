// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

namespace UE::AssetProvenanceUI
{
struct FLineageManifestItem;

/**
 * Returns the actions of InManifest on one line, oldest first, for debugging. Each action is its name, followed by its
 * quoted prompt or description and its ingredients when it has them, e.g.
 * Opened, Transcoded ("Transcoded from PNG"), Created ("A maple leaf"; ingredients: leaf.png, stem.png).
 * Returns "(no actions)" when InManifest lists none.
 */
FString MakeManifestActionsSummary(const FLineageManifestItem& InManifest);

/** Returns one line per manifest of InManifests, oldest first: the manifest's name and title, a colon, and MakeManifestActionsSummary. */
FString MakeLineageActionsSummary(TConstArrayView<FLineageManifestItem> InManifests);
}
