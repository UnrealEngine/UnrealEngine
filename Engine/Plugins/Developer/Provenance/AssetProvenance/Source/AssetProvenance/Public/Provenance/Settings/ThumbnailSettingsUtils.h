// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

struct FProvenanceThumbnailSettings;

/** Reads what the project settings say about thumbnails. */
namespace UE::AssetProvenance::ThumbnailSettingsUtils
{
/** @return The project's thumbnail settings. @see UProvenanceSettings::Thumbnails */
ASSETPROVENANCE_API const FProvenanceThumbnailSettings& GetThumbnailSettings();

/** @return Whether a thumbnail may be recorded. Check before encoding one, since IManifestBuilder::SetThumbnail refuses it otherwise. */
ASSETPROVENANCE_API bool AreThumbnailsAllowed();
}
