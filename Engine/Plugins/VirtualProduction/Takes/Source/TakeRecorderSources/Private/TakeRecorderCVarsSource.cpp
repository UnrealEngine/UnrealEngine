// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TakeRecorderCVarsSource.h"
#include "Containers/Set.h"
#include "HAL/IConsoleManager.h"
#include "LevelSequence.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/FrameRate.h"
#include "Misc/QualifiedFrameTime.h"
#include "Misc/Timecode.h"
#include "MovieScene.h"
#include "MovieSceneFolder.h"
#include "TakeRecorderSources.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/TakeSourcesTracing.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderCVarsSource)

DEFINE_LOG_CATEGORY_STATIC(LogTakeRecorderCVarsSource, Log, All);

namespace UE::TakeRecorderCVarsSource::Private
{

/**
 * Convert InTime to a timecode and a frame at the target movie scene's tick resolution. The timecode uses the root sequence's display
 * rate, falling back to the target's, so it matches the timecode UTakeRecorderSources passes to StartRecording.
 */
static void ConvertToTimecodeAndFrame(const FQualifiedFrameTime& InTime, const ULevelSequence* InRootSequence, const UMovieScene& InTargetMovieScene,
	FTimecode& OutTimecode, FFrameNumber& OutFrame)
{
	const UMovieScene* RootMovieScene = InRootSequence ? InRootSequence->GetMovieScene() : nullptr;
	const FFrameRate DisplayRate = RootMovieScene ? RootMovieScene->GetDisplayRate() : InTargetMovieScene.GetDisplayRate();
	OutTimecode = FTimecode::FromFrameNumber(InTime.ConvertTo(DisplayRate).FloorToFrame(), DisplayRate);
	OutFrame = InTime.ConvertTo(InTargetMovieScene.GetTickResolution()).FloorToFrame();
}

} // namespace UE::TakeRecorderCVarsSource::Private

UTakeRecorderCVarsSource::UTakeRecorderCVarsSource(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	TrackTint = FColor(23, 89, 145, 65);
}

bool UTakeRecorderCVarsSource::AddCVar(FName InCVar)
{
	const FString CVarName = InCVar.ToString();
	if (IConsoleManager::Get().FindConsoleVariable(*CVarName) == nullptr)
	{
		UE_LOGF(LogTakeRecorderCVarsSource, Warning, "Skipping %ls as it does not resolve to a valid console variable.", *CVarName);
		return false;
	}

	bool bAlreadyInSet = false;
	CVars.CVars.Add(InCVar, &bAlreadyInSet);
	return !bAlreadyInSet;
}

bool UTakeRecorderCVarsSource::AddCVar(FName InCVar, UMovieSceneCVarTrackRecorder::FCVarValueGetter InValueFunc)
{
	AddCVar(InCVar);
	// We purposefully explicitly check the CVar set directly to capture existing entries that were not added by the above AddCVar call.
	if (!CVars.CVars.Contains(InCVar))
	{
		return false;
	}

	CVarValueGetters.Add(InCVar, MoveTemp(InValueFunc));

	// A track recorder may already exist for this CVar (it was in the set when recording started, or it is paused awaiting a
	// resume), in which case CreateTrackRecorderForCVar will not run again and the getter has to be pushed onto it here.
	if (UMovieSceneCVarTrackRecorder* TrackRecorder = FindTrackRecorderForCVar(InCVar))
	{
		TrackRecorder->SetValueGetter(CVarValueGetters[InCVar]);
	}

	return true;
}

bool UTakeRecorderCVarsSource::RemoveCVar(FName InCVar)
{
	if (CVars.CVars.Remove(InCVar) == 0)
	{
		return false;
	}

	// Clear the getter from any live recorder as well as from the map. The recorder is only paused rather than destroyed, so a
	// later re-add that supplies no getter would otherwise resume it with this stale getter still installed.
	if (CVarValueGetters.Remove(InCVar) > 0)
	{
		if (UMovieSceneCVarTrackRecorder* TrackRecorder = FindTrackRecorderForCVar(InCVar))
		{
			TrackRecorder->SetValueGetter(nullptr);
		}
	}

	return true;
}

