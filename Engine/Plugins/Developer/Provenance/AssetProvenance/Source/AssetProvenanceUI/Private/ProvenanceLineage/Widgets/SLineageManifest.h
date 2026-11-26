// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;
class FProvenanceNavigationViewModel;
struct FLineageManifestItem;

/** One manifest of the lineage. Expanding it lists the manifest's actions. */
class SLineageManifest : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SLineageManifest)
		: _InitiallyExpanded(false)
		{}
		/** Whether the manifest starts expanded. */
		SLATE_ARGUMENT(bool, InitiallyExpanded)
	SLATE_END_ARGS()

	/** @param InManifest Read during construction only. */
	void Construct(
		const FArguments& InArgs,
		const FLineageManifestItem& InManifest,
		const TSharedRef<FProvenanceLineageViewModel>& InViewModel,
		const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
		);

private:

	TSharedPtr<FProvenanceLineageViewModel> ViewModel;

	TSharedPtr<FProvenanceNavigationViewModel> NavigationViewModel;

	TSharedRef<SWidget> MakeHeader(const FLineageManifestItem& Manifest) const;
	TSharedRef<SWidget> MakeBody(const FLineageManifestItem& Manifest) const;
};
}
