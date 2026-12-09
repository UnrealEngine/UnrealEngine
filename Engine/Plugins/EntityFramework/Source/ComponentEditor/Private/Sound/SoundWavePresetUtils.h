// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "UObject/SoftObjectPtr.h"

class UMetaSoundSource;

namespace UE::SoundWavePresetUtils
{
	/**
	 * Prompts for a save location (defaulting to InDefaultPackagePath, or the first sound wave's folder when empty) and creates a MetaSound Source preset of InPresetBase (found under USoundComponentEditorSettings::PresetBaseFolders)
	 * that plays InSoundWaveAssets (assigned to the preset base's WaveAsset array input, or only the first one when the preset base exposes a single
	 * WaveAsset input; the preset is named after the first one), then builds the Verse assets digest and scripts so the preset's generated
	 * sound_component subclass exists.
	 * The sound waves themselves are only loaded once the user has confirmed the save dialog.
	 * Returns the created preset's asset data, or unset when the user cancels or any step fails; the preset asset may already exist on disk when a
	 * later step (naming, Verse build) failed. Successes and failures are reported to the user.
	 */
	TOptional<FAssetData> CreateMetaSoundPresetFromSoundWaves(TConstArrayView<FAssetData> InSoundWaveAssets, const TSoftObjectPtr<UMetaSoundSource>& InPresetBase, const FString& InDefaultPackagePath);
}