TArray<UTakeRecorderSource*> UTakeRecorderCVarsSource::PreRecording(ULevelSequence* InSequence, FMovieSceneSequenceID InSequenceID, ULevelSequence* InRootSequence, FManifestSerializer* InManifestSerializer)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::PreRecording);
	TargetLevelSequence = InSequence;
	RootLevelSequence = InRootSequence;
	bResumePending = false;
	UMovieScene* TargetMovieScene = TargetLevelSequence.IsValid() ? TargetLevelSequence->GetMovieScene() : nullptr;

	if (!TargetMovieScene)
	{
		return {};
	}

	// For each CVar, create a track recorder.
	for (const FName CVar : CVars.CVars)
	{
		// Prevent recordings of an empty entry.
		if (!CVar.IsNone())
		{
			CreateTrackRecorderForCVar(*TargetMovieScene, CVar);
		}
	}

	bIsRecording = true;

	return {};
}

void UTakeRecorderCVarsSource::StartRecording(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame, ULevelSequence* InSequence)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::StartRecording);
	for (UMovieSceneTrackRecorder* TrackRecorder : TrackRecorders)
	{
		if (::IsValid(TrackRecorder))
		{
			TrackRecorder->SetSectionStartTimecode(InSectionStartTimecode, InSectionFirstFrame);
		}
	}

	CVarsRecordedLastFrame = CVars.CVars;
}

void UTakeRecorderCVarsSource::TickRecording(const FQualifiedFrameTime& CurrentTime)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::TickRecording);
	UMovieScene* MovieScene = TargetLevelSequence.IsValid() ? TargetLevelSequence->GetMovieScene() : nullptr;

	// Resumed before the set diff below, so a CVar removed during the pause is left paused by ResumeTrackRecorders and the diff then
	// pauses or resumes recorders against an up to date paused state. Resumed at this tick's frame as it is the next one sampled.
	if (bResumePending)
	{
		bResumePending = false;
		if (MovieScene)
		{
			FTimecode ResumeTimecode;
			FFrameNumber ResumeFrame;
			UE::TakeRecorderCVarsSource::Private::ConvertToTimecodeAndFrame(CurrentTime, RootLevelSequence.Get(), *MovieScene, ResumeTimecode, ResumeFrame);
			ResumeTrackRecorders(ResumeTimecode, ResumeFrame);
		}
	}

	// Check if we have had any additions since last frame
	if (MovieScene)
	{
		const TSet<FName> Added = CVars.CVars.Difference(CVarsRecordedLastFrame);
		const TSet<FName> Removed = CVarsRecordedLastFrame.Difference(CVars.CVars);

		if (!Added.IsEmpty() || !Removed.IsEmpty())
		{
			FTimecode Timecode;
			FFrameNumber FrameNumber;
			UE::TakeRecorderCVarsSource::Private::ConvertToTimecodeAndFrame(CurrentTime, RootLevelSequence.Get(), *MovieScene, Timecode, FrameNumber);

			ProcessAddedDuringRecording(Added, *MovieScene, Timecode, FrameNumber);
			ProcessRemovedDuringRecording(Removed, Timecode, FrameNumber);
			CVarsRecordedLastFrame = CVars.CVars;
		}
	}

	for (UMovieSceneTrackRecorder* Recorder : TrackRecorders)
	{
		if (::IsValid(Recorder))
		{
			Recorder->RecordSample(CurrentTime);
		}
	}
}

void UTakeRecorderCVarsSource::StopRecording(ULevelSequence* InSequence)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::StopRecording);
	for (UMovieSceneTrackRecorder* TrackRecorder : TrackRecorders)
	{
		if (::IsValid(TrackRecorder))
		{
			TrackRecorder->StopRecording();
		}
	}
}

TArray<UTakeRecorderSource*> UTakeRecorderCVarsSource::PostRecording(ULevelSequence* InSequence, ULevelSequence* InRootSequence, const bool bCancelled)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::PostRecording);
	// Finalize each Section Recorder and allow it to write data into the Level Sequence.
	for (UMovieSceneTrackRecorder* TrackRecorder : TrackRecorders)
	{
		if (::IsValid(TrackRecorder))
		{
			if (bCancelled)
			{
				TrackRecorder->CancelTrack();
			}
			else
			{
				TrackRecorder->FinalizeTrack();
			}
		}
	}

	bIsRecording = false;
	bResumePending = false;

	TrackRecorders.Reset();
	LastUsedFolder.Reset();

	return {};
}

FText UTakeRecorderCVarsSource::GetDisplayTextImpl() const
{
	return NSLOCTEXT("UTakeRecorderCVarsSource", "Label", "Console Variables");
}

