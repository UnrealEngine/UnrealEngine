// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"

#include "WaveformEditorSubsystem.generated.h"

#define UE_API WAVEFORMEDITOR_API

class USoundWave;

/** Channel layout of a sound wave exported by UWaveformEditorSubsystem::ExportTransformedSoundWave. */
UENUM(meta = (PythonType))
enum class EWaveformExportChannelFormat : uint8
{
	/** Mono stays mono; anything else is written as stereo, as the Waveform Editor does. */
	Default,
	Mono,
	Stereo
};

/** Scriptable versions of the Waveform Editor's actions. */
UCLASS(MinimalAPI)
class UWaveformEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Renders SoundWave through its transformations into a new sound wave at PackagePath/AssetName, like the Waveform
	 * Editor's Export Waveform. The new wave copies SoundWave's settings and markers but has no transformations of its own.
	 * It is created unsaved. Raises if the asset can't be created there, or where the Waveform Editor isn't available.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Sound Wave")
	UE_API USoundWave* ExportTransformedSoundWave(
		USoundWave* SoundWave,
		const FString& PackagePath,
		const FString& AssetName,
		EWaveformExportChannelFormat ChannelFormat = EWaveformExportChannelFormat::Default);
};

#undef UE_API
