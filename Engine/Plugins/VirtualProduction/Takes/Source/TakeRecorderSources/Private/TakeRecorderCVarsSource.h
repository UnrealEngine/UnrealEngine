// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "TakeRecorderSource.h"
#include "TakesCVarSet.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "TakeRecorderCVarsSource.generated.h"

class ULevelSequence;
class UMovieScene;
class UMovieSceneCVarTrackRecorder;
class UMovieSceneFolder;
class UTakeRecorderSources;

/** A recording source that records one or more CVars. Designed to be a single instance only per UTakeRecorderSources. */
UCLASS(MinimalAPI, Category = "Console Variables")
class UTakeRecorderCVarsSource : public UTakeRecorderSource
{
	GENERATED_BODY()

public:
	/** Constructor taking the FObjectInitializer. Sets up the track tint to use. */
	UTakeRecorderCVarsSource(const FObjectInitializer& ObjInit);

	/** Returns if this source is currently recording. */
	bool IsRecording() const { return bIsRecording; }

	/**
	 * Add a new CVar to record. Returns true if the CVar resolves to a registered console variable and was not already in the set.
	 * Calling this during a recording affects only that recording as the recorder operates on a duplicate of this source taken when the destination asset was created,
	 * so the pending take's CVar list is unchanged.
	 */
	bool AddCVar(FName InCVar);

	/**
	 * Remove the given CVar from the list being recorded.
	 * Note, if this is called during a recording, the cvar removal affects only that recording as the recorder operates on a duplicate of this source. These changes do not persist outside of the recording.
	 */
	bool RemoveCVar(FName InCVar);

	/** Get the set of all CVars being recorded. */
	const TSet<FName>& GetCVars() const { return CVars.CVars; }

protected:
	//~ Begin UTakeRecorderSource
	virtual TArray<UTakeRecorderSource*> PreRecording(ULevelSequence* InSequence, FMovieSceneSequenceID InSequenceID, ULevelSequence* InRootSequence, FManifestSerializer* InManifestSerializer) override;
	virtual void StartRecording(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame, ULevelSequence* InSequence) override;
	virtual void TickRecording(const FQualifiedFrameTime& CurrentTime) override;
	virtual void StopRecording(ULevelSequence* InSequence) override;
	virtual TArray<UTakeRecorderSource*> PostRecording(ULevelSequence* InSequence, ULevelSequence* InRootSequence, const bool bCancelled) override;
	virtual FText GetDisplayTextImpl() const override;
	virtual FText GetAddSourceDisplayTextImpl() const override;
	virtual FText GetDescriptionTextImpl() const override;
	virtual bool CanAddSource(UTakeRecorderSources* InSources) const override;
	virtual FString GetSubsceneTrackName(ULevelSequence* InSequence) const override;
	virtual void AddContentsToFolder(UMovieSceneFolder* InFolder) override;
	//~ End UTakeRecorderSource

	/** The CVar set that will be recorded by this source. */
	UPROPERTY(EditAnywhere, Category = "CVars")
	FTakesCVarSet CVars;

private:
	/** Process the provided set as CVars that have been added during a recording. This will either resume existing Track Recorders for the CVars or create new Track Recorders for them. */
	void ProcessAddedDuringRecording(const TSet<FName>& InAdded, UMovieScene& InMovieScene, const FTimecode& InTimecode, const FFrameNumber& InFrame);

	/** Process the provided set as CVars that have been removed during a recording. This will pause the existing Track Recorders for them. */
	void ProcessRemovedDuringRecording(const TSet<FName>& InRemoved);

	/** Returns the number of unique and named CVars set on this source. */
	int32 UniqueCVarCount() const;

	/** Creates a new track recorder for the given cvar. Returns the new track recorder if successful, otherwise nullptr. */
	UMovieSceneCVarTrackRecorder* CreateTrackRecorderForCVar(UMovieScene& InTargetMovieScene, FName InCVar);

	/** All CVar track recorders in use by this source. */
	UPROPERTY()
	TArray<TObjectPtr<UMovieSceneCVarTrackRecorder>> TrackRecorders;

	/** Set of the cvars that were recorded last frame. Allows for a set diff to determine if new cvars were added or not. */
	UPROPERTY()
	TSet<FName> CVarsRecordedLastFrame;

	/** Weak property to the level sequence being recorded into by this source. */
	UPROPERTY()
	TWeakObjectPtr<ULevelSequence> TargetLevelSequence;

	/**
	 * Weak pointer to the last used folder for organizational purposes set during AddContentsToFolder.
	 * Any mid-recording track recorders that are added will also be added to this folder.
	 */
	UPROPERTY()
	TWeakObjectPtr<UMovieSceneFolder> LastUsedFolder;

	/** Boolean specifying if we are currently recording or not. */
	bool bIsRecording = false;
};
