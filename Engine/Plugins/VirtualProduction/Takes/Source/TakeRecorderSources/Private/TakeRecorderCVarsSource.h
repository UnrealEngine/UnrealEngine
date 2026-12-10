// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/FrameNumber.h"
#include "Misc/Timecode.h"
#include "TakeRecorderSource.h"
#include "TakesCVarSet.h"
#include "TrackRecorders/MovieSceneCVarTrackRecorder.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "TakeRecorderCVarsSource.generated.h"

class ULevelSequence;
class UMovieScene;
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
	 * Add a new CVar to record. Returns true if the CVar resolves to a registered console variable.
	 *
	 * Accepts a function to use to get the value of the CVar to record, instead of directly reading the CVar itself. This can be used to override the value of the recorded CVar.
	 *
	 * Unlike the CVar itself, the getter is not carried onto the duplicate that records (see the note on AddCVar) because it is not reflected state - see CVarValueGetters.
	 * Registering a getter on the pending take would still record the CVar, but by reading it directly, silently losing the override. Getters must be registered against the
	 * source that is recording.
	 *
	 * Supplying a getter for a CVar that already has one replaces it, and pushes the new getter onto any live track recorder for that CVar.
	 */
	bool AddCVar(FName InCVar, UMovieSceneCVarTrackRecorder::FCVarValueGetter InValueFunc);

	/**
	 * Remove the given CVar from the list being recorded.
	 * Note, if this is called during a recording, the CVar removal affects only that recording as the recorder operates on a duplicate of this source. These changes do not persist outside of the recording.
	 *
	 * Also clears any custom value getter registered for the CVar, including on a live track recorder, so a later re-add that supplies no getter does not resume with a stale one.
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
	virtual bool CanBePaused() const override { return true; }
	virtual bool PauseRecordingImpl() override;
	virtual bool ResumeRecordingImpl() override;
	//~ End UTakeRecorderSource

	/** The CVar set that will be recorded by this source. */
	UPROPERTY(EditAnywhere, Category = "CVars")
	FTakesCVarSet CVars;

private:
	/** Returns the existing track recorder for the given CVar, or nullptr if no recorder has been created for it. */
	UMovieSceneCVarTrackRecorder* FindTrackRecorderForCVar(FName InCVar) const;

	/** Process the provided set as CVars that have been added during a recording. This will either resume existing Track Recorders for the CVars or create new Track Recorders for them. */
	void ProcessAddedDuringRecording(const TSet<FName>& InAdded, UMovieScene& InMovieScene, const FTimecode& InTimecode, const FFrameNumber& InFrame);

	/** Process the provided set as CVars that have been removed during a recording. This will pause the existing Track Recorders for them. */
	void ProcessRemovedDuringRecording(const TSet<FName>& InRemoved, const FTimecode& InTimecode, const FFrameNumber& InFrame);

	/**
	 * Get the timecode and tick resolution frame for the frame time last cached by the owning UTakeRecorderSources.
	 * Returns false if not recording, or if the target movie scene or owning UTakeRecorderSources cannot be found.
	 */
	bool GetCachedTimecodeAndFrame(FTimecode& OutTimecode, FFrameNumber& OutFrame) const;

	/**
	 * Resume the track recorders of CVars that are currently in the set at the given timecode and tick resolution frame. Recorders for CVars
	 * removed from the set stay paused. Called by TickRecording for a pending resume, so the frame passed is the one about to be sampled.
	 */
	void ResumeTrackRecorders(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame);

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

	/** Weak property to the root level sequence of the recording. Its display rate is used for timecodes so they match the one passed to StartRecording. */
	UPROPERTY()
	TWeakObjectPtr<ULevelSequence> RootLevelSequence;

	/**
	 * Weak pointer to the last used folder for organizational purposes set during AddContentsToFolder.
	 * Any mid-recording track recorders that are added will also be added to this folder.
	 */
	UPROPERTY()
	TWeakObjectPtr<UMovieSceneFolder> LastUsedFolder;

	/**
	 * Map of CVars to custom value getters that they are associated with. Only populated when a CVar has a custom getter.
	 *
	 * Deliberately not a UPROPERTY and with a limited scope. FCVarValueGetter is a TFunction, which UHT cannot reflect, and the reflectable alternative
	 * (a dynamic delegate) would constrain every getter to a UFUNCTION on a UObject - which is not desired. Getters are intended to be plain C++ callables.
	 * The intended consequence is also that this map does not survive UObject duplication. Getters must therefore be registered against the source that is
	 * actually recording, which only exists once a recording has started.
	 */
	TMap<FName, UMovieSceneCVarTrackRecorder::FCVarValueGetter> CVarValueGetters;

	/** Boolean specifying if we are currently recording or not. */
	bool bIsRecording = false;

	/**
	 * True from a resume until the next TickRecording. The frame cached at resume is the last tick the owning sources processed, not the next
	 * frame this source samples, so the track-recorder resume is deferred to the next TickRecording, which resumes them at the frame it
	 * samples so the resumed section opens at its first sampled value.
	 * A pause before that tick cancels the pending resume instead, as the track recorders are still paused.
	 */
	bool bResumePending = false;
};
