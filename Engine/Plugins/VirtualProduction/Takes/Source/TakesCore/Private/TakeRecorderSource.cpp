// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TakeRecorderSource.h"
#include "Styling/SlateIconFinder.h"
#include "MovieSceneSequenceID.h"
#include "TakeRecorderSources.h"
#include "Trace/TakeSourcesTracing.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderSource)

UTakeRecorderSource::UTakeRecorderSource(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
	,bEnabled(true)
	,TakeNumber(0)
{
	TrackTint = FColor(127, 127, 127);
}

#if WITH_EDITOR
void UTakeRecorderSource::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	UTakeRecorderSources::OnSourceModified().Broadcast(this);
}
#endif

bool UTakeRecorderSource::OverwriteExistingTrackData() const
{
	return true;
}

const FSlateBrush* UTakeRecorderSource::GetDisplayIconImpl() const
{
	return FSlateIconFinder::FindCustomIconBrushForClass(GetClass(), TEXT("ClassThumbnail"));
}

TArray<UTakeRecorderSource*> UTakeRecorderSource::PreRecording(ULevelSequence* InSequence, FMovieSceneSequenceID InSequenceID, ULevelSequence* InRootSequence, FManifestSerializer* InManifestSerializer)
{
	return TArray<UTakeRecorderSource*>();
}

bool UTakeRecorderSource::IsPaused() const
{
	// Checked first as this runs for every source on every recording tick, and almost always finds the source not paused.
	if (PausedRecordingSerial == 0)
	{
		return false;
	}

	// A pause only counts for the recording it was made in. The serial moves on once that recording has finished stopping every source,
	// so a source still paused when the take stopped sees itself as paused in its own StopRecording, PostRecording and FinalizeRecording.
	const UTakeRecorderSources* OwningSources = GetTypedOuter<UTakeRecorderSources>();
	return OwningSources && OwningSources->GetRecordingSerial() == PausedRecordingSerial;
}

bool UTakeRecorderSource::PauseRecording()
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderSource::PauseRecording);
	if (IsPaused())
	{
		return true;
	}

	// A disabled source is not part of the take, so there is nothing of it to pause.
	if (!CanBePaused() || !bEnabled)
	{
		return false;
	}

	// Only a running take can be paused. Before the take's StartRecording the track recorders have not been positioned yet, and after
	// StopRecording there is nothing left to pause. Whether this particular source has started is for PauseRecordingImpl to decide.
	const UTakeRecorderSources* OwningSources = GetTypedOuter<UTakeRecorderSources>();
	if (!OwningSources || !OwningSources->IsRecording())
	{
		return false;
	}

	if (!PauseRecordingImpl())
	{
		return false;
	}

	PausedRecordingSerial = OwningSources->GetRecordingSerial();
	return true;
}

bool UTakeRecorderSource::ResumeRecording()
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderSource::ResumeRecording);
	// We do not check pausability or whether the source is enabled here, so that a change to either after it was paused cannot
	// leave it stuck in a paused state. We therefore simply check the paused state.
	if (!IsPaused())
	{
		// Also drops a pause left over from an earlier take, which IsPaused already ignores.
		PausedRecordingSerial = 0;
		return true;
	}

	// Nothing can be resumed while not recording. The pause is kept and ends when the serial moves on.
	const UTakeRecorderSources* OwningSources = GetTypedOuter<UTakeRecorderSources>();
	if (!OwningSources || !OwningSources->IsRecording())
	{
		return false;
	}

	if (!ResumeRecordingImpl())
	{
		return false;
	}

	PausedRecordingSerial = 0;
	return true;
}
