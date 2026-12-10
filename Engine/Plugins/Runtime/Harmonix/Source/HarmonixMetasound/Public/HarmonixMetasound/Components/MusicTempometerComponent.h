// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Utils/MusicTempometerUtilities.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "Components/ActorComponent.h"

#include "MusicTempometerComponent.generated.h"

#define UE_API HARMONIXMETASOUND_API

class UMaterialParameterCollection;
class UMaterialParameterCollectionInstance;

/**
 * UMusicTempometerComponent provides playback properties of a UMusicClockComponent on its actor and optionally updates a UMaterialParameterCollection.
 */
UCLASS(MinimalAPI, ClassGroup = (MetaSoundMusic), PrioritizeCategories = "MusicClock", meta = (BlueprintSpawnableComponent, DisplayName = "Music Tempometer", ScriptName = MusicTempometerComponent))
class UMusicTempometerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UMusicTempometerComponent();

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName SecondsIncludingCountInParameterName_DEPRECATED = "MusicSecondsIncludingCountIn";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName BarsIncludingCountInParameterName_DEPRECATED = "MusicBarsIncludingCountIn";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName BeatsIncludingCountInParameterName_DEPRECATED = "MusicBeatsIncludingCountIn";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName SecondsFromBarOneParameterName_DEPRECATED = "MusicSecondsFromBarOne";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName TimestampBarParameterName_DEPRECATED = "MusicTimestampBar";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName TimestampBeatInBarParameterName_DEPRECATED = "MusicTimestampBeatInBar";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName BarProgressParameterName_DEPRECATED = "MusicBarProgress";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName BeatProgressParameterName_DEPRECATED = "MusicBeatProgress";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName TimeSignatureNumeratorParameterName_DEPRECATED = "MusicTimeSignatureNumerator";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName TimeSignatureDenominatorParameterName_DEPRECATED = "MusicTimeSignatureDenominator";

	/**
	 * Deprecated, has moved into structure within MPCParameters
	 */
	UPROPERTY()
	FName TempoParameterName_DEPRECATED = "MusicTempo";

	/**
	 * Parameter names to use for the values in the material parameter collection.
	 */
	UPROPERTY(EditAnywhere, Category = "MusicClock")
	FMusicTempometerMPCParameters MPCParameters;

	/**
	 * The FSongPos for which the game thread is currently issuing graphics rendering commands, according to calibration data.
	 * Unset until the clock has a position.
	 */
	const TOptional<FMidiSongPos>& TryGetSongPos() const
	{
		UpdateCachedSongPosIfNeeded();
		return CurrentSongPos;
	}

	/**
	 * The FSongPos for which the game thread previously issued graphics rendering commands. Unset when there was none.
	 */
	const TOptional<FMidiSongPos>& TryGetPreviousFrameSongPos() const
	{
		UpdateCachedSongPosIfNeeded();
		return PreviousSongPos;
	}

	/** The song position. Is Valid is false until the song has started and a position is known; unknown positions are empty, all zero. */
	//~ Blueprint only; C++ calls TryGetSongPos.
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	FMidiSongPos GetSongPos(bool& bIsValid) const
	{
		const TOptional<FMidiSongPos>& SongPos = TryGetSongPos();
		bIsValid = SongPos.IsSet();
		return SongPos.Get(FMidiSongPos::NoSongPos);
	}

	/** The song position on the previous frame. Is Valid is false when no position was known then, such as before the song started; unknown positions are empty, all zero. */
	//~ Blueprint only; C++ calls TryGetPreviousFrameSongPos.
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	FMidiSongPos GetPreviousFrameSongPos(bool& bIsValid) const
	{
		const TOptional<FMidiSongPos>& SongPos = TryGetPreviousFrameSongPos();
		bIsValid = SongPos.IsSet();
		return SongPos.Get(FMidiSongPos::NoSongPos);
	}

	/**
	 * Set the MaterialParameterCollection whose parameters will be updated.
	 * If any of the named parameters are missing they will be ignored.
	 */
	UFUNCTION(BlueprintSetter, Category = "MusicClock")
	void SetMaterialParameterCollection(UMaterialParameterCollection* InMaterialParameterCollection)
	{
		FScopeLock lock(&SongPosUpdateMutex);
		MaterialParameterCollection = InMaterialParameterCollection;
		SetComponentTickEnabledAsync(MaterialParameterCollection != nullptr);
	}

	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UMaterialParameterCollection* GetMaterialParameterCollection() const
	{
		FScopeLock lock(&SongPosUpdateMutex);
		return MaterialParameterCollection;
	}

	/**
	 * SetSongPosInterface allows setting any UObject implementing the ISongPosInterface as the attribute source.
	 */
	UFUNCTION(BlueprintCallable, Category = "MusicClock")
	void SetClock(UMusicClockComponent* InClockComponent)
	{
		FScopeLock lock(&SongPosUpdateMutex);
		MusicClock = MoveTemp(InClockComponent);
	}

	/**
	 * SetSongPosInterfaceFromActor sets the actor or the first of its owned components that implements ISongPosInterface as the attribute source.
	 * BeginPlay calls this on the owning actor when the source ISongPosInterface is not set.
	 */
	UFUNCTION(BlueprintCallable, Category = "MusicClock")
	void SetClockFromActor(AActor* Actor)
	{
		FScopeLock lock(&SongPosUpdateMutex);
		MusicClock = FindClock(Actor);
	}

	UFUNCTION(BlueprintGetter, Category = "MusicClock")
	const UMusicClockComponent* GetClock() const
	{
		FScopeLock lock(&SongPosUpdateMutex);
		return GetClockNoMutex();
	}

	//~ Begin UObject Interface.
	UE_API virtual void PostLoad() override;
	UE_API virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR
	//~ End UObject Interface.

private:
	UE_API UMusicClockComponent* FindClock(AActor* Actor) const;
	UE_API void SetOwnerClock() const;

	UFUNCTION(BlueprintCallable, Category = "MusicClock")
	const UMusicClockComponent* GetClockNoMutex() const
	{
		if (!IsValid(MusicClock.Get()))
		{
			SetOwnerClock();
		}
		return MusicClock;
	}

	UMusicClockComponent* GetMutableClockNoMutex() const
	{
		if (!IsValid(MusicClock.Get()))
		{
			SetOwnerClock();
		}
		return MusicClock;
	}

	UE_API void UpdateCachedSongPos() const;
	UE_API void UpdateCachedSongPosIfNeeded() const;

	mutable TOptional<FMidiSongPos> CurrentSongPos;
	mutable TOptional<FMidiSongPos> PreviousSongPos;

	mutable FCriticalSection SongPosUpdateMutex;
	mutable uint64 LastFrameCounter;

	/**
	 * Music whose tempo to detect.
	 */
	UPROPERTY(BlueprintGetter = GetClock, BlueprintSetter = SetClock, Category = "MusicClock")
	mutable TObjectPtr<UMusicClockComponent> MusicClock;

	UPROPERTY(EditAnywhere, BlueprintGetter = GetMaterialParameterCollection, BlueprintSetter = SetMaterialParameterCollection, Category = "MusicClock")
	TObjectPtr<UMaterialParameterCollection> MaterialParameterCollection;

	/**
	 * Pinned material parameter collection instance
	 */
	UPROPERTY(Transient)
	mutable TWeakObjectPtr<UMaterialParameterCollectionInstance> MaterialParameterCollectionInstance;
};

#undef UE_API
