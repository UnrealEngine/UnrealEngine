// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TrackRecorders/MovieSceneCVarTrackRecorder.h"
#include "HAL/IConsoleManager.h"
#include "MovieScene.h"
#include "MovieSceneFolder.h"
#include "MovieSceneSection.h"
#include "Sections/MovieSceneCVarSection.h"
#include "Trace/TakeTrackRecordersTracing.h"
#include "Templates/UnrealTemplate.h"
#include "Tracks/MovieSceneCVarTrack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneCVarTrackRecorder)

namespace UE::CVarTrackRecorder::Private
{

/** Create a new inactive UMovieSceneCVarSection in the given track at the given frame. The range of the new section is set to [AtFrame, AtFrame]. */
static UMovieSceneCVarSection* CreateSection(UMovieSceneCVarTrack& InTrack, const FFrameNumber& AtFrame)
{
	UMovieSceneCVarSection* NewSection = CastChecked<UMovieSceneCVarSection>(InTrack.CreateNewSection());
	InTrack.UMovieSceneTrack::AddSection(*NewSection);

	NewSection->SetRange(TRange<FFrameNumber>::Inclusive(AtFrame, AtFrame));

	// Deactivate so it does not evaluate whilst recording.
	NewSection->SetIsActive(false);

	return NewSection;
}

} // namespace UE::CVarTrackRecorder::Private

bool UMovieSceneCVarTrackRecorder::SetCVar(FName InCVar)
{
	ReleaseCVar();

	CVarPtr = IConsoleManager::Get().FindConsoleVariable(*InCVar.ToString());
	if (CVarPtr == nullptr)
	{
		return false;
	}

	CVarName = InCVar;
	CVarUnregisteredHandle = IConsoleManager::Get().OnCVarUnregistered().AddUObject(
		this, &UMovieSceneCVarTrackRecorder::HandleCVarUnregistered);

	return true;
}

void UMovieSceneCVarTrackRecorder::AddTrackToFolder(UMovieSceneFolder* InFolder)
{
	if (CVarTrack.IsValid() && IsValid(InFolder))
	{
		InFolder->AddChildTrack(CVarTrack.Get());
	}
}

void UMovieSceneCVarTrackRecorder::PauseRecording()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::PauseRecording);
	// Passing the cached start timecode back keeps it unchanged, as these callers have no timecode of their own to supply.
	PauseRecording(StartTimecode.Timecode, LastSampledFrame);
}

void UMovieSceneCVarTrackRecorder::ResumeRecording()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::ResumeRecording);
	ResumeRecording(StartTimecode.Timecode, LastSampledFrame);
}

void UMovieSceneCVarTrackRecorder::SetValueGetter(FCVarValueGetter InValueGetter)
{
	// An unbound getter is a valid argument and clears any current getter, returning to reading the CVar directly.
	ValueGetter = MoveTemp(InValueGetter);
}

void UMovieSceneCVarTrackRecorder::CreateTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::CreateTrackImpl);
	// The CVar to Record must be set before CreateTrack is called.
	if (CVarPtr == nullptr)
	{
		return;
	}

	if (TStrongObjectPtr<UMovieScene> StrongMovieScene = MovieScene.Pin())
	{
		// Always add a new track for this cvar to allow multiple cvars to be recorded on the same binding.
		CVarTrack = StrongMovieScene->AddTrack<UMovieSceneCVarTrack>();
#if WITH_EDITORONLY_DATA
		if (CVarTrack.IsValid())
		{
			CVarTrack->SetDisplayName(FText::FromName(CVarName));
		}
#endif // WITH_EDITORONLY_DATA
	}
}

void UMovieSceneCVarTrackRecorder::RecordSampleImpl(const FQualifiedFrameTime& CurrentTime)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::RecordSampleImpl);
	if (!CVarTrack.IsValid() || !MovieScene.IsValid() || CVarPtr == nullptr)
	{
		return;
	}

	const FString CVarValueThisSample = ValueGetter.IsSet() ? ValueGetter() : CVarPtr->GetString();
	const FFrameNumber Frame = CurrentTime.ConvertTo(MovieScene->GetTickResolution()).FloorToFrame();
	LastSampledFrame = Frame;

	if (ActiveCVarSection.IsValid() && CVarValueThisSample != CVarStrValue)
	{
		if (ActiveCVarSection->GetInclusiveStartFrame() < Frame)
		{
			ActiveCVarSection->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(Frame));
			ActiveCVarSection.Reset();
		}
		else
		{
			// The value changed on the frame the section opened. Closing it here would leave a zero
			// length section, so carry the new value on the section that is already open.
			SetActiveSectionValue(CVarValueThisSample);
		}
	}

	if (!ActiveCVarSection.IsValid())
	{
		// Create a new section
		BeginSection(Frame, CVarValueThisSample);
	}

	if (ActiveCVarSection.IsValid())
	{
		// Expand the active section to the current frame and update our last known value.
		CVarStrValue = CVarValueThisSample;
		ActiveCVarSection->ExpandToFrame(Frame);
	}
}

