// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPixelCaptureCapturerSource.h"
#include "PixelCaptureCapturerMultiFormat.h"
#include "VideoProducer.h"

namespace UE::PixelStreaming2
{
	/**
	 * The start of PixelCapture pipeline. Frames enter the system when `OnFrameCaptured` is called.
	 * This class creates the underlying PixelCapture `FPixelCaptureCapturer` that handles frame capture when `RequestFormat` is called.
	 */
	class PIXELSTREAMING2_API FVideoCapturer : public IPixelCaptureCapturerSource, public TSharedFromThis<FVideoCapturer>
	{
	public:
		static TSharedPtr<FVideoCapturer> Create(TSharedPtr<FVideoProducer> VideoProducer = nullptr, bool bIsSRGB = false);
		virtual ~FVideoCapturer();

		// Begin IPixelCaptureCapturerSource Interface
		virtual TSharedPtr<FPixelCaptureCapturer> CreateCapturer(int32 FinalFormat, FIntPoint OutputResolution) override;
		// End IPixelCaptureCapturerSource Interface

		bool IsReady() const { return bReady; }

		void SetVideoProducer(TSharedPtr<FVideoProducer> InVideoProducer);

		TSharedPtr<FVideoProducer> GetVideoProducer() { return VideoProducer; }

		TSharedPtr<IPixelCaptureOutputFrame> WaitForFormat(int32 Format, TOptional<FIntPoint> Resolution = TOptional<FIntPoint>(), uint32 MaxWaitTime = 5000);

		TSharedPtr<IPixelCaptureOutputFrame> RequestFormat(int32 Format, TOptional<FIntPoint> Resolution = TOptional<FIntPoint>());

		void ResetFrameCapturer();

		void OnFrame(const IPixelCaptureInputFrame& InputFrame);

		/**
		 * This is broadcast each time a frame exits the adapt process. Used to synchronize framerates with input rates.
		 * This should be called once per frame taking into consideration all the target formats and layers within the frame.
		 */
		DECLARE_MULTICAST_DELEGATE(FOnFrameCaptured);
		FOnFrameCaptured OnFrameCaptured;

		/**
		 * Each time the frame capturer is created. This could be triggered by a multitude of situations such as cvar changes, frame
		 * resizes, etc
		 */
		DECLARE_MULTICAST_DELEGATE(FOnFrameCapturerCreated);
		FOnFrameCapturerCreated OnFrameCapturerCreated;

	protected:
		FVideoCapturer(TSharedPtr<FVideoProducer> VideoProducer, bool bIsSRGB);

		int32 LastFrameWidth = -1;
		int32 LastFrameHeight = -1;
		int32 LastFrameType = -1;
		bool  bReady = false;
		bool  bIsSRGB = false;

		TSharedPtr<FVideoProducer>					 VideoProducer;
		TSharedPtr<FPixelCaptureCapturerMultiFormat> FrameCapturer;
		FDelegateHandle								 CaptureCompleteHandle;
		FDelegateHandle								 FramePushedHandle;

		FDelegateHandle SimulcastEnabledChangedHandle;
		FDelegateHandle CaptureUseFenceChangedHandle;
		FDelegateHandle UseMediaCaptureChangedHandle;

		void CreateFrameCapturer();
		void OnSimulcastEnabledChanged(IConsoleVariable* Var);
		void OnCaptureUseFenceChanged(IConsoleVariable* Var);
		void OnUseMediaCaptureChanged(IConsoleVariable* Var);
		void OnCaptureComplete();
	};

} // namespace UE::PixelStreaming2
