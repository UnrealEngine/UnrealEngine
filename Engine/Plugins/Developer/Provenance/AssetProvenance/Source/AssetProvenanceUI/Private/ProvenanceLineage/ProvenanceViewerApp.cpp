// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/ProvenanceViewerApp.h"

namespace UE::AssetProvenanceUI
{
FProvenanceViewerApp::FProvenanceViewerApp(const TAttribute<const AssetProvenance::IProvenanceReader*>& InReader)
	: ViewModels(InReader)
	, CommandBinder(ViewModels)
{
}
}