EMovieSceneTrackRecorderPauseResult UMovieSceneCVarTrackRecorder::PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::PauseRecordingImpl);
	// The open section already ends at the last sample. Dropping it here makes the first sample after resuming open a new
	// section, so the paused period is left as a gap rather than holding the value across it.
	ActiveCVarSection.Reset();
	return EMovieSceneTrackRecorderPauseResult::ClosedSection;
}

void UMovieSceneCVarTrackRecorder::FinalizeTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::FinalizeTrackImpl);
	FinalizeRecording(/*bCancelled*/ false);
}

void UMovieSceneCVarTrackRecorder::CancelTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::CancelTrackImpl);
	FinalizeRecording(/*bCancelled*/ true);
}

UMovieSceneSection* UMovieSceneCVarTrackRecorder::GetMovieSceneSection() const
{
	return ActiveCVarSection.Get();
}

void UMovieSceneCVarTrackRecorder::BeginDestroy()
{
	ReleaseCVar();

	Super::BeginDestroy();
}

void UMovieSceneCVarTrackRecorder::FinalizeRecording(bool bCancelled)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneCVarTrackRecorder::FinalizeRecording);
	if (TStrongObjectPtr<UMovieSceneCVarTrack> StrongTrack = CVarTrack.Pin())
	{
		// Copied because RemoveSection mutates the track's section array.
		const TArray<UMovieSceneSection*> Sections = StrongTrack->GetAllSections();
		for (UMovieSceneSection* Section : Sections)
		{
			if (Section == nullptr)
			{
				continue;
			}

			if (bCancelled || Section->GetRange().IsEmpty())
			{
				StrongTrack->UMovieSceneTrack::RemoveSection(*Section);
			}
			else
			{
				// Sections are created inactive so they do not evaluate whilst recording.
				Section->SetIsActive(true);
			}
		}
	}

	RemoveTrackIfEmpty();

	ReleaseCVar();
	CVarTrack.Reset();
	ActiveCVarSection.Reset();
}

void UMovieSceneCVarTrackRecorder::RemoveTrackIfEmpty()
{
	if (!MovieScene.IsValid())
	{
		return;
	}

	if (TStrongObjectPtr<UMovieSceneCVarTrack> StrongTrack = CVarTrack.Pin())
	{
		if (StrongTrack->GetAllSections().IsEmpty())
		{
			MovieScene->RemoveTrack(*StrongTrack.Get());
		}
	}
}

void UMovieSceneCVarTrackRecorder::BeginSection(const FFrameNumber& InStartFrame, const FString& InWithValue)
{
	ActiveCVarSection = UE::CVarTrackRecorder::Private::CreateSection(*CVarTrack, InStartFrame);
	SetActiveSectionValue(InWithValue);
}

void UMovieSceneCVarTrackRecorder::SetActiveSectionValue(const FString& InValue)
{
	if (ActiveCVarSection.IsValid())
	{
		ActiveCVarSection->ConsoleVariables.ValuesByCVar.Add(CVarName.ToString(), InValue);
	}
}

void UMovieSceneCVarTrackRecorder::ReleaseCVar()
{
	if (CVarUnregisteredHandle.IsValid())
	{
		IConsoleManager::Get().OnCVarUnregistered().Remove(CVarUnregisteredHandle);
		CVarUnregisteredHandle.Reset();
	}

	CVarPtr = nullptr;
	ValueGetter.Reset();
}

void UMovieSceneCVarTrackRecorder::HandleCVarUnregistered(IConsoleVariable* InUnregisteredCVar)
{
	// FConsoleManager broadcasts this while holding its own object lock, so nothing here may call back
	// into IConsoleManager. Unbinding is left to ReleaseCVar.
	if (InUnregisteredCVar == CVarPtr)
	{
		CVarPtr = nullptr;
		ValueGetter.Reset();
	}
}
