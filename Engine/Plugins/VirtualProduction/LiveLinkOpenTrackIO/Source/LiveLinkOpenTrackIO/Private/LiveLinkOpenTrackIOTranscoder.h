// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkOpenTrackIOTypes.h"

#include "LiveLinkTypes.h"

#include "Containers/Map.h"
#include "Misc/Optional.h"

struct FSubjectAndFrameDataTuple
{
	FName SubjectName;
	FLiveLinkFrameDataStruct FrameData;
};

struct FLiveLinkOpenTrackIOCache
{
	TMap<FName, FLiveLinkOpenTrackIOStaticCamera> StaticCameras;
	TMap<FName, FLiveLinkOpenTrackIOStaticLens>   StaticLenses;

	FName GetSubjectNameFromData(const FLiveLinkOpenTrackIOData& Data);
	
	/**
	 * Attempt to add this camera to our cache. If the camera does not exist or the is the same make / model but different values then the static
	 * struct is returned.
	 */
	TOptional<FLiveLinkStaticDataStruct> TryAddCamera(const FLiveLinkOpenTrackIOData& StaticData);

	/**
	 * Attempt to read the per-frame data for the given OpenTrackIO sample. If valid data is present then a constructed frame data will be provided
	 * for each subject in the cache.
	 */
	TArray<FSubjectAndFrameDataTuple> TryReadFrameData(const FLiveLinkOpenTrackIOData& Data);
	
};