FText UTakeRecorderCVarsSource::GetAddSourceDisplayTextImpl() const
{
	return NSLOCTEXT("UTakeRecorderCVarsSource", "TakeRecorderDisplayName", "Console Variables");
}

FText UTakeRecorderCVarsSource::GetDescriptionTextImpl() const
{
	const int32 CVarCount = UniqueCVarCount();

	if (CVarCount == 0)
	{
		return NSLOCTEXT("UTakeRecorderCVarsSource", "LabelCVarRecorderNoCVarsSet", "No CVars Set");
	}

	if (bIsRecording)
	{
		return CVarCount == 1
			? NSLOCTEXT("UTakeRecorderCVarsSource", "LabelCVarRecorderRecordingOneCVar", "Recording 1 CVar")
			: FText::Format(NSLOCTEXT("UTakeRecorderCVarsSource", "LabelCVarRecorderRecordingCVars", "Recording {0} CVars"), FText::AsNumber(CVarCount));
	}
	else
	{
		return CVarCount == 1
			? NSLOCTEXT("UTakeRecorderCVarsSource", "LabelCVarRecorderOneCVarSet", "1 CVar Set")
			: FText::Format(NSLOCTEXT("UTakeRecorderCVarsSource", "LabelCVarRecorderCVarsSet", "{0} CVars Set"), FText::AsNumber(CVarCount));
	}
}

bool UTakeRecorderCVarsSource::CanAddSource(UTakeRecorderSources* InSources) const
{
	for (UTakeRecorderSource* Source : InSources->GetSources())
	{
		if (::IsValid(Source) && Source->IsA<UTakeRecorderCVarsSource>())
		{
			return false;
		}
	}
	return true;
}

FString UTakeRecorderCVarsSource::GetSubsceneTrackName(ULevelSequence* InSequence) const
{
	return TEXT("Console Variables");
}

void UTakeRecorderCVarsSource::AddContentsToFolder(UMovieSceneFolder* InFolder)
{
	for (UMovieSceneCVarTrackRecorder* TrackRecorder : TrackRecorders)
	{
		if (::IsValid(TrackRecorder))
		{
			TrackRecorder->AddTrackToFolder(InFolder);
		}
	}
	LastUsedFolder = InFolder;
}

UMovieSceneCVarTrackRecorder* UTakeRecorderCVarsSource::FindTrackRecorderForCVar(FName InCVar) const
{
	const TObjectPtr<UMovieSceneCVarTrackRecorder>* Found = TrackRecorders.FindByPredicate(
		[InCVar](const TObjectPtr<UMovieSceneCVarTrackRecorder>& TrackRecorder)
		{
			return ::IsValid(TrackRecorder) && TrackRecorder->GetCVarName() == InCVar;
		});
	return Found != nullptr ? Found->Get() : nullptr;
}

void UTakeRecorderCVarsSource::ProcessAddedDuringRecording(const TSet<FName>& InAdded, UMovieScene& InMovieScene, const FTimecode& InTimecode, const FFrameNumber& InFrame)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::ProcessAddedDuringRecording);
	TSet<FName> RecordersResumedFor;

	for (TObjectPtr<UMovieSceneCVarTrackRecorder>& TrackRecorder : TrackRecorders)
	{
		if (::IsValid(TrackRecorder) && InAdded.Contains(TrackRecorder->GetCVarName()))
		{
			TrackRecorder->ResumeRecording(InTimecode, InFrame);
			RecordersResumedFor.Add(TrackRecorder->GetCVarName());
		}
	}

	const TSet<FName> CreateNewFor = InAdded.Difference(RecordersResumedFor);
	for (const FName AddedCVar : CreateNewFor)
	{
		if (AddedCVar.IsNone())
		{
			continue;
		}

		if (UMovieSceneCVarTrackRecorder* TrackRecorder = CreateTrackRecorderForCVar(InMovieScene, AddedCVar))
		{
			TrackRecorder->SetSectionStartTimecode(InTimecode, InFrame);
			TrackRecorder->AddTrackToFolder(LastUsedFolder.Get());
		}
	}
}

