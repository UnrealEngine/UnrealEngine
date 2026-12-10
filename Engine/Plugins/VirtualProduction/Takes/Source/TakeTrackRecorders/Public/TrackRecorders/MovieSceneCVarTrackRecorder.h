// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/FrameNumber.h"
#include "Misc/QualifiedFrameTime.h"
#include "Misc/Timecode.h"
#include "MovieSceneTrackRecorder.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MovieSceneCVarTrackRecorder.generated.h"

#define UE_API TAKETRACKRECORDERS_API

class IConsoleVariable;
class UMovieSceneCVarSection;
class UMovieSceneCVarTrack;
class UMovieSceneFolder;
class UMovieSceneSection;

/**
 * Track Recorder to record the value of a single CVar. If the value of the cvar changes, a new section is created on the same binding.
 */
UCLASS(MinimalAPI)
class UMovieSceneCVarTrackRecorder : public UMovieSceneTrackRecorder
{
	GENERATED_BODY()

public:
	/** Alias for function type of CVar value getter. Returns a string and takes no arguments. */
	using FCVarValueGetter = TFunction<FString()>;

	/** Set and cache the CVar to track and record. Clears any active value getters. */
	UE_API bool SetCVar(FName InCVar);

	/** Add the track for this Track Recorder to the given folder. */
	UE_API void AddTrackToFolder(UMovieSceneFolder* InFolder);

	/** Get the name of the CVar that this track recorder is recording. */
	FName GetCVarName() const { return CVarName; }

	//~ Begin UMovieSceneTrackRecorder
	virtual bool CanBePaused() const override { return true; }
	//~ End UMovieSceneTrackRecorder

	/** Brings the base class overloads that take a timecode and frame into scope, which the overloads below would otherwise hide. */
	using UMovieSceneTrackRecorder::PauseRecording;
	using UMovieSceneTrackRecorder::ResumeRecording;

	/**
	 * Pauses recording, for callers without a timecode and frame of their own. Passes the take's start timecode and LastSampledFrame to the
	 * base PauseRecording. This recorder ignores both, as its PauseRecordingImpl only closes the open section, which already ends at the
	 * last sample.
	 */
	UE_API void PauseRecording();

	/**
	 * Resumes recording after a pause, for callers without a timecode and frame of their own. Passes the take's start timecode and
	 * LastSampledFrame to the base ResumeRecording. This recorder ignores the resume frame: pausing closes the open section, so the base
	 * ResumeRecording has no section to position and this recorder does not implement SetSectionStartTimecodeImpl. The next sample then
	 * opens a new section at its own frame. LastSampledFrame is the frame of the last sample before the pause, not of the next sample, so a
	 * recorder that did position a section here could open it before its first new sample.
	 */
	UE_API void ResumeRecording();

	/**
	 * Set a custom getter to retrieve the value to record for the CVar instead of reading directly from the CVar.
	 * Must be called after SetCVar as SetCVar will clear any currently set getters.
	 * Passing nullptr as InValueGetter will clear the getter function pointer, falling back to reading from the CVar directly.
	 */
	UE_API void SetValueGetter(FCVarValueGetter InValueGetter);

protected:
	//~ Begin UMovieSceneTrackRecorder
	virtual void CreateTrackImpl() override;
	virtual void RecordSampleImpl(const FQualifiedFrameTime& CurrentTime) override;
	virtual void FinalizeTrackImpl() override;
	virtual void CancelTrackImpl() override;
	virtual UMovieSceneSection* GetMovieSceneSection() const override;
	virtual EMovieSceneTrackRecorderPauseResult PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame) override;
	//~ End UMovieSceneTrackRecorder

	//~ Begin UObject
	virtual void BeginDestroy() override;
	//~ End UObject

private:
	/** Finalize the recording once recording has finished, either from being stopped or cancelled. */
	void FinalizeRecording(bool bCancelled);

	/** Remove the track that was created if it is empty. */
	void RemoveTrackIfEmpty();

	/** Begins a new section at the given frame. */
	void BeginSection(const FFrameNumber& InStartFrame, const FString& InWithValue);

	/** Writes InValue as the recorded value on the open section. */
	void SetActiveSectionValue(const FString& InValue);

	/** Drops the cached console variable and stops listening for its unregistration. */
	void ReleaseCVar();

	/** Clears CVarPtr when the console variable it points at is unregistered, before IConsoleManager destroys it. */
	void HandleCVarUnregistered(IConsoleVariable* InUnregisteredCVar);

	/** Registration of HandleCVarUnregistered against IConsoleManager. */
	FDelegateHandle CVarUnregisteredHandle;

	/** The track that is being recorded to. */
	TWeakObjectPtr<UMovieSceneCVarTrack> CVarTrack;

	/** Section currently being recorded to. */
	TWeakObjectPtr<UMovieSceneCVarSection> ActiveCVarSection;

	/** The CVar to track and record. */
	const IConsoleVariable* CVarPtr = nullptr;

	/** CVar Name that has been set to record. */
	FName CVarName;

	/** Value used to track the value of the CVar and detect when it changes. */
	FString CVarStrValue;

	/** Frame of the last recorded sample, in tick resolution. Used by the PauseRecording and ResumeRecording overloads that are not given a frame. */
	FFrameNumber LastSampledFrame;

	/**
	 * Optional getter function to get the value to record for the CVar. Unbound when the CVar is read directly.
	 * Not a UPROPERTY as TFunction is not reflectable. This is transient recording state, set up fresh for each recording,
	 * and is not expected to persist or survive duplication.
	 */
	FCVarValueGetter ValueGetter;
};

#undef UE_API
