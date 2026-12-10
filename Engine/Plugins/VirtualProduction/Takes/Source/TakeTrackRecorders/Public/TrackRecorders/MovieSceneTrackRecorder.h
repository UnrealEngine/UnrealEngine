// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "IMovieSceneTrackRecorderHost.h"
#include "MovieSceneTrackRecorderSettings.h"
#include "UObject/SoftObjectPath.h"
#include "MovieSceneTrackRecorder.generated.h"

// Forward Declare
class UMovieSceneTrackRecorderSettings;

/** The result of a pause operation from a track recorder. */
enum class EMovieSceneTrackRecorderPauseResult : uint8
{
	/** The current section was left open across the pause, so it spans the paused period with no samples recorded during it. */
	HeldSection,
	/** The current section was closed off. When resuming, a new section will be opened. */
	ClosedSection,
	/** The recorder is already finished or finished as part of the pause. It will not be able to be resumed. */
	Finished
};

UCLASS(MinimalAPI, BlueprintType, Transient, Abstract)
class UMovieSceneTrackRecorder : public UObject
{
	GENERATED_BODY()
public:
	/**
	* CreateTrack is called during PreRecording and should perform any clean up of old data, allocate new tracks if needed and create sections that start at a time of zero.
	* The call to PreRecording can take a significant amount of time when many sources are being recorded (due to the possibly large number of allocations) so the creation time
	* is not passed in. Instead Track recorders should implement SetSectionStartTimecodeImpl which will be called when StartRecording is called. StartRecording is called one after 
	* another and should be a non-blocking operation which will ensure all sources will start on the most up to date and in-sync timecode data.
	*/
	void CreateTrack(IMovieSceneTrackRecorderHost* InRecordingHost, UObject* InObjectToRecord, UMovieScene* InMovieScene, UMovieSceneTrackRecorderSettings* InSettingsObject, const FGuid& InObjectGuid)
	{
		OwningTakeRecorderSource = InRecordingHost;
		ObjectToRecord = InObjectToRecord;
		ObjectToRecordPath = InObjectToRecord ? FSoftObjectPath(InObjectToRecord) : FSoftObjectPath();
		ObjectToRecordClass = InObjectToRecord ? InObjectToRecord->GetClass() : nullptr;
		MovieScene = InMovieScene;
		Settings = InSettingsObject;
		ObjectGuid = InObjectGuid;

		bIsPaused = false;
		PauseResult = EMovieSceneTrackRecorderPauseResult::HeldSection;
		SectionClosedOnPause.Reset();
		SectionDeactivatedOnTrackCreation.Reset();

		CreateTrackImpl();

		// We'll also mark the section as inactive (so that it doesn't get evaluated)
		// This is done after the call to Impl because we need to give the track recorders a chance to create
		// sections in the first place. If this behavior is not desired for some edge case you can implement
		// SetSectionStartTimecodeImpl and revert this change.
		if (UMovieSceneSection* Section = GetMovieSceneSection())
		{
			Section->SetIsActive(false);
			SectionDeactivatedOnTrackCreation = Section;
		}
	}

	/** 
	* This is called when Recording actually starts happening. Tracks and Sections should have already been created during CreateTrack so this call simply informs you of:
	*	- What the first frame should be for the Section you have created 
	*	- What Timecode you should embed in your Movie Scene section for syncing via the UI later.
	* This is implemented as a separate call from CreateTrack partially for blocking/sync reasons (in case the Timecode Source is pulled live and not the one cached for a given frame)
	* and partially so that this operation is explicit which will make it easier to follow the timecode logic as the implementations become more integrated with each other.
	* @param InSectionStartTimecode - The externally provided timecode at the time of this recording.
	* @param InSectionFirstFrame - The first frame of the section in sequence tick resolution.
	*/
	void SetSectionStartTimecode(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame)
	{
		// Cache our start timecode on the recorder for any track that uses it later.
		StartTimecode = FMovieSceneTimecodeSource(InSectionStartTimecode);

		PositionCurrentSection(InSectionStartTimecode, InSectionFirstFrame);
	}

	/**
	* This is called after recording has finished for each track. This allows a track recorder to do any post-processing it may
	* require such as removing any sections that did not have any changes in them.
	*/
	void FinalizeTrack()
	{
		// Re-enable the current section, and the section deactivated when the track was created if a pause has since closed it, now that we've finished recording.
		// A Track can still remove these sections in the Finalize implementation but consolidating sections being active/inactive consolidates a large number of repeat implementations.
		UMovieSceneSection* Section = GetMovieSceneSection();
		if (Section)
		{
			Section->SetIsActive(true);
		}

		if (TStrongObjectPtr<UMovieSceneSection> StrongSection = SectionDeactivatedOnTrackCreation.Pin();
			StrongSection.IsValid() && StrongSection.Get() != Section)
		{
			StrongSection->SetIsActive(true);
		}

		FinalizeTrackImpl();
	}

