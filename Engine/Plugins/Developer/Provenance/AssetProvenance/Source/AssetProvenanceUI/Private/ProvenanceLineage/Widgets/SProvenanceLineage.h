// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;
class FProvenanceNavigationViewModel;
struct FLineageManifestItem;

/**
 * Displays one lineage: a manifest and the manifests on its parent chain, newest first, as they were when this was
 * built. The newest manifest starts expanded.
 */
class SProvenanceLineage : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SProvenanceLineage)
		: _IsIngredient(false)
		{}
		/** Whether the lineage is an ingredient's rather than the viewed asset's own. */
		SLATE_ARGUMENT(bool, IsIngredient)
	SLATE_END_ARGS()

	/** @param InRootManifestIndex The newest manifest of the lineage, as an index into the viewer's reader. */
	void Construct(
		const FArguments& InArgs,
		const TSharedRef<FProvenanceLineageViewModel>& InViewModel,
		const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel,
		int32 InRootManifestIndex
		);

private:

	TSharedRef<SWidget> MakeHeader(TConstArrayView<FLineageManifestItem> InManifests, bool bInIsIngredient) const;

	/** @param InManifests Kept by the manifest widgets, for their copy menus. */
	TSharedRef<SWidget> MakeManifestList(
		const TSharedRef<const TArray<FLineageManifestItem>>& InManifests,
		const TSharedRef<FProvenanceLineageViewModel>& InViewModel,
		const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
		) const;
};
}
