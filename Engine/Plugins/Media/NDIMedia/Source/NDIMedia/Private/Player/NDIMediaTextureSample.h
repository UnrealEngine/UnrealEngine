// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MediaIOCoreTextureSampleBase.h"

class FNDIMediaTextureSampleConverter;
struct NDIlib_video_frame_v2_t;

/**
 * Implements a media texture sample for NDIMedia.
 */
class FNDIMediaTextureSample : public FMediaIOCoreTextureSampleBase
{
	using Super = FMediaIOCoreTextureSampleBase;

public:
	//~ Begin IMediaTextureSample
#if WITH_ENGINE
	virtual IMediaTextureSampleConverter* GetMediaTextureSampleConverter() override;
#endif
	//~ End IMediaTextureSample

	//~ Begin FMediaIOCoreTextureSampleBase
	void CopyConfiguration(const TSharedPtr<FMediaIOCoreTextureSampleBase>& SourceSample) override;
	virtual void FreeSample() override;
	//~ End FMediaIOCoreTextureSampleBase

	/**
	 * Initialize the sample.
	 * 
	 * @param InVideoFrame Received Video frame data from NDI.
	 * @param InSourceColorSettings Information about the texture color encoding and color space.
	 * @param InTime Current playback time of the sample.
	 * @return true if the sample was correctly initialized, false otherwise.
	 */
	bool Initialize(const NDIlib_video_frame_v2_t& InVideoFrame, TSharedPtr<FNativeMediaSourceColorSettings, ESPMode::ThreadSafe> InSourceColorSettings, const FTimespan& InTime, const TOptional<FTimecode>& InTimecode);

	/** Progressive vs Interlaced. */
	bool bIsProgressive = true;

	/** If interlaced, which field. */
	int32 FieldIndex = 0;

	/** Needs a custom conversion. */
	bool bIsCustomFormat = false;

	/** Custom converter. */
	TSharedPtr<FNDIMediaTextureSampleConverter> CustomConverter;
};