void UTakeRecorderCVarsSource::ProcessRemovedDuringRecording(const TSet<FName>& InRemoved, const FTimecode& InTimecode, const FFrameNumber& InFrame)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::ProcessRemovedDuringRecording);
	for (const TObjectPtr<UMovieSceneCVarTrackRecorder>& TrackRecorder : TrackRecorders)
	{
		if (::IsValid(TrackRecorder) && InRemoved.Contains(TrackRecorder->GetCVarName()))
		{
			TrackRecorder->PauseRecording(InTimecode, InFrame);
		}
	}
}

bool UTakeRecorderCVarsSource::GetCachedTimecodeAndFrame(FTimecode& OutTimecode, FFrameNumber& OutFrame) const
{
	const UMovieScene* MovieScene = TargetLevelSequence.IsValid() ? TargetLevelSequence->GetMovieScene() : nullptr;
	const UTakeRecorderSources* Sources = GetTypedOuter<UTakeRecorderSources>();
	if (!bIsRecording || !MovieScene || !::IsValid(Sources))
	{
		return false;
	}

	UE::TakeRecorderCVarsSource::Private::ConvertToTimecodeAndFrame(Sources->GetCachedFrameTime(), RootLevelSequence.Get(), *MovieScene, OutTimecode, OutFrame);
	return true;
}

bool UTakeRecorderCVarsSource::PauseRecordingImpl()
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::PauseRecordingImpl);
	// The track recorders are still paused from the earlier pause, so cancelling the pending resume is all that is needed.
	if (bResumePending)
	{
		bResumePending = false;
		return true;
	}

	// Fails until this source's PreRecording has started recording, so a source added part way through a take cannot be paused before it starts.
	FTimecode Timecode;
	FFrameNumber Frame;
	if (!GetCachedTimecodeAndFrame(Timecode, Frame))
	{
		return false;
	}

	for (UMovieSceneCVarTrackRecorder* TrackRecorder : TrackRecorders)
	{
		if (::IsValid(TrackRecorder))
		{
			TrackRecorder->PauseRecording(Timecode, Frame);
		}
	}

	return true;
}

bool UTakeRecorderCVarsSource::ResumeRecordingImpl()
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::ResumeRecordingImpl);
	FTimecode Timecode;
	FFrameNumber Frame;
	if (!GetCachedTimecodeAndFrame(Timecode, Frame))
	{
		return false;
	}

	// The cached frame is the last tick the owning sources processed, not the frame this source samples next, so resuming there could
	// open a section before its first sampled value. The track recorders are resumed by the next TickRecording instead, at the frame it samples.
	bResumePending = true;

	return true;
}

void UTakeRecorderCVarsSource::ResumeTrackRecorders(const FTimecode& InSectionStartTimecode, const FFrameNumber& InSectionFirstFrame)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderCVarsSource::ResumeTrackRecorders);
	for (UMovieSceneCVarTrackRecorder* TrackRecorder : TrackRecorders)
	{
		// Only CVars currently in the set are resumed, so a removed CVar stays paused. The current set is used rather than
		// CVarsRecordedLastFrame because, once StartRecording has set it, that is only updated by the set diff in TickRecording, which
		// runs after this. That diff still processes any set changes made whilst paused.
		if (::IsValid(TrackRecorder) && CVars.CVars.Contains(TrackRecorder->GetCVarName()))
		{
			TrackRecorder->ResumeRecording(InSectionStartTimecode, InSectionFirstFrame);
		}
	}
}

int32 UTakeRecorderCVarsSource::UniqueCVarCount() const
{
	int32 Count = 0;
	for (const FName CVarName : CVars.CVars)
	{
		if (!CVarName.IsNone())
		{
			++Count;
		}
	}
	return Count;
}

UMovieSceneCVarTrackRecorder* UTakeRecorderCVarsSource::CreateTrackRecorderForCVar(UMovieScene& InTargetMovieScene, FName InCVar)
{
	UMovieSceneCVarTrackRecorder* NewTrackRecorder = NewObject<UMovieSceneCVarTrackRecorder>(this);
	if (NewTrackRecorder->SetCVar(InCVar))
	{
		if (UMovieSceneCVarTrackRecorder::FCVarValueGetter* ValueGetterPtr = CVarValueGetters.Find(InCVar))
		{
			NewTrackRecorder->SetValueGetter(*ValueGetterPtr);
		}

		NewTrackRecorder->CreateTrack(nullptr, nullptr, &InTargetMovieScene, nullptr, FGuid());
		TrackRecorders.Add(NewTrackRecorder);
		return NewTrackRecorder;
	}
	return nullptr;
}
