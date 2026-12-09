// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Settings/EngineIdentitySettings.h"
#include "Provenance/Settings/ProvenanceThumbnailSettings.h"
#include "Provenance/Settings/SensitiveDataSettings.h"

namespace UE::AssetProvenance
{
/** A copy of UProvenanceSettings, safe to read on any thread. @see IAssetProvenanceModule::GetSettingsSnapshot */
struct FProvenanceSettingsSnapshot
{
	/** @see UProvenanceSettings::GetEngineIdentity */
	FEngineIdentitySettings EngineIdentity;

	/** @see UProvenanceSettings::GetThumbnails */
	FProvenanceThumbnailSettings Thumbnails;

	/** @see UProvenanceSettings::GetSensitiveData */
	FSensitiveDataSettings SensitiveData;
};
}
