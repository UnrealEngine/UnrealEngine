// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"

#include "SoundComponentEditorSettings.generated.h"

/** A folder offering its MetaSound Sources as preset bases when sound waves are dropped onto an entity. */
USTRUCT(meta = (PythonType))
struct FPresetBaseFolder
{
	GENERATED_BODY()

	// Searched recursively for MetaSound Sources. Preset bases must expose a WaveAsset (array) input for the dropped waves.
	UPROPERTY(EditAnywhere, Category = "Preset Bases", meta = (ContentDir))
	FDirectoryPath Path;

	// Heading shown above this folder's MetaSounds in the preset base menu; the folder name is used when empty.
	UPROPERTY(EditAnywhere, Category = "Preset Bases")
	FString Label;
};

/** Project settings for authoring sound components in the editor. */
UCLASS(config = Editor, defaultconfig, meta = (DisplayName = "Sound Component Editor", PythonType))
class USoundComponentEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	// UDeveloperSettings interface overrides
	virtual FName GetCategoryName() const override { return FName("Plugins"); }

	// Every MetaSound Source found under these folders is offered as a preset base when sound waves are dropped onto an entity, one menu section per folder.
	UPROPERTY(EditAnywhere, config, Category = "Preset Bases")
	TArray<FPresetBaseFolder> PresetBaseFolders{ FPresetBaseFolder{ .Path = FDirectoryPath{ .Path = TEXT("/Metasound/DefaultAssets/Sources") }, .Label = TEXT("Defaults") } };

	// Prepended to the name of every preset created from dropped sound waves, and stripped from preset base names to form their menu labels.
	UPROPERTY(EditAnywhere, config, Category = "Preset Bases")
	FString PresetAssetNamePrefix = TEXT("MSS_");
};
