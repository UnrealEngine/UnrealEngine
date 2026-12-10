// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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