	/**
	* This is called for each track when the recording is cancelled. After CancelTrackImpl, the current section and the section deactivated
	* when the track was created are removed from their tracks, unless CancelTrackImpl already removed them.
	*/
	void CancelTrack()
	{
		CancelTrackImpl();

		// CancelTrackImpl may already have removed the section, and RemoveSection is not safe to call twice for the same section.
		auto RemoveSection = [](UMovieSceneSection* InSection)
			{
				if (UMovieSceneTrack* Track = Cast<UMovieSceneTrack>(InSection->GetOuter());
					Track && Track->HasSection(*InSection))
				{
					Track->RemoveSection(*InSection);
				}
			};

		UMovieSceneSection* Section = GetMovieSceneSection();
		if (Section)
		{
			RemoveSection(Section);
		}

		// The section deactivated when the track was created only differs from the current section once a pause has closed it.
		if (TStrongObjectPtr<UMovieSceneSection> StrongSection = SectionDeactivatedOnTrackCreation.Pin();
			StrongSection.IsValid() && StrongSection.Get() != Section)
		{
			RemoveSection(StrongSection.Get());
		}
	}

	/**
	* This is called each frame and specifies the qualified time that the sampled data should be recorded at. This is passed as 
	* a FQualifiedFrameTime for better handling of mixed resolution sequences as a user may have modified a sub-sequence to be
	* a different resolution than the parent sequence.
	*
	* If the recorder is actively paused or was finished as part of a pause, then RecordSample will early out before calling
	* RecordSampleImpl.
	*/
	void RecordSample(const FQualifiedFrameTime& CurrentTime)
	{
		if (bIsPaused || PauseResult == EMovieSceneTrackRecorderPauseResult::Finished)
		{
			return;
		}

		RecordSampleImpl(CurrentTime);
	}

	/**
	* This is called when the user presses StopRecording. This should be a non-blocking operation as it is called on all sources 
	* one after another as quickly as possible so they all stop at the same time. This can be important for legacy systems that 
	* still rely on floating point time.
	*/
	void StopRecording()
	{
		StopRecordingImpl();
	}

	/**
	* Returns false if the track for this recorder has finished recording data
	*/
	virtual bool ShouldContinueRecording(const FQualifiedFrameTime& FrameTime) const
	{
		return true;
	}

	void InvalidateObjectToRecord()
	{
		ObjectToRecord = nullptr;
		ObjectToRecordPath.Reset();
		ObjectToRecordClass.Reset();
	}

	UObject* GetSourceObject() const
	{
		return ObjectToRecord.Get();
	}

	/** Returns the guid of the binding this recorder records to. */
	const FGuid& GetObjectGuid() const
	{
		return ObjectGuid;
	}

	UMovieSceneTrackRecorderSettings* GetTrackRecorderSettings()
	{
		return  Settings.Get();
	}

	/**
	 * Pause recording. Returns how the recorder chose to handle the pause.
	 *
	 * A recorder that cannot be paused (see CanBePaused) is left untouched and reports HeldSection, as a paused host stops sampling it,
	 * which holds its current section open across the pause in the same way.
	 */
	EMovieSceneTrackRecorderPauseResult PauseRecording(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame)
	{
		if (!CanBePaused())
		{
			return EMovieSceneTrackRecorderPauseResult::HeldSection;
		}

		if (bIsPaused || PauseResult == EMovieSceneTrackRecorderPauseResult::Finished)
		{
			return PauseResult;
		}

		// Snapshot the live target so a replacement can be matched on resume, even if a derived recorder
		// assigned ObjectToRecord directly after CreateTrack.
		if (UObject* LiveObject = ObjectToRecord.Get())
		{
			ObjectToRecordPath = FSoftObjectPath(LiveObject);
			ObjectToRecordClass = LiveObject->GetClass();
		}

		UMovieSceneSection* const SectionBeforePause = GetMovieSceneSection();

		PauseResult = PauseRecordingImpl(InPauseTimecode, InPauseFrame);
		bIsPaused = true;

		const bool bSectionWasClosedOnPause = PauseResult == EMovieSceneTrackRecorderPauseResult::ClosedSection;
		SectionClosedOnPause = bSectionWasClosedOnPause ? SectionBeforePause : nullptr;

		return PauseResult;
	}

