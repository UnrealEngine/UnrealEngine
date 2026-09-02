// Copyright Epic Games, Inc. All Rights Reserved.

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

	/** Pauses recording any new samples from the next tick. */
	UE_API void PauseRecording();

	/** If paused, will allow CVar value samples to be collected again next tick. */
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
	virtual void SetSectionStartTimecodeImpl(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame) override;
	virtual void RecordSampleImpl(const FQualifiedFrameTime& CurrentTime) override;
	virtual void FinalizeTrackImpl() override;
	virtual void CancelTrackImpl() override;
	virtual UMovieSceneSection* GetMovieSceneSection() const override;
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

	/** If this track recorder is paused or not. When paused, it continues to tick but will not record any new samples. */
	bool bIsPaused = false;

	/** If the recorder was paused last time RecordSampleImpl ran. */
	bool bWasPaused = false;

	/**
	 * Optional getter function to get the value to record for the CVar. Unbound when the CVar is read directly.
	 * Not a UPROPERTY as TFunction is not reflectable. This is transient recording state, set up fresh for each recording,
	 * and is not expected to persist or survive duplication.
	 */
	FCVarValueGetter ValueGetter;
};

#undef UE_API
