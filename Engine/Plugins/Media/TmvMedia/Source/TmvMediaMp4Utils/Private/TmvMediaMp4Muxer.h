// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Encoder/ITmvMediaMuxer.h"
#include "MP4Muxer.h"

namespace UE::TmvMedia
{

/**
 * MP4 container muxer implementation.
 * Wraps IMP4RawMuxer from the MP4Muxer module.
 */
class FTmvMediaMp4Muxer : public ITmvMediaMuxer
{
public:
	FTmvMediaMp4Muxer() = default;
	virtual ~FTmvMediaMp4Muxer() override;

	// ITmvMediaMuxer interface
	virtual ETmvMediaContainerResult Configure(const FTmvMediaMuxerConfig& InConfig) override;
	virtual int32 AddTrack(const FTmvMediaMuxerTrackConfig& InTrackConfig) override;
	virtual ETmvMediaContainerResult Start(FSampleRequestDelegate InSampleRequestDelegate, FStatusDelegate InStatusDelegate) override;
	virtual ETmvMediaContainerResult AddSample(int32 InTrackIndex, const FTmvMediaMuxerSample& InSample) override;
	virtual ETmvMediaContainerResult Finalize() override;
	virtual FString GetLastError() const override;

private:
	/** The underlying MP4 raw muxer. */
	TSharedPtr<IMP4RawMuxer, ESPMode::ThreadSafe> Mp4Muxer;

	/** Last error message. */
	FString LastError;
};

} // namespace UE::TmvMedia
