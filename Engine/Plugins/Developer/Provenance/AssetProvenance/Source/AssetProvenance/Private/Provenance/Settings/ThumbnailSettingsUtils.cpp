// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
