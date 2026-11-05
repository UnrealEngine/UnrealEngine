// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Viewer/ProvenanceViewModel.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

namespace UE::AssetProvenanceUI
{
/** A read-only timeline of one asset's provenance: its versions newest first, then what its ingredients carried in. */
class SProvenanceViewer : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SProvenanceViewer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, FProvenanceView InView);

private:

	static void AddManifest(SVerticalBox& InBox, const FProvenanceManifestView& InManifest);
};
}
