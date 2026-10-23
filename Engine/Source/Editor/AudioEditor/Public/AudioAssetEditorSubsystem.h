// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"

#include "AudioAssetEditorSubsystem.generated.h"

#define UE_API AUDIOEDITOR_API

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
};

#undef UE_API
