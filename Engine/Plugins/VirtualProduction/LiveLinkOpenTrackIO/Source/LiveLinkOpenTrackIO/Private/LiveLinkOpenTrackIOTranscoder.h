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

	/**
	 * Check the given sequence number and return true if it is the expected number. Sequence numbers should be incrementing
	 * modulo UINT16_MAX.  This also accounts for delays in transmission based on sample rate provided by the first inbound packets.
	 */
	bool IsPacketInSequence(uint16 SequenceNumber, const FFrameRate& InRate) const;

	/**
	 * Caches the processed sequence number so that it can be compared when the next packet is received.
	 */
	void UpdateLastKnownSequenceNumber(uint16 SequenceNumber)
	{
		ExpectedSequenceNumber = SequenceNumber + 1;
		if (ExpectedSequenceNumber > UINT16_MAX)
		{
			ExpectedSequenceNumber = 1;
		}
		LastDataReceiveTimeInSeconds = FPlatformTime::Seconds();
	}
	
	/**
	 * Set sequence number 
	 */

	/** Subject name to use if it fails to make one from the data. */
	FName DefaultSubjectName;

	/** Constructs a subject name from the given data. */
	FName GetSubjectNameFromData(const FLiveLinkOpenTrackIOData& Data);
	
	/**
	 * Attempt to add this camera to our cache. If the camera does not exist or the is the same make / model but different values then the static
	 * struct is returned.
	 */
	TOptional<FLiveLinkStaticDataStruct> TryAddCamera(const FLiveLinkOpenTrackIOData& StaticData);

	/** Create Live Link static data from the OpenTrackIO data */
	FLiveLinkStaticDataStruct MakeStaticData(const FLiveLinkOpenTrackIOData& StaticData);

	/**
	 * Attempt to read the per-frame data for the given OpenTrackIO sample. If valid data is present then a constructed frame data will be provided
	 * for each subject in the cache.
	 */
	TArray<FSubjectAndFrameDataTuple> TryReadFrameData(const FLiveLinkOpenTrackIOData& Data);

private:
	/** Tracks the current sequence number for the source. */
	int32 ExpectedSequenceNumber = -1;

	/** Store the last time in FPlatformTime::Seconds() we received data from this source. */
	double LastDataReceiveTimeInSeconds = 0;
};
