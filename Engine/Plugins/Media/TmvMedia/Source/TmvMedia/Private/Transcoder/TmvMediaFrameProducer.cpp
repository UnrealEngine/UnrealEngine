// Copyright Epic Games, Inc. All Rights Reserved.

#include "Transcoder/TmvMediaFrameProducer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TmvMediaFrameProducer)

FTmvMediaFrameProducerTrackInfo UTmvMediaFrameProducer::GetVideoTrackInfo()	const
{
	FScopeLock lock(&TrackInfoLock);
	return 	VideoTrackInfo;
}

void UTmvMediaFrameProducer::SetVideoTrackInfo(const FTmvMediaFrameProducerTrackInfo& InVideoTrackInfo)
{
	FScopeLock lock(&TrackInfoLock);
	VideoTrackInfo = InVideoTrackInfo;
}
