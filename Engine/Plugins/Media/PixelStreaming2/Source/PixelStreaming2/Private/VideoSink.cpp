// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoSink.h"

#include "Async/Async.h"
#include "IPixelStreaming2VideoConsumer.h"
#include "PixelStreaming2Trace.h"
#include "RenderTargetPool.h"

namespace UE::PixelStreaming2
{

	FVideoSink::~FVideoSink()
	{
		FScopeLock Lock(&VideoConsumersCS);
		for (auto Iter = VideoConsumers.CreateIterator(); Iter; ++Iter)
		{
			IPixelStreaming2VideoConsumer* VideoConsumer = Iter.ElementIt->Value;
			Iter.RemoveCurrent();
			if (VideoConsumer != nullptr)
			{
				VideoConsumer->OnConsumerRemoved();
			}
		}
	}

	void FVideoSink::AddVideoConsumer(IPixelStreaming2VideoConsumer* VideoConsumer)
	{
		FScopeLock Lock(&VideoConsumersCS);
		bool	   bAlreadyInSet = false;
		VideoConsumers.Add(VideoConsumer, &bAlreadyInSet);
		if (!bAlreadyInSet)
		{
			VideoConsumer->OnConsumerAdded();
		}
	}

	void FVideoSink::RemoveVideoConsumer(IPixelStreaming2VideoConsumer* VideoConsumer)
	{
		FScopeLock Lock(&VideoConsumersCS);
		if (VideoConsumers.Contains(VideoConsumer))
		{
			VideoConsumers.Remove(VideoConsumer);
			VideoConsumer->OnConsumerRemoved();
		}
	}

	bool FVideoSink::HasVideoConsumers()
	{
		return VideoConsumers.Num() > 0;
	}

	void FVideoSink::OnVideoData(FTextureRHIRef Frame)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL_STR("FVideoSink::OnData", PixelStreaming2Channel);

		if (!HasVideoConsumers() || bIsMuted || IsEngineExitRequested())
		{
			return;
		}

		// Iterate video consumers and pass this data to their buffers
		FScopeLock Lock(&VideoConsumersCS);
		for (IPixelStreaming2VideoConsumer* VideoConsumer : VideoConsumers)
		{
			VideoConsumer->ConsumeFrame(Frame);
		}
	}

	void FVideoSink::SetMuted(bool bInIsMuted)
	{
		bIsMuted = bInIsMuted;
	}

} // namespace UE::PixelStreaming2