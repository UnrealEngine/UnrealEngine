// Copyright Epic Games, Inc. All Rights Reserved.

#include "Provenance/Settings/ThumbnailSettingsUtils.h"

#include "AssetProvenanceModule.h"

namespace UE::AssetProvenance::ThumbnailSettingsUtils
{
FProvenanceThumbnailSettings GetThumbnailSettings()
{
	return FAssetProvenanceModule::GetChecked().GetSettingsSnapshot().Thumbnails;
}

bool AreThumbnailsAllowed()
{
	return GetThumbnailSettings().bAllowThumbnails;
}
}
