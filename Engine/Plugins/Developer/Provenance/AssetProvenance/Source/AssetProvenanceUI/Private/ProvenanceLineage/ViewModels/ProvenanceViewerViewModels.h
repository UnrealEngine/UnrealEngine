// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"

namespace UE::AssetProvenance { class IProvenanceReader; }

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;
class FProvenanceNavigationViewModel;

/** Every view model of the provenance viewer. */
struct FProvenanceViewerViewModels
{
	/** Owns the displayed path and the back / forward history. */
	const TSharedRef<FProvenanceNavigationViewModel> NavigationViewModel;

	/** Reads what the lineage of each location shows. */
	const TSharedRef<FProvenanceLineageViewModel> LineageViewModel;

	/** Starts at the active manifest of InReader. A null reader yields no manifests. */
	explicit FProvenanceViewerViewModels(const TAttribute<const AssetProvenance::IProvenanceReader*>& InReader);
};
}
