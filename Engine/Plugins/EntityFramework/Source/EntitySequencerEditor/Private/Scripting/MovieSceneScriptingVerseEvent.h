// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Channels/MovieSceneVerseEventChannel.h"
#include "KeyParams.h"
#include "MovieSceneScriptingChannel.h"
#include "MovieSceneTimeUnit.h"
#include "VerseVM/VVMVerseClass.h"

#include "MovieSceneScriptingVerseEvent.generated.h"

class UMovieSceneVerseEventSection;

/**
 * A Verse function that a Verse event key can call.
 */
USTRUCT(BlueprintType)
struct FMovieSceneScriptingVerseEndpoint
{
	GENERATED_BODY()

	/** The name shown in the endpoint picker. NAME_None when the key is unbound. */
	UPROPERTY(BlueprintReadOnly, Category = "Sequencer|Verse Event")
	FName DisplayName;

	/** The function's mangled name, which playback calls. */
	UPROPERTY(BlueprintReadOnly, Category = "Sequencer|Verse Event")
	FName MangledName;

	/** The Verse class that declares the function. Playback skips the key for a bound object of any other class. */
	UPROPERTY(BlueprintReadOnly, Category = "Sequencer|Verse Event")
	TObjectPtr<UVerseClass> OwnerClass;
};

/**
 * Exposes a Verse event key to Python.
 * Stores a reference to the data so changes to this class are forwarded onto the underlying data structures.
 */
UCLASS(BlueprintType)
class UMovieSceneScriptingVerseEventKey : public UMovieSceneScriptingKey, public TMovieSceneScriptingKey<FMovieSceneVerseEventChannel, FMovieSceneVerseEventPayload>
{
	GENERATED_BODY()

public:

	/**
	 * Gets the time for this key from the owning channel.
	 * @param TimeUnit	Should the time be returned in Display Rate frames (possibly with a sub-frame value) or in Tick Resolution with no sub-frame values?
	 * @return			The time of this key which combines both the frame number and the sub-frame it is on. Sub-frame will be zero if you request Tick Resolution.
	 */
	UFUNCTION(meta = (PythonCallable))
	virtual FFrameTime GetTime(EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate) const override;

	/**
	 * Sets the time for this key in the owning channel. Will replace any key that already exists at that frame number in this channel.
	 * @param NewFrameNumber	What frame should this key be moved to? This should be in the time unit specified by TimeUnit.
	 * @param SubFrame		If using Display Rate time, what is the sub-frame this should go to? Clamped [0-1), and ignored with when TimeUnit is set to Tick Resolution.
	 * @param TimeUnit		Should the NewFrameNumber be interpreted as Display Rate frames or in Tick Resolution?
	 */
	UFUNCTION(meta = (PythonCallable))
	void SetTime(const FFrameNumber& NewFrameNumber, float SubFrame = 0.f, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Gets the Verse function this key calls. Every field is empty when the key is unbound. */
	UFUNCTION(meta = (PythonCallable))
	FMovieSceneScriptingVerseEndpoint GetEndpoint() const;

	/**
	 * Sets the Verse function this key calls.
	 * @param EndpointName	The display or mangled name of one of the owning channel's available endpoints. NAME_None unbinds the key.
	 *						Raises a script error for any other name.
	 */
	UFUNCTION(meta = (PythonCallable))
	void SetEndpoint(FName EndpointName);
};

UCLASS(BlueprintType)
class UMovieSceneScriptingVerseEventChannel : public UMovieSceneScriptingChannel
{
	GENERATED_BODY()

	using Impl = TMovieSceneScriptingChannel<FMovieSceneVerseEventChannel, UMovieSceneScriptingVerseEventKey, FMovieSceneVerseEventPayload>;

public:

