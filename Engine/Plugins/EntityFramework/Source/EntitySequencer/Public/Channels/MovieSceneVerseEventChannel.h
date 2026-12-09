// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Channels/MovieSceneChannel.h"
#include "Channels/MovieSceneChannelData.h"
#include "Channels/MovieSceneChannelTraits.h"
#include "MovieSceneClipboard.h"
#include "VerseVM/VVMNativeFunction.h"

#include "MovieSceneVerseEventChannel.generated.h"

#define UE_API ENTITYSEQUENCER_API

/**
 * The data for a Verse event keyframe.
 */
USTRUCT()
struct FMovieSceneVerseEventPayload
{
	GENERATED_BODY()

	UE_API bool Serialize(FArchive& Ar);

	friend bool operator==(const FMovieSceneVerseEventPayload& A, const FMovieSceneVerseEventPayload& B)
	{
		return A.EventDisplayName == B.EventDisplayName 
			&& A.EventMangledName == B.EventMangledName
			&& A.EventOwnerClass == B.EventOwnerClass;
	}

	friend bool operator!=(const FMovieSceneVerseEventPayload& A, const FMovieSceneVerseEventPayload& B)
	{
		return !(A == B);
	}

	/** The event's user-friendly name. */
	UPROPERTY()
	FName EventDisplayName;

	/** The event's actual Verse name. */
	UPROPERTY()
	FName EventMangledName;

	/** The event's owning Verse class. */
	UPROPERTY()
	TObjectPtr<UVerseClass> EventOwnerClass;
};

/**
 * A channel that specifies Verse functions to invoke at given times.
 */
USTRUCT()
struct FMovieSceneVerseEventChannel : public FMovieSceneChannel
{
	GENERATED_BODY()

	typedef FMovieSceneVerseEventPayload CurveValueType;

	/** Gets the channel data. */
	inline TMovieSceneChannelData<FMovieSceneVerseEventPayload> GetData()
	{
		return TMovieSceneChannelData<FMovieSceneVerseEventPayload>(&Times, &KeyValues, this, &KeyHandles);
	}

	/** Gets the channel data. */
	inline TMovieSceneChannelData<const FMovieSceneVerseEventPayload> GetData() const
	{
		return TMovieSceneChannelData<const FMovieSceneVerseEventPayload>(&Times, &KeyValues);
	}

	/** Gets the list of times. */
	TArrayView<const FFrameNumber> GetKeyTimes() const
	{
		return Times;
	}

	/** Gets the list of keyframes. */
	TArrayView<const FMovieSceneVerseEventPayload> GetKeyValues() const
	{
		return KeyValues;
	}

public:

	// FMovieSceneChannel interface
	UE_API virtual void GetKeys(const TRange<FFrameNumber>& WithinRange, TArray<FFrameNumber>* OutKeyTimes, TArray<FKeyHandle>* OutKeyHandles) override;
	UE_API virtual void GetKeyTimes(TArrayView<const FKeyHandle> InHandles, TArrayView<FFrameNumber> OutKeyTimes) override;
	UE_API virtual void SetKeyTimes(TArrayView<const FKeyHandle> InHandles, TArrayView<const FFrameNumber> InKeyTimes) override;
	UE_API virtual void DuplicateKeys(TArrayView<const FKeyHandle> InHandles, TArrayView<FKeyHandle> OutNewHandles) override;
	UE_API virtual void DeleteKeys(TArrayView<const FKeyHandle> InHandles) override;
	UE_API virtual void DeleteKeysFrom(FFrameNumber InTime, bool bDeleteKeysBefore) override;
	UE_API virtual void RemapTimes(const UE::MovieScene::IRetimingInterface& Retimer) override;
	UE_API virtual TRange<FFrameNumber> ComputeEffectiveRange() const override;
	UE_API virtual int32 GetNumKeys() const override;
	UE_API virtual void Reset() override;
	UE_API virtual void Offset(FFrameNumber DeltaPosition) override;
	UE_API virtual FKeyHandle GetHandle(int32 Index) override;
	UE_API virtual int32 GetIndex(FKeyHandle Handle) override;
	virtual void Optimize(const FKeyDataOptimizationParams& InParameters) override {}
	virtual void ClearDefault() override {}

private:

	/** Array of times for each key. */
	UPROPERTY(meta=(KeyTimes))
	TArray<FFrameNumber> Times;

	/** Array of values that correspond to each key time. */
	UPROPERTY(meta=(KeyValues))
	TArray<FMovieSceneVerseEventPayload> KeyValues;

	/** This needs to be a UPROPERTY so it gets saved into editor transactions but transient so it doesn't get saved into assets. */
	UPROPERTY(Transient)
	FMovieSceneKeyHandleMap KeyHandles;
};

template<>
struct TMovieSceneChannelTraits<FMovieSceneVerseEventChannel> : TMovieSceneChannelTraitsBase<FMovieSceneVerseEventChannel>
{
	enum { SupportsDefaults = false };
};

inline bool EvaluateChannel(const FMovieSceneVerseEventChannel* InChannel, FFrameTime InTime, FMovieSceneVerseEventPayload& OutValue)
{
	// Can't evaluate event section data in the typical sense.
	return false;
}

inline bool ValueExistsAtTime(const FMovieSceneVerseEventChannel* InChannel, FFrameNumber Time, const FMovieSceneVerseEventPayload& Value)
{
	return InChannel->GetData().FindKey(Time) != INDEX_NONE;
}

#if WITH_EDITOR

namespace MovieSceneClipboard
{
	template<> inline FName GetKeyTypeName<FMovieSceneVerseEventPayload>()
	{
		static FName Name("MovieSceneVerseEventPayload");
		return Name;
	}
}

#endif  // WITH_EDITOR

#undef UE_API

