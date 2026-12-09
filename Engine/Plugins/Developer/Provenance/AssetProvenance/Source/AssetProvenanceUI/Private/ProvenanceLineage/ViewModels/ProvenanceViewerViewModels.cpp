// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/ViewModels/ProvenanceViewerViewModels.h"

#include "Provenance/Interface/Read/IProvenanceReader.h"
#include "ProvenanceLineage/ViewModels/LineageItemBuilder.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceCrumb.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceNavigationViewModel.h"
#include "ProvenanceLineage/ViewModels/ProvenanceLineageViewModel.h"

namespace UE::AssetProvenanceUI::ProvenanceViewerViewModelsDetail
{
static FProvenanceCrumb MakeRootCrumb(const TAttribute<const AssetProvenance::IProvenanceReader*>& InReader)
{
	const AssetProvenance::IProvenanceReader* const Reader = InReader.Get();
	const int32 ActiveIndex = Reader ? Reader->GetActiveManifestIndex() : INDEX_NONE;

	FProvenanceCrumb Root;
	Root.ManifestIndex = ActiveIndex;
	Root.Title = MakeManifestCrumbTitle(Reader, ActiveIndex);
	return Root;
}
}

namespace UE::AssetProvenanceUI
{
FProvenanceViewerViewModels::FProvenanceViewerViewModels(const TAttribute<const AssetProvenance::IProvenanceReader*>& InReader)
	: NavigationViewModel(MakeShared<FProvenanceNavigationViewModel>(ProvenanceViewerViewModelsDetail::MakeRootCrumb(InReader)))
	, LineageViewModel(MakeShared<FProvenanceLineageViewModel>(InReader))
{
}
}
