// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PixelCaptureCapturer.h"
#include "RHI.h"
#include "RHIGPUReadback.h"

/**
 * A basic capturer that will capture RHI texture frames to I420 buffers
 * utilizing cpu functions. Involves CPU readback of GPU textures and processing
 * of that readback data. Input: FPixelCaptureInputFrameRHI Output:
 * FPixelCaptureOutputFrameI420
 */
class PIXELCAPTURE_API FPixelCaptureCapturerRHIToI420CPU : public FPixelCaptureCapturer, public TSharedFromThis<FPixelCaptureCapturerRHIToI420CPU>
{
public:
	static TSharedPtr<FPixelCaptureCapturerRHIToI420CPU> Create(FPixelCaptureCapturerConfig Config = {});

	UE_DEPRECATED(5.7, "Create taking a scale has been deprecated. Please use Create that takes an FPixelCaptureCapturerConfig instead")
	static TSharedPtr<FPixelCaptureCapturerRHIToI420CPU> Create(float InScale) { return nullptr; }

	virtual ~FPixelCaptureCapturerRHIToI420CPU();

protected:
	virtual FString					  GetCapturerName() const override { return "RHIToI420CPU"; }
	virtual void					  Initialize(int32 InputWidth, int32 InputHeight) override;
	virtual IPixelCaptureOutputFrame* CreateOutputBuffer(int32 InputWidth, int32 InputHeight) override;
	virtual void					  BeginProcess(const IPixelCaptureInputFrame& InputFrame, TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer) override;

private:
	FTextureRHIRef StagingTexture;

	FPixelCaptureCapturerRHIToI420CPU(FPixelCaptureCapturerConfig& Config);

#if 1
	TSharedPtr<FRHIGPUTextureReadback> TextureReader;
	void							   OnRHIStageComplete(TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer);
	void							   CheckComplete(TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer);
#else
	FTextureRHIRef ReadbackTexture;
#endif
};
