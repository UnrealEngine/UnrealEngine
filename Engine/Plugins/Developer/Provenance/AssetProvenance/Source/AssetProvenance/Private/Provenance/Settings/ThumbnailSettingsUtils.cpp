// Copyright Epic Games, Inc. All Rights Reserved.

#include "Provenance/Settings/ThumbnailSettingsUtils.h"

#include "Provenance/Settings/ProvenanceSettings.h"
#include "Provenance/Settings/ProvenanceThumbnailSettings.h"

namespace UE::AssetProvenance::ThumbnailSettingsUtils
{
const FProvenanceThumbnailSettings& GetThumbnailSettings()
{
	return GetDefault<UProvenanceSettings>()->Thumbnails;
}

bool AreThumbnailsAllowed()
{
	return GetThumbnailSettings().bAllowThumbnails;
}
}
