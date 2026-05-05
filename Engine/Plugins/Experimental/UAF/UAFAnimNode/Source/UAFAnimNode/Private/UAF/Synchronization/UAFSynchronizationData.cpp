// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Synchronization/UAFSynchronizationData.h"

#include "Animation/AnimSequence.h"

namespace UE::UAF
{
	
float WrappedLerp(float InLeftPhase, float InRightPhase, float Alpha)
{
	// only call this function for wrapped interpolation
	ensure(InRightPhase < InLeftPhase);
	const float LeftPhase = InLeftPhase;
	// not sure the best math here...
	//    if the last marker is phase=2.5, and the first one is phase = 0, we want to make the right phase 3.0
	//    if last marker is phase = 2.0, and first marker is 0.5, we want to make it 2.5
	float RightPhase = InRightPhase + FMath::TruncToFloat(LeftPhase);
	if (RightPhase < LeftPhase)
	{
		RightPhase += 1;
	}
	
	return FMath::Lerp(LeftPhase, RightPhase, Alpha);
}

#if WITH_EDITORONLY_DATA
void UUAFSynchronizationData::BuildSyncData(UUAFSynchronizationSettings* Settings)
{
	
	UAnimSequence* Sequence = Cast<UAnimSequence>(GetOuter());

	if (!ensure(Sequence && Settings))
	{
		return;
	}

	TArray<FPhaseTypeDescription*> PhaseTypes;

	// find which Phase Types exist in this sequence based on marker names
	for (FName& MarkerName : Sequence->UniqueMarkerNames)
	{
		for (FPhaseTypeDescription& PhaseTypeDescription : Settings->PhaseTypeDescriptions)
		{
			if (PhaseTypeDescription.Markers.Contains(MarkerName))
			{
				PhaseTypes.AddUnique(&PhaseTypeDescription);
			}
		}
	}

	PhaseTracks.Reserve(PhaseTypes.Num());

	// Create sync data for each Phase Type found in this Sequence
	for (FPhaseTypeDescription* PhaseType : PhaseTypes)
	{
		PhaseTracks.AddDefaulted();
		FPhaseTrack& PhaseTrack = PhaseTracks.Last();
	
		PhaseTrack.PhaseId = PhaseType->PhaseId;
	
		bool bPrevPhaseValid = false;
		float PrevPhase = 0;
	
		for (FAnimSyncMarker& AuthoredMarker : Sequence->AuthoredSyncMarkers)
		{
			if (const FUAFCanonicalPhaseMarker* CanonicalMarker = PhaseType->Markers.FindByKey(AuthoredMarker.MarkerName))
			{
				float Phase = CanonicalMarker->Phase;
				if (bPrevPhaseValid)
				{
					while (Phase < PrevPhase)
					{
						// Phase is always increasing
						// if we've gone down to a sync marker with lower phase, then we've looped, add an integer that makes us greater than PrevPhase
						Phase += 1.0;
					}
				}
			
				PrevPhase = Phase;
				bPrevPhaseValid = true;
			
				PhaseTrack.Points.Add({ AuthoredMarker.Time, Phase, CanonicalMarker->MarkerName });
			}
		}
	
		if (Sequence->bLoop && PhaseTrack.Points.Num() >= 2)
		{
			// for looping sequences interpolate a start/end phase marker based on the last/first markers.
		
			if (PhaseTrack.Points[0].Time > 0)
			{
				const FPhaseTrackPoint& FirstPoint = PhaseTrack.Points[0];
				const FPhaseTrackPoint& LastPoint = PhaseTrack.Points.Last();
			
				float Duration = Sequence->GetPlayLength();
				const float SegmentLength = Duration - LastPoint.Time + FirstPoint.Time;

				float EndPhase = WrappedLerp(LastPoint.Phase, FirstPoint.Phase, (Duration - LastPoint.Time) / SegmentLength);
			
				PhaseTrack.Points.Add({Duration, EndPhase, FName("End")});
				PhaseTrack.Points.Insert({0, FMath::Fractional(EndPhase), FName("Start")}, 0);
			}
		}
	
		// for non-looping sequences, leave those areas with undefined phase for now.
		// options there are to extrapolate phase (continue at the same phase velocity as the first/last segment, or allow placing sync markers outside of the sequence time
	}
}
#endif
	
}