	/**
	 * Resume recording after a pause.
	 *
	 * When the track recorder supports multiple sections and has returned EMovieSceneTrackRecorderPauseResult::ClosedSection from
	 * pause recording, the current section is positioned at the resume timecode and frame after ResumeRecordingImpl, and
	 * SetSectionStartTimecodeImpl is called, to ensure the section is set up correctly. StartTimecode is left unchanged, so it keeps
	 * the timecode the take started at. This is skipped if GetMovieSceneSection still returns the section that was closed, so that
	 * section keeps the start frame of the data it already holds. It still runs when GetMovieSceneSection returns nullptr.
	 *
	 * @param InResumeTimecode - Timecode to resume from.
	 * @param InResumeFrame - The frame from which to resume recording, in sequence tick resolution.
	 */
	void ResumeRecording(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame)
	{
		if (!bIsPaused)
		{
			return;
		}

		bIsPaused = false;

		if (PauseResult == EMovieSceneTrackRecorderPauseResult::Finished)
		{
			return;
		}

		if (!ObjectToRecord.IsValid() && ObjectToRecordPath.IsValid())
		{
			// Explicitly not doing a TryLoad, as the object must be already valid for this to be safe.
			UObject* ResolvedObject = ObjectToRecordPath.ResolveObject();

			UClass* ExpectedClass = ObjectToRecordClass.Get();
			if (ExpectedClass && IsValid(ResolvedObject) && ResolvedObject->IsA(ExpectedClass) && HandleTargetReplacedOnResume(ResolvedObject))
			{
				ObjectToRecord = ResolvedObject;
			}
		}

		ResumeRecordingImpl(InResumeTimecode, InResumeFrame);

		// Only a recorder that is supporting multiple sections needs it positioned correctly. Therefore we only call
		// PositionCurrentSection in this case and calling this on a held section would potentially move the start
		// frame of data that has already been recorded.
		if (PauseResult == EMovieSceneTrackRecorderPauseResult::ClosedSection)
		{
			// An implementation that did not open a new section may still return the one it closed, and positioning that would move
			// its start to the resume frame and discard everything it recorded before the pause.
			UMovieSceneSection* const CurrentSection = GetMovieSceneSection();
			if (CurrentSection == nullptr || CurrentSection != SectionClosedOnPause.Get())
			{
				// Calling PositionCurrentSection instead of SetSectionStartTimecode to avoid overwriting StartTimecode on a resume.
				PositionCurrentSection(InResumeTimecode, InResumeFrame);
			}
		}
	}

	/** Returns if this recorder is currently paused. */
	bool IsPaused() const { return bIsPaused; }

	/**
	 * Returns if this recorder supports being paused. Defaults to false, in which case PauseRecording and ResumeRecording leave it untouched.
	 * A recorder that implements PauseRecordingImpl, or relies on its default to hold its section open with the pause bookkeeping, returns true.
	 */
	virtual bool CanBePaused() const { return false; }

	/**
	* Set the directory where the recorded values are saved
	* @param InDirectory the directory to save the data
	**/
	virtual void SetSavedRecordingDirectory(const FString& InDirectory) {};

	/**
	* Load the recorded file and create a section
	* @param InFileName The file to load
	* @param InMovieScene The Movie Scene to put the loaded track and section.
	* @return  Returns true if it was loaded and a section was created, false otherwise.
	*/
	virtual bool LoadRecordedFile(const FString& InFileName, UMovieScene *InMovieScene, TMap<FGuid, AActor*>& ActorGuidToActorMap, TFunction<void()> InCompletionCallback) { return false; }

protected:
	virtual void CreateTrackImpl() {}
	virtual void SetSectionStartTimecodeImpl(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame) {}
	virtual void RecordSampleImpl(const FQualifiedFrameTime& CurrentTime) {}
	virtual void StopRecordingImpl() {}
	virtual void FinalizeTrackImpl() {}
	virtual void CancelTrackImpl() {}
	virtual UMovieSceneSection* GetMovieSceneSection() const { return nullptr; }

