// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;

/** Displays an asset's lineage: the manifests on its parent chain, newest first. */
class SProvenanceLineage : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SProvenanceLineage) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FProvenanceLineageViewModel>& InViewModel);

private:

	TSharedPtr<FProvenanceLineageViewModel> ViewModel;

	TSharedRef<SWidget> MakeManifestList() const;
};
}
