// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PixelCaptureCapturer.h"
#include "RHI.h"

/**
 * A basic capturer that will copy RHI texture frames.
 * Input: FPixelCaptureInputFrameRHI
 * Output: FPixelCaptureOutputFrameRHI
 */
class PIXELCAPTURE_API FPixelCaptureCapturerRHI : public FPixelCaptureCapturer, public TSharedFromThis<FPixelCaptureCapturerRHI>
{
public:
	/**
	 * Creates a new Capturer capturing the input frame at the given resolution.
	 */
	static TSharedPtr<FPixelCaptureCapturerRHI> Create(FIntPoint InOutputResolution);

	UE_DEPRECATED(5.7, "Create taking a scale has been deprecated. Please use Create that takes an FIntPoint resolution")
	static TSharedPtr<FPixelCaptureCapturerRHI> Create(float InScale) { return nullptr; }

	virtual ~FPixelCaptureCapturerRHI() = default;

protected:
	virtual FString					  GetCapturerName() const override { return "RHI Copy"; }
	virtual IPixelCaptureOutputFrame* CreateOutputBuffer(int32 InputWidth, int32 InputHeight) override;
	virtual void					  BeginProcess(const IPixelCaptureInputFrame& InputFrame, TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer) override;

private:
	FIntPoint OutputResolution;

	ERHIInterfaceType RHIType;

	FPixelCaptureCapturerRHI(FIntPoint InOutputResolution);
	void CheckComplete(TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer, FGPUFenceRHIRef Fence);
	void OnRHIStageComplete(TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer);
};
