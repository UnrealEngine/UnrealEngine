// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/NameTypes.h"

#include "TakeRecorderCVarRecordingFunctionLibrary.generated.h"

#define UE_API TAKERECORDERSOURCES_API

class UTakeRecorderSource;
class UTakeRecorderSources;

/**
 * Function library providing access and control for recording CVars as part of a Take Recorder.
 * Each function takes a UTakeRecorderSources which contains the internal CVar source that tracks and records the CVar values.
 */
UCLASS(meta = (ScriptName = "CVarRecordingLibrary"))
class UTakeRecorderCVarRecordingFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Returns if the given UTakeRecorderSources contains a CVar recording source. */
	UFUNCTION(BlueprintPure, Category = "Take Recorder|CVars")
	static UE_API bool HasCVarSource(UTakeRecorderSources* InSources);

	/**
	 * Checks if a CVar recording source exists in the given UTakeRecorderSources and if not creates one.
	 * If bStartIfRecording is true, Start Recording will be called on the source if the UTakeRecorderSources are already recording.
	 */
	UFUNCTION(BlueprintCallable, Category = "Take Recorder|CVars")
	static UE_API UTakeRecorderSource* GetOrAddCVarSource(UTakeRecorderSources* InSources, bool bStartIfRecording = true);

	/**
	 * Start recording the given InCVar if it is not already being recorded in InSources. If bStartIfRecording is true, then the CVar recording source
	 * will start recording if it is not already and InSources is recording.
	 *
	 * Returns true if the cvar was added, or false if it was already being recorded or could not be recorded.
	 */
	UFUNCTION(BlueprintCallable, Category = "Take Recorder|CVars")
	static UE_API bool StartRecordingCVar(UTakeRecorderSources* InSources, FName InCVar, bool bStartIfRecording = true);

	/** Stop recording the given InCVar in InSources. Returns true if the CVar was removed from the recording list, or false if it was not being recorded. */
	UFUNCTION(BlueprintCallable, Category = "Take Recorder|CVars")
	static UE_API bool StopRecordingCVar(UTakeRecorderSources* InSources, FName InCVar);

	/** Get the set of all CVars currently being recorded in the given UTakeRecorderSources instance. */
	UFUNCTION(BlueprintPure, Category = "Take Recorder|CVars")
	static UE_API TSet<FName> GetRecordedCVars(UTakeRecorderSources* InSources);
};

#undef UE_API
