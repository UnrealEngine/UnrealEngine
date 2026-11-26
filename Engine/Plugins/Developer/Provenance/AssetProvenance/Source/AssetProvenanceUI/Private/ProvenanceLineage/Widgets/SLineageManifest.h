// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;

/** One manifest of the lineage, collapsed by default. Expanding it lists the manifest's actions. */
class SLineageManifest : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SLineageManifest) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FProvenanceLineageViewModel>& InViewModel, int32 InManifestIndex);

private:

	TSharedPtr<FProvenanceLineageViewModel> ViewModel;

	/** Index into the view model's GetManifests. */
	int32 ManifestIndex = INDEX_NONE;

	TSharedRef<SWidget> MakeHeader() const;
	TSharedRef<SWidget> MakeBody() const;
};
}
