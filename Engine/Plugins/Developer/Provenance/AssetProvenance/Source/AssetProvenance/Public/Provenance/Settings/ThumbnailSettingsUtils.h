// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Provenance/Settings/ProvenanceThumbnailSettings.h"

/** Reads what the project settings say about thumbnails. */
namespace UE::AssetProvenance::ThumbnailSettingsUtils
{
/** @return The project's thumbnail settings as last published. Any thread. @see UProvenanceSettings::GetThumbnails */
ASSETPROVENANCE_API FProvenanceThumbnailSettings GetThumbnailSettings();

/** @return Whether a thumbnail may be recorded. Check before encoding one, since IManifestBuilder::SetThumbnail refuses it otherwise. */
ASSETPROVENANCE_API bool AreThumbnailsAllowed();
}