	/**
	 * Add a key to this channel. This initializes a new key and returns a reference to it.
	 * @param	InTime			The frame this key should go on. Respects TimeUnit to determine if it is a display rate frame or a tick resolution frame.
	 * @param	EndpointName	The display or mangled name of one of GetAvailableEndpoints, or NAME_None for an unbound key. Raises a script error for any other name.
	 * @param	SubFrame		Optional [0-1) clamped sub-frame to put this key on. Ignored if TimeUnit is set to Tick Resolution.
	 * @param	TimeUnit 		Is the specified InTime in Display Rate frames or Tick Resolution.
	 * @return	The key that was created at the specified time.
	 */
	UFUNCTION(meta = (PythonCallable))
	UMovieSceneScriptingVerseEventKey* AddKey(const FFrameNumber& InTime, FName EndpointName, float SubFrame = 0.f, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	 * Removes the specified key. Raises a script error if the channel is not writable or the key belongs to another channel; a null key does nothing.
	 */
	UFUNCTION(meta = (PythonCallable))
	void RemoveKey(UMovieSceneScriptingKey* Key);

	/**
	 * Gets all of the keys in this channel.
	 * @return	An array of UMovieSceneScriptingVerseEventKey's contained by this channel.
	 *			Returns all keys even if clipped by the owning section's boundaries or outside of the current sequence play range.
	 */
	UFUNCTION(meta = (PythonCallable))
	virtual TArray<UMovieSceneScriptingKey*> GetKeys() const override;

	/**
	 * Gets the keys in this channel specified by the specific index
	 * @Indices  The indices from which to get the keys from
	 * @return	An array of UMovieSceneScriptingKey's contained by this channel.
	 *			Returns all keys specified by the indices, even if out of range.
	 */
	UFUNCTION(meta = (PythonCallable))
	virtual TArray<UMovieSceneScriptingKey*> GetKeysByIndex(const TArray<int32>& Indices) const override;

	/**
	 * Transform the keys in time in the channel by an offset, scale and pivot
	 * @param	OffsetFrame	    The amount to offset the keys by
	 * @param	Scale	        The amount to scale the keys by
	 * @param	PivotFrame	    The frame to pivot around when scaling the keys
	 * @param   ScriptingRange  The time range of the keys to transform
	 * @param	TimeUnit 		Is the specified OffsetFrame, PivotFrame, and ScriptingRange in Display Rate frames or Tick Resolution.
	 */
	UFUNCTION(meta = (PythonCallable))
	void Transform(FFrameNumber OffsetFrame, double Scale, FFrameNumber PivotFrame, FSequencerScriptingRange ScriptingRange, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	 * Gets the Verse functions a key in this channel can call: the functions of the bound object's Verse class that
	 * gameplay systems may call, as listed by the endpoint picker. Empty when the track is not bound to a Verse class.
	 */
	UFUNCTION(meta = (PythonCallable))
	TArray<FMovieSceneScriptingVerseEndpoint> GetAvailableEndpoints() const;

public:

	TWeakObjectPtr<UMovieSceneSequence> OwningSequence;
	TMovieSceneChannelHandle<FMovieSceneVerseEventChannel> ChannelHandle;
	TWeakObjectPtr<UMovieSceneSection> OwningSection;
};

namespace UE::EntitySequencerEditor
{
	/** Lists the functions a Verse event key in Section can call. Empty when the track is not bound to a Verse class. */
	TArray<FMovieSceneScriptingVerseEndpoint> GetVerseEventEndpoints(const UMovieSceneVerseEventSection& Section);

	/**
	 * Builds the payload for a key in Section that calls EndpointName, matched against display names and then mangled
	 * names. NAME_None builds an unbound payload. Raises a script error and returns false when no endpoint matches.
	 */
	bool MakeVerseEventPayload(const UMovieSceneVerseEventSection& Section, FName EndpointName, FMovieSceneVerseEventPayload& OutPayload);

	FMovieSceneScriptingVerseEndpoint MakeScriptingVerseEndpoint(const FMovieSceneVerseEventPayload& Payload);
}
