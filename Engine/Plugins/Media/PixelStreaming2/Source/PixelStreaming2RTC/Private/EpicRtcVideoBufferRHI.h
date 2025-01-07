// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Video/Resources/VideoResourceRHI.h"

#include "epic_rtc/core/video/video_buffer.h"
#include "epic_rtc_helper/memory/ref_count_impl_helper.h"

namespace UE::PixelStreaming2
{
	class FEpicRtcVideoBufferRHI : public EpicRtcVideoBufferInterface
	{
	public:
		FEpicRtcVideoBufferRHI(TSharedPtr<FVideoResourceRHI> VideoResourceRHI)
			: VideoResourceRHI(VideoResourceRHI) 
		{
			VideoResourceRHI->SetUsing(true);
		}

		virtual ~FEpicRtcVideoBufferRHI() 
		{
			VideoResourceRHI->SetUsing(false);
		}

	public:
		// Begin EpicRtcVideoBufferInterface
		virtual void* GetData() override
		{
			unimplemented();
			return nullptr;
		}

		virtual EpicRtcPixelFormat GetFormat() override
		{
			return EpicRtcPixelFormat::Native;
		}

		virtual int GetWidth() override
		{
			return VideoResourceRHI->GetDescriptor().Width;
		}

		virtual int GetHeight() override
		{
			return VideoResourceRHI->GetDescriptor().Height;
		}
		// End EpicRtcVideoBufferInterface

		TSharedPtr<FVideoResourceRHI> GetVideoResource() { return VideoResourceRHI; }

	public:
		// Begin EpicRtcRefCountInterface
		EPICRTC_REFCOUNT_INTERFACE_IN_PLACE
		// End EpicRtcRefCountInterface

	private:
		TSharedPtr<FVideoResourceRHI> VideoResourceRHI;
	};
} // namespace UE::PixelStreaming2