	/**
	 * Pause the current recording. Only called when CanBePaused returns true. The default behaviour will do nothing, which will hold the
	 * current section open. While paused, samples stop being recorded regardless of the PauseResult.
	 * Override this to allow custom logic such as closing off the current section (EMovieSceneTrackRecorderPauseResult::ClosedSection) to allow for a new
	 * section to be opened in ResumeRecordingImpl. FinalizeTrack re-activates, and CancelTrack removes, the section GetMovieSceneSection returns
	 * at that point and the section CreateTrack deactivated, whatever happened to it during the take. Any other section opened by the implementation,
	 * such as one closed by an earlier pause, is the implementation's to activate on finalize and remove on cancel. The recording can also be finished
	 * as part of the pause, in which case this function should return EMovieSceneTrackRecorderPauseResult::Finished.
	 */
	virtual EMovieSceneTrackRecorderPauseResult PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame)
	{
		return EMovieSceneTrackRecorderPauseResult::HeldSection;
	}

	/**
	 * Resume recording after a pause. Called for HeldSection and ClosedSection results, but not after the recorder finished.
	 * ObjectToRecord may be invalid here if the target was not recovered. Implementations that open a new section on resume should
	 * check it is valid first, as the current section is positioned at the resume timecode and frame afterwards when PauseResult is
	 * ClosedSection. SetSectionStartTimecodeImpl is also called at that point, so an implementation that treats it as the start of recording
	 * must allow for it being called again on resume.
	 * A section opened on resume is not made inactive by the base class. The implementation should make it inactive itself so it is not
	 * evaluated onto the object being recorded, and activate it again on finalize once it is no longer the current section.
	 */
	virtual void ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame) {}

	/**
	 * Called during a resume call if the original object has become invalid but its snapshotted soft path resolves to a replacement object.
	 *
	 * This is possible during situations such as level streaming, where the original actor was destroyed, and a new actor spawned in its place. They represent the
	 * same actor and path, but have two different instances.
	 *
	 * ObjectToRecord will not yet be set to the new value when calling this function, so all checks must be done from InNewObject. It is not guaranteed that
	 * InNewObject is registered, initialised or similar. Implementing classes should handle this within their recording logic.
	 *
	 * The path and class used to find InNewObject are snapshotted from ObjectToRecord on pause, falling back to the object given to CreateTrack if
	 * ObjectToRecord was already invalid at that point. A recorder that assigns ObjectToRecord directly may therefore be given an object of the CreateTrack
	 * type rather than the type it assigned, so implementations must verify the type of InNewObject themselves rather than rely on the base class check.
	 *
	 * Return true only when this recorder has validated and repaired any cached state required to record from InNewObject. Returning true
	 * will allow ObjectToRecord to then be updated before ResumeRecordingImpl is called.
	 *
	 * Defaults to return false so that track recorders keep their current behaviour without implementing.
	 */
	virtual bool HandleTargetReplacedOnResume(UObject* InNewObject)
	{
		return false;
	}

protected:
	/** Object to record from */
	TWeakObjectPtr<UObject> ObjectToRecord;

	/** The soft path of ObjectToRecord. Set in CreateTrack and refreshed from the live ObjectToRecord on pause. Used to find a replacement object on resume. */
	FSoftObjectPath ObjectToRecordPath;

	/** The class of ObjectToRecord. Set in CreateTrack and refreshed from the live ObjectToRecord on pause. Used to verify any replacement is compatible. */
	TWeakObjectPtr<UClass> ObjectToRecordClass;

	/** Owning Object GUID in the Level Sequence */
	FGuid ObjectGuid;

	/** Movie Scene we're supposed to record to */
	TWeakObjectPtr<UMovieScene> MovieScene;

	/** The Actor Source that owns us */
	IMovieSceneTrackRecorderHost* OwningTakeRecorderSource;

	/** Settings object for the factory that created us. Can be nullptr if the factory has no settings object. */
	TWeakObjectPtr<UMovieSceneTrackRecorderSettings> Settings;

	/** The timecode source at the beginning of recording */
	FMovieSceneTimecodeSource StartTimecode;

private:
	/**
	 * Position the section returned by GetMovieSceneSection at InSectionStartTimecode and InSectionFirstFrame, if there is one, without
	 * changing StartTimecode. Calls SetSectionStartTimecodeImpl whether or not there is a section, allowing for lazy section creation.
	 */
	void PositionCurrentSection(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame)
	{
		// If the track recorder knows about its section at this point in time (it should!) then we'll just set the start frames and timecode source
		// for them.
		if (UMovieSceneSection* Section = GetMovieSceneSection())
		{
			Section->TimecodeSource = FMovieSceneTimecodeSource(InSectionStartTimecode);

			// Ensure we're expanded to at least the next frame so that we don't set the start past the end
			// when we set the first frame.
			Section->ExpandToFrame(InSectionFirstFrame + FFrameNumber(1));
			Section->SetStartFrame(TRangeBound<FFrameNumber>::Inclusive(InSectionFirstFrame));
		}

		SetSectionStartTimecodeImpl(InSectionStartTimecode, InSectionFirstFrame);
	}

	/** If this recorder is currently paused. */
	bool bIsPaused = false;

	/**
	 * The result of the last pause.
	 * This defaults to EMovieSceneTrackRecorderPauseResult::HeldSection so that any recorders that have not explicitly
	 * implemented a pause behaviour will report as holding the section, which is the default behaviour when simply pausing updates.
	 */
	EMovieSceneTrackRecorderPauseResult PauseResult = EMovieSceneTrackRecorderPauseResult::HeldSection;

	/** The section CreateTrack deactivated, if the implementation had created one by then. */
	TWeakObjectPtr<UMovieSceneSection> SectionDeactivatedOnTrackCreation;

	/** The section the last pause closed, if it returned ClosedSection. Used on resume to detect that no new section was opened. */
	TWeakObjectPtr<UMovieSceneSection> SectionClosedOnPause;
};
