// Copyright Epic Games, Inc. All Rights Reserved.

#include "Provenance/AssetUserData/ProvenanceAssetUserData.h"

bool UProvenanceAssetUserData::IsEditorOnly() const
{
	// Provenance is authoring data: it is read when inspecting or exporting an asset, both of which only happen in the
	// editor. Saying so here keeps the blobs out of cooked packages, because the arrays that hold asset user data are
	// regular properties that would otherwise cook.
	return true;
}
