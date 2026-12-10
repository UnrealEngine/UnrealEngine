// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/LazyObjectPtr.h"
#include "IMovieSceneTrackRecorderFactory.h"
#include "MovieSceneTrackRecorder.h"
#include "Sections/MovieSceneBoolSection.h"
#include "Serializers/MovieSceneSpawnSerialization.h"
#include "MovieSceneSpawnTrackRecorder.generated.h"

#define UE_API TAKETRACKRECORDERS_API

// Forward Declares
class UMovieSceneBoolTrack;

DECLARE_LOG_CATEGORY_EXTERN(SpawnSerialization, Verbose, All);

class FMovieSceneSpawnTrackRecorderFactory : public IMovieSceneTrackRecorderFactory
{
public:
	virtual ~FMovieSceneSpawnTrackRecorderFactory() = default;

	UE_API virtual bool CanRecordObject(class UObject* InObjectToRecord) const override;
	UE_API virtual UMovieSceneTrackRecorder* CreateTrackRecorderForObject() const override;

	// Spawn Track is based on whether or not the recorded object still exists
	virtual bool CanRecordProperty(class UObject* InObjectToRecord, class FProperty* InPropertyToRecord) const override { return false; }
	virtual UMovieSceneTrackRecorder* CreateTrackRecorderForProperty(UObject* InObjectToRecord, const FName& InPropertyToRecord) const override { return nullptr; }

	virtual FText GetDisplayName() const override { return NSLOCTEXT("MovieSceneSpawnTrackRecorderFactory", "DisplayName", "Spawn Track"); }

	virtual bool IsSerializable() const override { return true; }
	virtual FName GetSerializedType() const override { return FName("Spawn"); }
};

UCLASS(MinimalAPI, BlueprintType)
class UMovieSceneSpawnTrackRecorder : public UMovieSceneTrackRecorder
{
	GENERATED_BODY()
protected:
	// UMovieSceneTrackRecorder Interface
	UE_API virtual void CreateTrackImpl() override;
	UE_API virtual void FinalizeTrackImpl() override;
	UE_API virtual void RecordSampleImpl(const FQualifiedFrameTime& CurrentTime) override;
	virtual void SetSavedRecordingDirectory(const FString& InDirectory) override
	{
		SpawnSerializer.SetLocalCaptureDir(InDirectory);
	}
	UE_API virtual bool LoadRecordedFile(const FString& InFileName, UMovieScene *InMovieScene, TMap<FGuid, AActor*>& ActorGuidToActorMap, TFunction<void()> InCompletionCallback) override;
	virtual UMovieSceneSection* GetMovieSceneSection() const override { return Cast<UMovieSceneSection>(MovieSceneSection.Get()); }
	UE_API virtual EMovieSceneTrackRecorderPauseResult PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame) override;
	UE_API virtual void ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame) override;
	virtual bool CanBePaused() const override { return true; }
	UE_API virtual bool HandleTargetReplacedOnResume(UObject* InNewObject) override;
	// UMovieSceneTrackRecorder Interface

private:
	/** Resolves if the recorder should despawn on pause. This will take a cvar override into account on top of recorder settings. */
	bool ShouldDespawnOnPause() const;

	/** Add a key for a spawn value. If no key was previously set, will set a key retrospectively to ensure correct evaluation. */
	void AddSpawnKey(const FFrameNumber& InFrame, bool bInSpawnValue);

	/**
	 * Record a spawn state change for the channel. Before the first pause the change is only buffered in UnkeyedSpawnChanges, so a
	 * take that is never paused keeps an unkeyed channel. Once paused, the change is keyed straight into the channel.
	 */
	void AddChannelKey(const FFrameNumber& InFrame, bool bInSpawnValue);

	/** Section to record to */
	TWeakObjectPtr<class UMovieSceneBoolSection> MovieSceneSection;

	bool bWasSpawned;

	/** Spawn state changes sampled before the first pause. Keyed into the channel by the first pause, otherwise unused. */
	TArray<FSpawnProperty> UnkeyedSpawnChanges;

	/** The spawn state last recorded for the channel, whether keyed or buffered. Unset until the first sample or pause. */
	TOptional<bool> LastChannelSpawnState;

	/** True once the recording contains a spawn key, such as when it has been paused, from which point spawn state changes are keyed into the channel as they happen. */
	bool bHasSpawnKey = false;

	/**Serializer */
	FSpawnSerializer SpawnSerializer;
	bool bSetFirstKey;
};

#undef UE_API
