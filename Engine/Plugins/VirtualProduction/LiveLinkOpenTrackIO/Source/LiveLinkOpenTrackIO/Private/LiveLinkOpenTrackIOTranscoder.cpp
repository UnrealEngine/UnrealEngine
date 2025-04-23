// Copyright Epic Games, Inc. All Rights Reserved.
// 
#include "LiveLinkOpenTrackIOTranscoder.h"

#include "Misc/QualifiedFrameTime.h"
#include "Roles/LiveLinkCameraTypes.h"
#include "LiveLinkLensTypes.h"
#include "Roles/LiveLinkCameraTypes.h"
#include "Misc/App.h"

template<typename T>
bool AddStaticData(FName SourceId, const T& Item, TMap<FName, T>& Container)
{
	if (!Item.IsValid())
	{
		return false;
	}
	
	T& FoundItem = Container.FindOrAdd(SourceId);
	if (FoundItem != Item)
	{
		FoundItem = Item;
		return true;
	}
	FoundItem.UpdateStaticData(Item);

	return false;
}


FName FLiveLinkOpenTrackIOCache::GetSubjectNameFromData(const FLiveLinkOpenTrackIOData& InData)
{	
	if (InData.Static.Camera.IsValid())
	{
		return UE::OpenTrackIO::ConvertTypeToFName(InData.Static.Camera, FString::FromInt(InData.SourceNumber));
	}

	return DefaultSubjectName;
}

TOptional<FLiveLinkStaticDataStruct> FLiveLinkOpenTrackIOCache::TryAddCamera(const FLiveLinkOpenTrackIOData& Data)
{
	const FName SourceId = FName(Data.SourceId);

	const bool bIsNewStatic =
		   AddStaticData(SourceId, Data.Static.Lens, StaticLenses)
		|| AddStaticData(SourceId, Data.Static.Camera, StaticCameras);

	if (!bIsNewStatic)
	{
		return {}; 
	}

	return MakeStaticData(Data);
}

FLiveLinkStaticDataStruct FLiveLinkOpenTrackIOCache::MakeStaticData(const FLiveLinkOpenTrackIOData& Data)
{
	/** Lens class inherits from the camera data so we use that as our base for the static struct. */
	FLiveLinkStaticDataStruct StaticDataStruct(FLiveLinkLensStaticData::StaticStruct());
	FLiveLinkLensStaticData& LensData = *StaticDataStruct.Cast<FLiveLinkLensStaticData>();

	LensData.bIsFocalLengthSupported = true;
	LensData.bIsApertureSupported = true;
	LensData.bIsFocusDistanceSupported = true;
	LensData.bIsDynamicFilmbackSupported = true;

	LensData.FilmBackHeight = Data.Static.Camera.ActiveSensorPhysicalDimensions.Height;
	LensData.FilmBackWidth = Data.Static.Camera.ActiveSensorPhysicalDimensions.Width;

	/** OpenTrackIO only allows for spherical models right now. */
	LensData.LensModel = FName(TEXT("Spherical"));

	return StaticDataStruct;
}


TArray<FSubjectAndFrameDataTuple> FLiveLinkOpenTrackIOCache::TryReadFrameData(const FLiveLinkOpenTrackIOData& Data)
{
	TArray<FSubjectAndFrameDataTuple> Result;
	
	/** Compute the final transform by concatentating the transforms in the frame data. */
	FTransform FinalTransform; 
	for (const FLiveLinkOpenTrackIOTransform& Transform : Data.Transforms)
	{
		FinalTransform *= Transform.ToUnrealTransform();
	}

	// Apply entrance pupil offset as a final transform in the forward direction.
	{
		const FLiveLinkOpenTrackIO_XYZ EntrancePupilAsXYZ(0, Data.Lens.EntrancePupilOffset, 0);

		const FTransform PupilOffset(
			FQuat::Identity,
			EntrancePupilAsXYZ.ToUnrealTranslation(),
			FVector(1, 1, 1)
		);

		FinalTransform *= PupilOffset;
	}

	FQualifiedFrameTime SampleTC;
	if (Data.Timing.IsDefault())
	{
		const TOptional<FQualifiedFrameTime> CurrentFrameTime = FApp::GetCurrentFrameTime();
		if (CurrentFrameTime)
		{
			SampleTC = *CurrentFrameTime;
		}
	}
	else
	{
		SampleTC = Data.Timing.Timecode.GetQualifiedFrameTime();
	}

	double WorldTime = FPlatformTime::Seconds();

	const FName SourceId = FName(Data.SourceId);
	const FLiveLinkOpenTrackIOStaticCamera* Camera = StaticCameras.Find(SourceId);
	const FLiveLinkOpenTrackIOStaticLens* Lens = StaticLenses.Find(SourceId);
		
	FLiveLinkFrameDataStruct FrameDataStruct = FLiveLinkFrameDataStruct(FLiveLinkLensFrameData::StaticStruct());
	FLiveLinkLensFrameData& CameraAndLensData = *FrameDataStruct.Cast<FLiveLinkLensFrameData>();

	CameraAndLensData.Transform = FinalTransform;
	CameraAndLensData.MetaData.SceneTime = SampleTC;
	CameraAndLensData.WorldTime = WorldTime;

	CameraAndLensData.FocusDistance = Data.Lens.FocusDistance;
	CameraAndLensData.Aperture = Data.Lens.FStop;
	CameraAndLensData.FocalLength = Data.Lens.PinholeFocalLength;

	if (Camera)
	{
		CameraAndLensData.FilmBackHeight = Camera->ActiveSensorPhysicalDimensions.Height;
		CameraAndLensData.FilmBackWidth = Camera->ActiveSensorPhysicalDimensions.Width;
	}
		
	if (Lens)
	{
		CameraAndLensData.PrincipalPoint = Data.Lens.DistortionOffset.AsVector();
	}

	FName SubjectName = GetSubjectNameFromData(Data);

	// Note that although we are only adding frame data for a single subject. This function returns an array to
	// support sending frame data for other parts of the OpenTrackIO spec.
	// 
	Result.Add({SubjectName, MoveTemp(FrameDataStruct)});

	return Result;
}
