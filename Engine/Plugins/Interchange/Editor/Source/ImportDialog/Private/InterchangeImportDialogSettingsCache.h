// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"

class UInterchangeImportPresetAsset;
class UInterchangePipelineBase;

/**
 * Stores/Restores the settings in the Import UI into the user's editor config file
 *
 * Since the Import Dialog works with a Transient Preset Asset, every setting would be lost when the Window is closed otherwise
 *
 * Entries are stored using a key per preset to avoid any collisions, 
 * values are serialized with the same helpers the preset asset uses on its own contents.
 */
class FInterchangeImportDialogSettingsCache
{
public:
	/**
	 * Saves the different settings held by the preset (Translator/Pipeline/Build settings).
	 * @param Pipelines The pipelines the dialog handed to its details views.
	 *                  These are duplicates from the ones owned by the preset, they hold the changes made by the user
	 */
	static void Save(const FSoftObjectPath& SourcePresetPath, const UInterchangeImportPresetAsset& PresetAsset, const TArray<TObjectPtr<UInterchangePipelineBase>>& Pipelines);

	/**
	 * Restores the settings that Save last recorded for this preset onto the preset and pipelines.
	 * @return true if at least one restored setting differs from the preset's own value.
	 */
	static bool Restore(const FSoftObjectPath& SourcePresetPath, UInterchangeImportPresetAsset& PresetAsset, const TArray<TObjectPtr<UInterchangePipelineBase>>& Pipelines);

	/** Clears any settings that was recorded for a preset, so that it opens on its own values again. */
	static void Clear(const FSoftObjectPath& SourcePresetPath, const UInterchangeImportPresetAsset& PresetAsset);
};
