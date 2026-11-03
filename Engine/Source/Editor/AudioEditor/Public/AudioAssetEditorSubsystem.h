// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "UObject/NameTypes.h"

#include "AudioAssetEditorSubsystem.generated.h"

#define UE_API AUDIOEDITOR_API

class UEndpointSubmix;
class USoundSubmixBase;
class USoundWave;

/** Scriptable editing of mix routing assets and audio project settings. Edits apply the same rules as their own editors. */
UCLASS(MinimalAPI)
class UAudioAssetEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Routes Submix into NewParent, removing it from its previous parent. Pass None to disconnect it.
	 * Raises wherever the Submix editor would refuse the same connection: Submix is an endpoint or dynamic,
	 * the link would form a loop, or the two soundfield formats are incompatible.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Submix")
	UE_API void SetSubmixParent(USoundSubmixBase* Submix, USoundSubmixBase* NewParent);

	/**
	 * Returns the endpoint types an Endpoint Submix can send to, as the Submix details panel lists them. A type whose
	 * endpoint isn't implemented on this platform is still listed; a submix set to it sends nothing.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Submix")
	UE_API TArray<FName> GetAvailableEndpointTypes() const;

	/**
	 * Sets the endpoint type Submix sends to. Names match case-insensitively.
	 * Raises if EndpointType isn't one of GetAvailableEndpointTypes().
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Submix")
	UE_API void SetSubmixEndpointType(UEndpointSubmix* Submix, FName EndpointType);

	/**
	 * Saves the audio project settings (unreal.AudioSettings) to the project's DefaultEngine.ini, checking it out first.
	 * Edits made from script live only in memory until this is called. Raises if the file can't be written, or where the
	 * editor hides Project Settings (as UEFN does).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Settings")
	UE_API void SaveAudioSettings();

	/**
	 * Reimports SoundWave from its source file, keeping its settings, as the editor's Reimport does. Pass SourceFile to
	 * reimport from a different file, which becomes the new source. Raises if the file is missing or the import fails.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Sound Wave")
	UE_API void ReimportSoundWave(USoundWave* SoundWave, const FString& SourceFile = TEXT(""));

	/**
	 * Imports SourceFile as a new, unsaved Sound Wave named AssetName in PackagePath. Pass TemplateSoundWave to copy its
	 * properties, as importing with a Sound Wave selected as the template does; without one, the Content Browser selection
	 * is ignored. Raises if an asset already exists there, the folder isn't writable, the file is missing, or the import fails.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Sound Wave")
	UE_API USoundWave* ImportSoundWave(
		const FString& SourceFile,
		const FString& PackagePath,
		const FString& AssetName,
		USoundWave* TemplateSoundWave = nullptr);
};

#undef UE_API
