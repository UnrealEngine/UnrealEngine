// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tracks/ComposedSampleTrack.h"

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/////// FComposedSampleTrack
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template<>
TArray<FSampleTrackBase::ETrackType> FComposedSampleTrack<FTransform3f>::GetChildTrackTypes() const
{
	return {
		ETrackType_Vector3f,
		ETrackType_Quatf,
		ETrackType_Vector3f
	};
}

template<>
FTransform3f FComposedSampleTrack<FTransform3f>::GetValueAtTimeIndex(int32 InTimeIndex, int32& InOutSampleIndex) const
{
	check(ChildTracks.Num() == 3);

	const FSampleTrack<FVector3f>* LocationTrack = static_cast<const FSampleTrack<FVector3f>*>(ChildTracks[0].Get());
	const FSampleTrack<FQuat4f>* RotationTrack = static_cast<const FSampleTrack<FQuat4f>*>(ChildTracks[1].Get());
	const FSampleTrack<FVector3f>* ScaleTrack = static_cast<const FSampleTrack<FVector3f>*>(ChildTracks[2].Get());

	FTransform3f Result = FTransform3f::Identity;

	// todo: we need to introduce a custom sample structure which allows to store sub sample indices... int32 isn't enough
	// essentially the FSampleTrackIndex should just hold an array of sample indices - one for each track
	Result.SetLocation(LocationTrack->GetValueAtTimeIndex(InTimeIndex, InOutSampleIndex));
	Result.SetRotation(RotationTrack->GetValueAtTimeIndex(InTimeIndex, InOutSampleIndex));
	Result.SetScale3D(ScaleTrack->GetValueAtTimeIndex(InTimeIndex, InOutSampleIndex));
	return Result;
}
	
template<>
void FComposedSampleTrack<FTransform3f>::AddSample(const FTransform3f& InValue, float InTolerance)
{
	check(!FSampleTrackBase::IsReferenced());
	check(ChildTracks.Num() == 3);

	FSampleTrack<FVector3f>* LocationTrack = static_cast<FSampleTrack<FVector3f>*>(ChildTracks[0].Get());
	FSampleTrack<FQuat4f>* RotationTrack = static_cast<FSampleTrack<FQuat4f>*>(ChildTracks[1].Get());
	FSampleTrack<FVector3f>* ScaleTrack = static_cast<FSampleTrack<FVector3f>*>(ChildTracks[2].Get());

	LocationTrack->AddSample(InValue.GetLocation(), InTolerance);
	RotationTrack->AddSample(InValue.GetRotation(), InTolerance);
	ScaleTrack->AddSample(InValue.GetScale3D(), InTolerance);
}