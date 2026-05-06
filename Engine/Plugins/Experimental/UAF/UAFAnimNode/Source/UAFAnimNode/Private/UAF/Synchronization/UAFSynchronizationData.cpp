// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Synchronization/UAFSynchronizationData.h"

#include "Animation/AnimSequence.h"

namespace UE::UAF
{
	
float FUAFPhaseTrack::FindPhaseForTime(float Time, FUAFPhaseTrackCache& Cache) const
{
	int32 Index = FindIndexForTime(Time, Cache.LastMarkerIndex);
	
	if (Index != INDEX_NONE)
	{
		const FUAFPhaseTrackPoint& Point1 = Points[Index];
		const FUAFPhaseTrackPoint& Point2 = Points[Index + 1];
		
		Cache.LastMarkerIndex = Index;
		float Phase = FMath::Lerp(Point1.Phase, Point2.Phase, (Time - Point1.Time) / (Point2.Time - Point1.Time));
		return Phase;
	}
	
	return 0.0f;
}

float FUAFPhaseTrack::GetPhaseVelocity(float CurrentTime, float DeltaTime, FUAFPhaseTrackCache& Cache) const
{
	int32 Index = FindIndexForTime(CurrentTime, Cache.LastMarkerIndex);
	
	if (Index != INDEX_NONE)
	{
		const FUAFPhaseTrackPoint& Point1 = Points[Index];
		const FUAFPhaseTrackPoint& Point2 = Points[Index + 1];
			
		Cache.LastMarkerIndex = Index;
		
		float CurrentPhase = FMath::Lerp(Point1.Phase, Point2.Phase, (CurrentTime - Point1.Time) / (Point2.Time - Point1.Time));
		
		float NextTime = CurrentTime + DeltaTime;
		float Duration = Points.Last().Time;
		uint32 NextStartIndex = Cache.LastMarkerIndex;
		
		if (NextTime > Duration)
		{
			// We have stepped past the end of the animation, loop time and phase, and set the search start index to 0
			// todo: this is assuming the animation is looping... for non looping animations we should just base phase velocity on the last two sample points
			NextTime = NextTime - Duration; 
			CurrentPhase = CurrentPhase - (Points.Last().Phase - Points[0].Phase);
			NextStartIndex = 0;
		}
		
		int32 NextIndex = FindIndexForTime(NextTime, NextStartIndex);
		
		if (NextIndex != INDEX_NONE)
		{
			const FUAFPhaseTrackPoint& Point3 = Points[NextIndex];
			const FUAFPhaseTrackPoint& Point4 = Points[NextIndex + 1];
			float NextPhase = FMath::Lerp(Point3.Phase, Point4.Phase, (NextTime - Point3.Time) / (Point4.Time - Point3.Time));
		
			return (NextPhase - CurrentPhase) / DeltaTime;
		}
	}
	
	return 1.0f;
}

float FUAFPhaseTrack::FindNextTimeForPhase(float Phase, FUAFPhaseTrackCache& Cache) const
{
	float TargetPhase = Phase;
	int32 Index = FindNextIndexForPhase(Phase, Cache.LastMarkerIndex, TargetPhase); // probably get rid of this wrapper
	
	if (Index != INDEX_NONE)
	{
		const FUAFPhaseTrackPoint& Point1 = Points[Index];
		const FUAFPhaseTrackPoint& Point2 = Points[Index + 1];
		
		Cache.LastMarkerIndex = Index;
		return FMath::Lerp(Point1.Time, Point2.Time, (TargetPhase - Point1.Phase) / (Point2.Phase - Point1.Phase));
	}
	
	return 0.0f;
}

// Search for the index of the Point just before Time, where the following Point is after Time
// Assumes that point will be found near StartIndex, and does a linear search either forwards or backwards from there
// We could have another version optimized for uncached lookups that does a binary search instead
int32 FUAFPhaseTrack::FindIndexForTime(float Time, uint32 StartIndex) const
{
	uint32 NumPoints = Points.Num();
	if (ensure(NumPoints > 1))
	{
		if (StartIndex >= NumPoints)
		{
			StartIndex = 0;
		}
		
		uint32 Index = StartIndex;
		if (Points[Index].Time < Time )
		{
			// search forwards from Start Index
			for (; Index < NumPoints-1; Index++)
			{
				uint32 NextIndex = Index + 1;
				// This check already includes implicitly a check like "if (Points[Index.Time] < Time)"
				// because we would have returned last time through the loop if that were false
				if (Points[NextIndex].Time >= Time)
				{
					return Index;
				}
			}		
		}
		else
		{
			// search backwards from Start Index
			for (; Index > 1; Index--)
			{
				uint32 NextIndex = Index - 1;
				// This check already includes implicitly a check like "if (Points[Index.Time] >= Time)"
				// because we would have returned last time through the loop if that were false
				if (Points[NextIndex].Time < Time)
				{
					return Index;
				}
			}		
		}
	}
	
	return INDEX_NONE;
}

int32 FUAFPhaseTrack::FindIndexForAbsolutePhase(float Phase, uint32 StartIndex) const
{
	uint32 NumPoints = Points.Num();
	if (ensure(NumPoints > 1))
	{
		if (StartIndex >= NumPoints)
		{
			StartIndex = 0;
		}
		
		uint32 Index = StartIndex;
		if (Points[Index].Phase < Phase )
		{
			// search forwards from Start Index
			for (; Index < NumPoints-1; Index++)
			{
				uint32 NextIndex = Index + 1;
				// This check already includes implicitly a check like "if (Points[Index.Time] < Time)"
				// because we would have returned last time through the loop if that were false
				if (Points[NextIndex].Phase >= Phase)
				{
					return Index;
				}
			}		
		}
		else
		{
			// search backwards from Start Index
			for (; Index > 1; Index--)
			{
				uint32 NextIndex = Index - 1;
				// This check already includes implicitly a check like "if (Points[Index.Time] >= Time)"
				// because we would have returned last time through the loop if that were false
				if (Points[NextIndex].Phase < Phase)
				{
					return Index;
				}
			}		
		}
	}
	
	return INDEX_NONE;
}
	
// Forwards playback direction search (todo: backwards playback version)
int32 FUAFPhaseTrack::FindNextIndexForPhase(float Phase, uint32 StartIndex, float& TargetPhase) const
{
	uint32 NumPoints = Points.Num();
	if (ensure(NumPoints > 1))
	{
		if (StartIndex >= NumPoints)
		{
			StartIndex = 0;
		}
		
		uint32 Index = StartIndex;
		
		float TargetFractionalPhase = FMath::Fractional(Phase);
		
		float CurrentPhase = Points[Index].Phase;
		float CurrentFractionalPhase = FMath::Fractional(CurrentPhase);
		float CurrentIntegerPhase = CurrentPhase - CurrentFractionalPhase;
		
		// take the fractional part of the target phase, and add it to the integer part of the starting sample's phase.
		TargetPhase = CurrentIntegerPhase + TargetFractionalPhase;
		if (TargetPhase < CurrentPhase)
		{
			// Add one if it comes out below the current phase (if the fractional part of Phase was smaller than the fractional part of Phase)
			TargetPhase +=1; // todo: positive playback direction assumption
		}
		
		// if the target phase we computed is larger than the maximum phase in our data, then strip the integer part out, we will loop around to the start
		if (TargetPhase > Points.Last().Phase)
		{
			TargetPhase = TargetFractionalPhase;
			Index = 0; // wrap around starting search index, so we start from the beginning (otherwise FindIndexForAbsolutePhase will search backwards from the end)
		}
			
		return FindIndexForAbsolutePhase(TargetPhase, Index);
	}
	
	return INDEX_NONE;
}


#if WITH_EDITORONLY_DATA
	
		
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

void UUAFSynchronizationData::BuildSyncData(UUAFSynchronizationSettings* Settings)
{
	
	UAnimSequence* Sequence = Cast<UAnimSequence>(GetOuter());

	if (!ensure(Sequence && Settings))
	{
		return;
	}

	TArray<FUAFPhaseTypeDescription*> PhaseTypes;

	// find which Phase Types exist in this sequence based on marker names
	for (FName& MarkerName : Sequence->UniqueMarkerNames)
	{
		for (FUAFPhaseTypeDescription& PhaseTypeDescription : Settings->PhaseTypeDescriptions)
		{
			if (PhaseTypeDescription.Markers.Contains(MarkerName))
			{
				PhaseTypes.AddUnique(&PhaseTypeDescription);
			}
		}
	}

	PhaseTracks.Reserve(PhaseTypes.Num());

	// Create sync data for each Phase Type found in this Sequence
	for (FUAFPhaseTypeDescription* PhaseType : PhaseTypes)
	{
		PhaseTracks.AddDefaulted();
		FUAFPhaseTrack& PhaseTrack = PhaseTracks.Last();
	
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
				const FUAFPhaseTrackPoint& FirstPoint = PhaseTrack.Points[0];
				const FUAFPhaseTrackPoint& LastPoint = PhaseTrack.Points.Last();
			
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