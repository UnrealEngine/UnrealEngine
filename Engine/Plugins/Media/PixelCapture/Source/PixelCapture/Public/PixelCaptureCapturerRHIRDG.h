// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PixelCaptureCapturer.h"
#include "RHI.h"

/**
 * A basic capturer that will copy RHI texture frames.
 * Input: FPixelCaptureInputFrameRHI
 * Output: FPixelCaptureOutputFrameRHI
 */
class PIXELCAPTURE_API FPixelCaptureCapturerRHIRDG : public FPixelCaptureCapturer, public TSharedFromThis<FPixelCaptureCapturerRHIRDG>
{
public:
	static TSharedPtr<FPixelCaptureCapturerRHIRDG> Create(FPixelCaptureCapturerConfig Config = {});

	UE_DEPRECATED(5.7, "Create taking a scale has been deprecated. Please use Create that takes an FPixelCaptureCapturerConfig instead")
	static TSharedPtr<FPixelCaptureCapturerRHIRDG> Create(float InScale) { return nullptr; }

	virtual ~FPixelCaptureCapturerRHIRDG() = default;

protected:
	virtual FString					  GetCapturerName() const override { return "RHI RDG Copy"; }
	virtual IPixelCaptureOutputFrame* CreateOutputBuffer(int32 InputWidth, int32 InputHeight) override;
	virtual void					  BeginProcess(const IPixelCaptureInputFrame& InputFrame, TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer) override;

private:
	FPixelCaptureCapturerRHIRDG(FPixelCaptureCapturerConfig& Config);
	void CheckComplete();
	void OnRHIStageComplete(TSharedPtr<IPixelCaptureOutputFrame> OutputBuffer);
};
