// Copyright Epic Games, Inc. All Rights Reserved.
// 
#include "LiveLinkOpenTrackIOTranscoder.h"

#include "LiveLinkLensTypes.h"
#include "LiveLinkOpenTrackIOConversions.h"
#include "Misc/App.h"
#include "Misc/QualifiedFrameTime.h"
#include "Roles/LiveLinkCameraTypes.h"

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

bool FLiveLinkOpenTrackIOCache::IsPacketInSequence(uint16 SequenceNumber, const FFrameRate& InRate) const
{
	// Initially the expected sequence number is -1, which indicates we have not received our first packet yet. 
	if (ExpectedSequenceNumber > 0 && SequenceNumber < ExpectedSequenceNumber)
	{
		// Ensure a minimum rate. Also avoids divide by zero if the external producer sends zero rate.
		constexpr double MinimumPeriod = 1.0 / 120.0;
		const double Period = static_cast<double>(InRate.Denominator) / FMath::Max(1, InRate.Numerator);
		const double SampleRateExpiry = 3 * FMath::Max(MinimumPeriod, Period);

		// We we have exceeded a timeout period then consider the sequence stream as being reset.
		// In other words, sequence numbers are sequential only.
		if ((FPlatformTime::Seconds() - LastDataReceiveTimeInSeconds) < SampleRateExpiry)
		{
			return false;
		}
	}

	return true;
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

	if (Data.Lens.PinholeFocalLength.IsSet())
	{
		LensData.bIsFocalLengthSupported = true;
	}

	if (Data.Lens.FStop.IsSet())
	{
		LensData.bIsApertureSupported = true;
	}

	if (Data.Lens.FocusDistance.IsSet())
	{
		LensData.bIsFocusDistanceSupported = true;
	}

	if (Data.Static.Camera.ActiveSensorPhysicalDimensions.Height.IsSet()
		&& Data.Static.Camera.ActiveSensorPhysicalDimensions.Width.IsSet())
	{
		LensData.bIsDynamicFilmbackSupported = true;

		LensData.FilmBackHeight = Data.Static.Camera.ActiveSensorPhysicalDimensions.Height.GetValue();
		LensData.FilmBackWidth = Data.Static.Camera.ActiveSensorPhysicalDimensions.Width.GetValue();
	}

	if (Data.Transforms.Num() > 0 || Data.Lens.EntrancePupilOffset.IsSet())
	{
		LensData.bIsLocationSupported = true;
		LensData.bIsRotationSupported = true;
		LensData.bIsScaleSupported = true;
	}

	/** OpenTrackIO only allows for spherical models right now. */
	LensData.LensModel = FName(TEXT("Spherical"));

	return StaticDataStruct;
}


TArray<FSubjectAndFrameDataTuple> FLiveLinkOpenTrackIOCache::TryReadFrameData(const FLiveLinkOpenTrackIOData& Data)
{
	using namespace LiveLinkOpenTrackIOConversions;

	TArray<FSubjectAndFrameDataTuple> Result;
	
	/** Compute the final transform by concatentating the transforms in the frame data. */
	FTransform FinalTransform; 
	for (const FLiveLinkOpenTrackIOTransform& Transform : Data.Transforms)
	{
		FinalTransform *= ToUnrealTransform(Transform);
	}

	// Apply entrance pupil offset as a final transform in the forward direction.
	if (Data.Lens.EntrancePupilOffset.IsSet())
	{
		const FLiveLinkOpenTrackIO_XYZ EntrancePupilAsXYZ(0, Data.Lens.EntrancePupilOffset.GetValue(), 0);

		const FTransform PupilOffset(
			FQuat::Identity,
			ToUnrealTranslation(EntrancePupilAsXYZ),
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

	const FName SourceId = FName(Data.SourceId);
	const FLiveLinkOpenTrackIOStaticCamera* Camera = StaticCameras.Find(SourceId);
	const FLiveLinkOpenTrackIOStaticLens* Lens = StaticLenses.Find(SourceId);
		
	FLiveLinkFrameDataStruct FrameDataStruct = FLiveLinkFrameDataStruct(FLiveLinkLensFrameData::StaticStruct());
	FLiveLinkLensFrameData& CameraAndLensData = *FrameDataStruct.Cast<FLiveLinkLensFrameData>();

	ToUnrealLens(CameraAndLensData, &Data.Lens, Camera);

	CameraAndLensData.Transform = FinalTransform;
	CameraAndLensData.MetaData.SceneTime = SampleTC;
	CameraAndLensData.WorldTime = FPlatformTime::Seconds();

	// Add any custom meta data.
	for (const FLiveLinkOpenTrackIOCustomDataField& Field : Data.Custom.LiveLinkMetaData)
	{
		CameraAndLensData.MetaData.StringMetaData.Add(FName(Field.Key), Field.Value);
	}
	
	FName SubjectName = GetSubjectNameFromData(Data);
	// Note that although we are only adding frame data for a single subject. This function returns an array to
	// support sending frame data for other parts of the OpenTrackIO spec.
	// 
	Result.Add({SubjectName, MoveTemp(FrameDataStruct)});

	return Result;
}
