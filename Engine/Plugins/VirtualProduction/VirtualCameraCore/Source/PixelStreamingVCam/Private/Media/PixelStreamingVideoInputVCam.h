// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PixelStreamingVideoInputRHI.h"

/*
 * Use this if you want to send VCam output as video input.
 */
class FPixelStreamingVideoInputVCam : public FPixelStreamingVideoInputRHI
{
public:
	PIXELSTREAMINGVCAM_API static TSharedPtr<FPixelStreamingVideoInputVCam> Create();
	PIXELSTREAMINGVCAM_API virtual ~FPixelStreamingVideoInputVCam();

	PIXELSTREAMINGVCAM_API virtual FString ToString() override;

protected:
	virtual TSharedPtr<FPixelCaptureCapturer> CreateCapturer(int32 FinalFormat, FIntPoint OutputResolution) override;
	
private:
	FPixelStreamingVideoInputVCam();
};