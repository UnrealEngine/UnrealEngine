// Copyright Epic Games, Inc. All Rights Reserved.

#include "TrackRecorders/MovieSceneCVarTrackRecorder.h"
#include "HAL/IConsoleManager.h"
#include "MovieScene.h"
#include "MovieSceneFolder.h"
#include "MovieSceneSection.h"
#include "Sections/MovieSceneCVarSection.h"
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
	bIsPaused = true;
}

void UMovieSceneCVarTrackRecorder::ResumeRecording()
{
	bIsPaused = false;
}

void UMovieSceneCVarTrackRecorder::SetValueGetter(FCVarValueGetter InValueGetter)
{
	// An unbound getter is a valid argument and clears any current getter, returning to reading the CVar directly.
	ValueGetter = MoveTemp(InValueGetter);
}

void UMovieSceneCVarTrackRecorder::CreateTrackImpl()
{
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

void UMovieSceneCVarTrackRecorder::SetSectionStartTimecodeImpl(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame)
{
	// Intentionally not storing the provided timecode and frame here as we collect that on the first sample recorded.
	bIsPaused = false;
	bWasPaused = false;
}

void UMovieSceneCVarTrackRecorder::RecordSampleImpl(const FQualifiedFrameTime& CurrentTime)
{
	if (!CVarTrack.IsValid() || !MovieScene.IsValid() || CVarPtr == nullptr)
	{
		return;
	}

	if (!bIsPaused)
	{
		const FString CVarValueThisSample = ValueGetter.IsSet() ? ValueGetter() : CVarPtr->GetString();
		const FFrameNumber Frame = CurrentTime.ConvertTo(MovieScene->GetTickResolution()).FloorToFrame();

		if (ActiveCVarSection.IsValid() && (bWasPaused || CVarValueThisSample != CVarStrValue))
		{
			if (bWasPaused)
			{
				ActiveCVarSection.Reset();
			}
			else if (ActiveCVarSection->GetInclusiveStartFrame() < Frame)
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

	bWasPaused = bIsPaused;
}

void UMovieSceneCVarTrackRecorder::FinalizeTrackImpl()
{
	FinalizeRecording(/*bCancelled*/ false);
}

void UMovieSceneCVarTrackRecorder::CancelTrackImpl()
{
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
	bIsPaused = false;
	bWasPaused = false;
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
