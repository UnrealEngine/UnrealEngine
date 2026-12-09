// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "Misc/FrameNumber.h"
#include "Misc/FrameTime.h"
#include "MovieSceneTimeUnit.h"
#include "Scripting/MovieSceneScriptingVerseEvent.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "MovieSceneVerseEventSectionExtensions.generated.h"

class UMovieSceneVerseEventSection;

/**
 * A key on a Verse event section, as reported by GetVerseEventKeys.
 */
USTRUCT(BlueprintType)
struct FMovieSceneScriptingVerseEventKeyInfo
{
	GENERATED_BODY()

	/** The key's time, in the time unit GetVerseEventKeys was called with. */
	UPROPERTY(BlueprintReadOnly, Category = "Sequencer|Verse Event")
	FFrameTime Time;

	/** The Verse function the key calls. Every field is empty when the key is unbound. */
	UPROPERTY(BlueprintReadOnly, Category = "Sequencer|Verse Event")
	FMovieSceneScriptingVerseEndpoint Endpoint;
};

/**
 * Function library containing methods that should be hoisted onto UMovieSceneVerseEventSection for scripting.
 * Keys are addressed by their index in time order, as returned by GetVerseEventKeys.
 */
UCLASS()
class UMovieSceneVerseEventSectionExtensions : public UBlueprintFunctionLibrary, public IToolsetProvider
{
	GENERATED_BODY()

public:

	/**
	 * Lists the Verse functions a key on the section can call: the functions of the bound object's Verse class that
	 * gameplay systems may call, as listed by the endpoint picker. Empty when the track is not bound to a Verse class.
	 *
	 * @param Section	The Verse event section
	 * @return The endpoints that AddVerseEventKey and SetVerseEventKeyEndpoint accept
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod, AICallable, AIAccessMode = "Read"))
	static TArray<FMovieSceneScriptingVerseEndpoint> GetVerseEndpoints(UMovieSceneVerseEventSection* Section);

	/**
	 * Lists the section's keys in time order.
	 *
	 * @param Section	The Verse event section
	 * @param TimeUnit	Whether to report key times in Display Rate frames or Tick Resolution
	 * @return The keys' times and endpoints
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod, AICallable, AIAccessMode = "Read"))
	static TArray<FMovieSceneScriptingVerseEventKeyInfo> GetVerseEventKeys(UMovieSceneVerseEventSection* Section, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	 * Adds a key that calls a Verse function. Replaces the endpoint of a key already at that time.
	 *
	 * @param Section		The Verse event section
	 * @param Time			The frame to add the key on, in TimeUnit
	 * @param EndpointName	The display or mangled name of one of GetVerseEndpoints, or None for an unbound key
	 * @param TimeUnit		Whether Time is in Display Rate frames or Tick Resolution
	 * @return The new key's index in time order, or -1 on failure
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod, AICallable, AIAccessMode = "Write"))
	static int32 AddVerseEventKey(UMovieSceneVerseEventSection* Section, FFrameNumber Time, FName EndpointName, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	 * Changes the Verse function a key calls.
	 *
	 * @param Section		The Verse event section
	 * @param KeyIndex		The key's index in time order
	 * @param EndpointName	The display or mangled name of one of GetVerseEndpoints, or None to unbind the key
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod, AICallable, AIAccessMode = "Write"))
	static void SetVerseEventKeyEndpoint(UMovieSceneVerseEventSection* Section, int32 KeyIndex, FName EndpointName);

	/**
	 * Removes a key.
	 *
	 * @param Section	The Verse event section
	 * @param KeyIndex	The key's index in time order
	 */
	UFUNCTION(meta = (PythonCallable, ScriptMethod, AICallable, AIAccessMode = "Write"))
	static void RemoveVerseEventKey(UMovieSceneVerseEventSection* Section, int32 KeyIndex);
};
