// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckVideoEncoder.h"
#include "PlayCheckModule.h"

#include "AVDevice.h"
#include "AVExtension.h"
#include "AVInstance.h"
#include "AVResult.h"
#include "Containers/Queue.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "Video/Encoders/Configs/VideoEncoderConfigH264.h"
#include "Video/Resources/VideoResourceRHI.h"
#include "Video/VideoEncoder.h"
#if AVCODECS_USE_D3D
#include "Video/Resources/D3D/VideoResourceD3D.h"
#endif
#if AVCODECS_USE_VULKAN
#include "Video/Resources/Vulkan/VideoResourceVulkan.h"
#endif
#if AVCODECS_USE_METAL
#include "Video/Resources/Metal/VideoResourceMetal.h"
#endif
#include <atomic>

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarPlayCheckRealtimeDebugForceCopyTimeoutEvery(
	TEXT("capture.RealtimeDebugForceCopyTimeoutEvery"),
	0,
	TEXT("Debug: 0 (default) counts a Realtime frame's copy into the encoder's texture as timed out only when it is. N > 0\n")
	TEXT("also counts every Nth frame's copy as timed out once its wait ends, so the warning and the manifest's\n")
	TEXT("realtime_encoder_fence_timeouts show it; the frame is encoded either way. Read when a recording's encoder opens.\n")
	TEXT("Not in shipping builds."),
	ECVF_Cheat);

static TAutoConsoleVariable<int32> CVarPlayCheckGpuRecorderDebugEncodeDelayMs(
	TEXT("capture.GpuRecorderDebugEncodeDelayMs"),
	0,
	TEXT("Debug: N > 0 makes a recording's encoder sleep N milliseconds before it encodes each frame, hardware or software,\n")
	TEXT("so an encoder that cannot keep up is reproducible: a capture.GpuRecorder run waits for it (capture_encoder_waits\n")
	TEXT("in the manifest) and a Realtime run drops frames. Not in shipping builds."),
	ECVF_Cheat);
#endif

void SleepPlayCheckDebugEncodeDelay()
{
#if !UE_BUILD_SHIPPING
	if (const int32 DelayMs = FMath::Clamp(CVarPlayCheckGpuRecorderDebugEncodeDelayMs.GetValueOnAnyThread(), 0, 10000); DelayMs > 0)
	{
		FPlatformProcess::SleepNoStats(DelayMs / 1000.0f);
	}
#endif
}

namespace
{
	// How long the worker waits for a frame's copy before it encodes the frame anyway.
	constexpr double PlayCheckCopyFenceTimeoutSeconds = 1.0;

	// Built as USimpleVideoEncoder::Open builds it: AVCodecs' Default preset with the size, rate and bitrates set.
	FVideoEncoderConfigH264 MakePlayCheckH264Config(const FPlayCheckVideoEncoderConfig& InConfig)
	{
		FVideoEncoderConfig MinimalConfig;
		MinimalConfig.Width = InConfig.Width;
		MinimalConfig.Height = InConfig.Height;
		MinimalConfig.TargetFramerate = InConfig.Fps;
		MinimalConfig.TargetBitrate = InConfig.TargetBitrate;
		MinimalConfig.MaxBitrate = InConfig.MaxBitrate;
		FVideoEncoderConfigH264 H264Config;
		FAVExtension::TransformConfig<FVideoEncoderConfigH264, FVideoEncoderConfig>(H264Config, MinimalConfig);
		// Every IDR carries its SPS and PPS, so the mp4 can start at any keyframe, not only the session's first.
		H264Config.RepeatSPSPPS = true;
		return H264Config;
	}

	struct FPlayCheckQueuedFrame
	{
		TSharedPtr<FVideoResourceRHI> Resource;
		FGPUFenceRHIRef CopyFence;
		// When the render thread wrote the fence after the copy.
		double QueuedSeconds = 0.0;
		uint32 TimestampMs = 0;
		bool bForceKeyframe = false;
		// The throwaway frame Open queues first, so the encoder's session is created before the recording's first frame.
		bool bWarmUp = false;
	};

	// The 95th percentile and the maximum of Samples, which it sorts; zeros when it is empty.
	void SummarizePlayCheckMilliseconds(TArray<float>& Samples, float& OutP95, float& OutMax)
	{
		OutP95 = 0.0f;
		OutMax = 0.0f;
		if (Samples.IsEmpty())
		{
			return;
		}
		Samples.Sort();
		OutP95 = Samples[FMath::Min(Samples.Num() - 1, static_cast<int32>(Samples.Num() * 0.95))];
		OutMax = Samples.Last();
	}

	// Calls Visit(NalType, NalStart, NalBytes) for each NAL unit of an Annex-B H.264 access unit, NalStart pointing past
	// its start code.
	template <typename FVisit>
	void VisitPlayCheckNalUnits(const uint8* const Data, const int64 Num, FVisit&& Visit)
	{
		int64 UnitStart = -1;
		int64 Index = 0;
		while (Index + 3 <= Num)
		{
			const bool bStartCode = Data[Index] == 0 && Data[Index + 1] == 0 && Data[Index + 2] == 1;
			if (!bStartCode)
			{
				++Index;
				continue;
			}
			if (UnitStart >= 0)
			{
				// A four-byte start code's leading zero belongs to it, not to the unit before.
				const int64 UnitEnd = Index > UnitStart && Data[Index - 1] == 0 ? Index - 1 : Index;
				Visit(Data[UnitStart] & 0x1F, Data + UnitStart, UnitEnd - UnitStart);
			}
			Index += 3;
			UnitStart = Index;
		}
		if (UnitStart >= 0 && UnitStart < Num)
		{
			Visit(Data[UnitStart] & 0x1F, Data + UnitStart, Num - UnitStart);
		}
	}

	constexpr uint8 PlayCheckH264NalSps = 7;
	constexpr uint8 PlayCheckH264NalPps = 8;

	// Spins until the GPU has run the copy into a frame's texture. AVCodecs gives the encoder a fence on the texture
	// that nothing signals, so without this the encoder's queue can read it before the copy lands.
	bool WaitForPlayCheckGpuFence(const FGPUFenceRHIRef& Fence, const double MaxWaitSeconds)
	{
		const double StartSeconds = FPlatformTime::Seconds();
		while (!Fence->Poll())
		{
			if (FPlatformTime::Seconds() - StartSeconds > MaxWaitSeconds)
			{
				return false;
			}
			FPlatformProcess::SleepNoStats(0.0005f);
		}
		return true;
	}
}

struct FPlayCheckVideoEncoder::FImpl : public FRunnable
{
	TSharedPtr<TVideoEncoder<FVideoResourceRHI>> Child;
	int32 Width = 0;
	int32 Height = 0;

	// The render thread queues copied frames, the worker encodes them and hands their textures back.
	FRunnableThread* Thread = nullptr;
	FEvent* WorkEvent = nullptr;
	// Triggered by the worker each time it hands a texture back to Pool.
	FEvent* FrameDoneEvent = nullptr;
	TQueue<FPlayCheckQueuedFrame> Queue;
	TQueue<TSharedPtr<FVideoResourceRHI>> Pool;
	// Pooled textures in existence, free or in flight; never more than MaxFramesInFlight. Render thread.
	int32 ResourceCount = 0;
	// A SendFrame wait ran out and no texture has come back since. Render thread.
	bool bSendWaitRanOut = false;
	// The fence written after the last frame's copy. Render thread.
	FGPUFenceRHIRef LastCopyFence;
	// A frame that never reached the encoder asked for a keyframe, so the next frame after it carries the request: one
	// SendFrame dropped (render thread), or one the encoder refused (worker).
	bool bKeyframeOwedOnSend = false;
	bool bKeyframeOwedOnEncode = false;
	std::atomic<bool> bStopRequested{ false };
	std::atomic<bool> bDiscardQueued{ false };
	// Set by the worker once the child has closed itself (AMF does when a reconfigure fails), so other threads need not
	// ask the child, which is not synchronized.
	std::atomic<bool> bChildClosed{ false };
	// The worker is running and takes frames; cleared before it stops.
	std::atomic<bool> bAcceptingFrames{ false };
	std::atomic<int32> FailedEncodeCount{ 0 };
	std::atomic<int32> InFlightDropCount{ 0 };
	std::atomic<int32> CopyTimeoutCount{ 0 };

	// Worker only, read by Close once it has stopped. Per frame whose copy landed in time: milliseconds from the fence's
	// write to the worker seeing it signalled. Per frame: milliseconds the worker blocked on the fence.
	TArray<float> CopyLatencyMs;
	TArray<float> CopyWaitMs;
	int32 DequeuedFrameCount = 0;
	// 0, or every this many frames the copy is treated as timed out (non-shipping debug).
	int32 ForceCopyTimeoutEvery = 0;
	// Worker: whether a forced copy timeout, and one that was not forced, has been warned of.
	bool bLoggedForcedCopyTimeout = false;
	bool bLoggedCopyTimeout = false;

	FCriticalSection PacketsLock;
	TArray<FPlayCheckVideoPacket> Packets;
	// Worker: the SPS and PPS the warm-up frame's keyframe carried, Annex-B, until the first real keyframe has them. The
	// encoder writes them only with its session's first keyframe, which was the discarded warm-up frame, and a stream
	// whose first keyframe lacks them cannot be muxed.
	TArray<uint8> WarmUpParameterSets;

	TSharedPtr<FVideoResourceRHI> CreateResource(const FVideoDescriptor& Descriptor) const
	{
		// NVENC rejects the default sRGB pool texture (and, on D3D12, its render-target-only flags), as in
		// USimpleVideoEncoder::SendFrame.
		const ERHIInterfaceType InterfaceType = RHIGetInterfaceType();
		if (InterfaceType == ERHIInterfaceType::D3D11 || InterfaceType == ERHIInterfaceType::D3D12)
		{
			return FVideoResourceRHI::Create(Child->GetDevice(), Descriptor, ETextureCreateFlags::ShaderResource, false);
		}
		return FVideoResourceRHI::Create(Child->GetDevice(), Descriptor);
	}

	// Encodes one frame whose texture the GPU has finished writing, and collects whatever packets are ready. The result
	// comes back handled: an unhandled FAVResult logs itself when destroyed, at Fatal for a Fatal value, which would end
	// the process over one refused frame. The caller warns of it and counts it instead.
	FAVResult Encode(const TSharedPtr<FVideoResourceRHI>& Resource, const uint32 TimestampMs, const bool bForceKeyframe)
	{
		FAVResult Result = Child->SendFrame(Resource, TimestampMs, bForceKeyframe);
		Result.Handle();
		TArray<FVideoPacket> Encoded;
		// It ends on PendingOutput once the packets run out, or on an error such as a closed encoder's; neither is news.
		Child->ReceivePackets(Encoded).Handle();
		if (Encoded.Num() > 0)
		{
			FScopeLock Lock(&PacketsLock);
			for (const FVideoPacket& Packet : Encoded)
			{
				const TArrayView64<uint8> PacketData = Packet.GetData();
				FPlayCheckVideoPacket& Out = Packets.AddDefaulted_GetRef();
				if (!WarmUpParameterSets.IsEmpty() && Packet.bIsKeyframe != 0)
				{
					bool bHasSps = false;
					VisitPlayCheckNalUnits(PacketData.GetData(), PacketData.Num(),
						[&bHasSps](const uint8 NalType, const uint8*, const int64) { bHasSps |= NalType == PlayCheckH264NalSps; });
					if (!bHasSps)
					{
						Out.Data = WarmUpParameterSets;
					}
					WarmUpParameterSets.Reset();
				}
				Out.Data.Append(PacketData.GetData(), static_cast<int32>(PacketData.Num()));
				Out.TimestampMs = static_cast<uint32>(Packet.Timestamp);
				Out.bKeyframe = Packet.bIsKeyframe != 0;
			}
		}
		return Result;
	}

	// Render thread: queues a throwaway frame at the opened size ahead of any real one. AVCodecs creates the encoder's
	// session at its first frame, which took about 250 ms with two clients filming; done here, that wait is over before
	// the recording's frames arrive instead of holding them up. The texture joins the pool once the worker is done.
	void QueueWarmUp_RenderThread()
	{
		check(IsInRenderingThread());
		if (!bAcceptingFrames.load(std::memory_order_acquire))
		{
			return;
		}
		const TSharedPtr<FVideoResourceRHI> Resource = CreateResource(FVideoDescriptor(EVideoFormat::BGRA, Width, Height));
		if (!Resource.IsValid())
		{
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: no %dx%d texture to warm the encoder up with, so its session is created at the first frame",
				Width, Height);
			return;
		}
		++ResourceCount;
		FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
		// Filled with black first, as a recorded frame's copy fills a pooled texture: encoding one nothing had written hung
		// the GPU (DXGI_ERROR_DEVICE_HUNG) on D3D12. The upload takes its own copy of the pixels.
		{
			FRHITexture* const Texture = Resource->GetRaw().Texture;
			TArray<FColor> Black;
			Black.SetNumZeroed(Width * Height);
			RHICmdList.Transition(FRHITransitionInfo(Texture, ERHIAccess::Unknown, ERHIAccess::CopyDest));
			RHICmdList.UpdateTexture2D(Texture, 0, FUpdateTextureRegion2D(0, 0, 0, 0, static_cast<uint32>(Width), static_cast<uint32>(Height)),
				static_cast<uint32>(Width) * sizeof(FColor), reinterpret_cast<const uint8*>(Black.GetData()));
			// Present is the state AVCodecs creates its textures in and its copies leave them in.
			RHICmdList.Transition(FRHITransitionInfo(Texture, ERHIAccess::CopyDest, ERHIAccess::Present));
		}
		FPlayCheckQueuedFrame Frame;
		Frame.Resource = Resource;
		Frame.CopyFence = RHICreateGPUFence(TEXT("PlayCheckVideoEncoderWarmUp"));
		Frame.bForceKeyframe = true;
		Frame.bWarmUp = true;
		RHICmdList.WriteGPUFence(Frame.CopyFence);
		RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
		Frame.QueuedSeconds = FPlatformTime::Seconds();
		LastCopyFence = Frame.CopyFence;
		Queue.Enqueue(MoveTemp(Frame));
		WorkEvent->Trigger();
	}

	// Worker: encodes the warm-up frame and discards whatever it produced. Not a recorded frame: no packet, no fence
	// statistics, no timeout count. The first real frame is forced to a keyframe, starting the stream afresh.
	void WarmUp(const FPlayCheckQueuedFrame& Frame)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckVideoEncoder_WarmUp);
		const double StartSeconds = FPlatformTime::Seconds();
		bKeyframeOwedOnEncode = true;
		// The warm-up is optional, unlike a recorded frame: an upload not seen complete may still be writing the texture,
		// and the encoder must not read it then (that hung the GPU), so the session is left to be created at the first
		// real frame. The texture rejoins the pool: a later frame's copy into it is queued behind the upload on the same
		// GPU queue, and its own fence covers both.
		if (!WaitForPlayCheckGpuFence(Frame.CopyFence, PlayCheckCopyFenceTimeoutSeconds))
		{
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: the %dx%d warm-up frame's upload did not complete within %.1f s, so the encoder is not warmed up; its session is created at the first frame instead",
				Width, Height, PlayCheckCopyFenceTimeoutSeconds);
			ReturnToPool(Frame.Resource);
			return;
		}
		// Handled here: unhandled, a Fatal result would end the process as it is destroyed, and a refused warm-up only
		// costs the session's head start.
		FAVResult Result = Child->SendFrame(Frame.Resource, 0, /*bForceKeyframe=*/true);
		Result.Handle();
		// NVENC returns a frame's packet before SendFrame returns, so nothing of this frame is left to reach Packets.
		TArray<FVideoPacket> Discarded;
		Child->ReceivePackets(Discarded).Handle();
		for (const FVideoPacket& Packet : Discarded)
		{
			const TArrayView64<uint8> PacketData = Packet.GetData();
			VisitPlayCheckNalUnits(PacketData.GetData(), PacketData.Num(),
				[this](const uint8 NalType, const uint8* const Nal, const int64 NalBytes)
				{
					if (NalType == PlayCheckH264NalSps || NalType == PlayCheckH264NalPps)
					{
						static constexpr uint8 StartCode[] = { 0, 0, 0, 1 };
						WarmUpParameterSets.Append(StartCode, UE_ARRAY_COUNT(StartCode));
						WarmUpParameterSets.Append(Nal, static_cast<int32>(NalBytes));
					}
				});
		}
		const double WarmUpMs = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
		if (Result.IsNotSuccess())
		{
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: the encoder refused the %dx%d frame it was warmed up with after %.1f ms (%ls); the recording's frames are likely to be refused the same way",
				Width, Height, WarmUpMs, *Result.ToString());
		}
		else
		{
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckVideoEncoder: warmed up the encoder session in %.1f ms on a throwaway %dx%d frame (%d packets discarded)",
				WarmUpMs, Width, Height, Discarded.Num());
		}
		if (!Child->IsOpen())
		{
			bChildClosed.store(true, std::memory_order_release);
		}
		ReturnToPool(Frame.Resource);
	}

	void ReturnToPool(const TSharedPtr<FVideoResourceRHI>& Resource)
	{
		Pool.Enqueue(Resource);
		FrameDoneEvent->Trigger();
	}

	void EncodeQueued(const FPlayCheckQueuedFrame& Frame)
	{
		if (Frame.bWarmUp)
		{
			WarmUp(Frame);
			return;
		}
		SleepPlayCheckDebugEncodeDelay();
		// The copy and the encoder's read run on different GPU queues, and present does not wait for the encoder. A copy
		// that has not landed within the wait is not expected; the frame is encoded anyway, as USimpleVideoEncoder does
		// (it may show part of the texture's previous frame), and counted and warned about so the run's manifest says so.
		++DequeuedFrameCount;
		const bool bForceTimeout = ForceCopyTimeoutEvery > 0 && DequeuedFrameCount % ForceCopyTimeoutEvery == 0;
		bool bCopyLanded = false;
		double WaitedSeconds = 0.0;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckVideoEncoder_WaitForCopyFence);
			const double WaitStartSeconds = FPlatformTime::Seconds();
			bCopyLanded = WaitForPlayCheckGpuFence(Frame.CopyFence, PlayCheckCopyFenceTimeoutSeconds);
			const double WaitEndSeconds = FPlatformTime::Seconds();
			WaitedSeconds = WaitEndSeconds - WaitStartSeconds;
			CopyWaitMs.Add(static_cast<float>(WaitedSeconds * 1000.0));
			if (bCopyLanded)
			{
				CopyLatencyMs.Add(static_cast<float>((WaitEndSeconds - Frame.QueuedSeconds) * 1000.0));
			}
		}
		if (!bCopyLanded || bForceTimeout)
		{
			CopyTimeoutCount.fetch_add(1);
			// The first forced timeout and the first other one are each logged, so neither hides the other.
			if (bForceTimeout && !bLoggedForcedCopyTimeout)
			{
				bLoggedForcedCopyTimeout = true;
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: a frame's copy was counted as timed out by capture.RealtimeDebugForceCopyTimeoutEvery (the encoder waited %.1f ms); it is encoded anyway. Later forced ones are counted, not logged",
					WaitedSeconds * 1000.0);
			}
			else if (!bForceTimeout && !bLoggedCopyTimeout)
			{
				bLoggedCopyTimeout = true;
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: a frame's copy did not complete within %.1f s (the encoder waited %.1f ms); it is encoded anyway and may show part of an earlier frame. Later ones are counted, not logged",
					PlayCheckCopyFenceTimeoutSeconds, WaitedSeconds * 1000.0);
			}
		}
		const bool bKeyframe = Frame.bForceKeyframe || bKeyframeOwedOnEncode;
		const FAVResult Result = Encode(Frame.Resource, Frame.TimestampMs, bKeyframe);
		bKeyframeOwedOnEncode = Result.IsNotSuccess() && bKeyframe;
		if (Result.IsNotSuccess() && FailedEncodeCount.fetch_add(1) == 0)
		{
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: the encoder refused a frame (%ls); later refusals are counted, not logged",
				*Result.ToString());
		}
		if (!Child->IsOpen())
		{
			bChildClosed.store(true, std::memory_order_release);
		}
		// Safe to reuse at once: every AVCodecs child has finished reading the texture when SendFrame returns.
		ReturnToPool(Frame.Resource);
	}

	virtual uint32 Run() override
	{
		// A child that closed itself (AMF does when a reconfigure fails) takes no more frames.
		while (!bStopRequested.load(std::memory_order_acquire) && !bDiscardQueued.load(std::memory_order_acquire) && Child->IsOpen())
		{
			FPlayCheckQueuedFrame Frame;
			if (Queue.Dequeue(Frame))
			{
				EncodeQueued(Frame);
			}
			else
			{
				WorkEvent->Wait();
			}
		}
		FPlayCheckQueuedFrame Frame;
		while (Queue.Dequeue(Frame))
		{
			if (!bDiscardQueued.load(std::memory_order_acquire) && Child->IsOpen())
			{
				EncodeQueued(Frame);
			}
			else
			{
				ReturnToPool(Frame.Resource);
			}
		}
		// A sender waiting for a texture sees the worker gone.
		FrameDoneEvent->Trigger();
		return 0;
	}

	virtual void Stop() override
	{
		bStopRequested.store(true, std::memory_order_release);
		WorkEvent->Trigger();
	}

	void StopThread()
	{
		if (Thread != nullptr)
		{
			bAcceptingFrames.store(false, std::memory_order_release);
			// ~FRunnableThread calls Kill(true): Stop, then join after Run has drained the queue.
			delete Thread;
			Thread = nullptr;
			FPlatformProcess::ReturnSynchEventToPool(WorkEvent);
			WorkEvent = nullptr;
			FPlatformProcess::ReturnSynchEventToPool(FrameDoneEvent);
			FrameDoneEvent = nullptr;
		}
	}
};

FPlayCheckVideoEncoder::FPlayCheckVideoEncoder() = default;

FPlayCheckVideoEncoder::~FPlayCheckVideoEncoder()
{
	Close();
}

bool FPlayCheckVideoEncoder::HasHardwareBackend(const ERHIInterfaceType InterfaceType, const FPlayCheckVideoEncoderConfig& InConfig)
{
	const TSharedRef<FAVDevice> Device = FAVDevice::GetHardwareDevice();
	const TSharedRef<FAVInstance> Instance = MakeShared<FAVInstance>();
	Instance->Set(MakePlayCheckH264Config(InConfig));
	// The platform resources TVideoEncoderRHI creates its child for, per RHI.
	switch (InterfaceType)
	{
#if AVCODECS_USE_D3D
	case ERHIInterfaceType::D3D11:
		return FVideoEncoder::IsSupported<FVideoResourceD3D11, FVideoEncoderConfigH264>(Device, Instance);
	case ERHIInterfaceType::D3D12:
		return FVideoEncoder::IsSupported<FVideoResourceD3D12, FVideoEncoderConfigH264>(Device, Instance);
#endif
#if AVCODECS_USE_VULKAN
	case ERHIInterfaceType::Vulkan:
		return FVideoEncoder::IsSupported<FVideoResourceVulkan, FVideoEncoderConfigH264>(Device, Instance);
#endif
#if AVCODECS_USE_METAL
	case ERHIInterfaceType::Metal:
		return FVideoEncoder::IsSupported<FVideoResourceMetal, FVideoEncoderConfigH264>(Device, Instance);
#endif
	default:
		return false;
	}
}

bool FPlayCheckVideoEncoder::Open(const FPlayCheckVideoEncoderConfig& InConfig)
{
	check(!IsOpen());
	check(InConfig.Width > 0 && InConfig.Height > 0 && (InConfig.Width & 1) == 0 && (InConfig.Height & 1) == 0);
	if (Impl.IsValid())
	{
		// A child that closed itself leaves the last session's worker behind; it must stop before its FImpl goes.
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: the encoder closed itself; closing the previous session before reopening");
		Close();
	}
	LastError.Reset();
	bNoHardwareBackend = false;
	if (!FPlatformProcess::SupportsMultithreading())
	{
		LastError = TEXT("the encoder needs a worker thread, and this process does not support multithreading");
		return false;
	}
	Impl = MakeUnique<FImpl>();
	Impl->Width = InConfig.Width;
	Impl->Height = InConfig.Height;
#if !UE_BUILD_SHIPPING
	Impl->ForceCopyTimeoutEvery = InConfig.DebugForceCopyTimeoutEvery > 0
		? InConfig.DebugForceCopyTimeoutEvery
		: FMath::Max(0, CVarPlayCheckRealtimeDebugForceCopyTimeoutEvery.GetValueOnAnyThread());
	if (Impl->ForceCopyTimeoutEvery > 0)
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckVideoEncoder: debug -- every %d frames' copy is counted as timed out",
			Impl->ForceCopyTimeoutEvery);
	}
#endif

	// Told apart for the caller: no backend that takes this device and config at all, or one that does and refused to open
	// (an exhausted session limit, a driver error). Without one, AVCodecs is not asked, so it logs no errors.
	bNoHardwareBackend = GDynamicRHI == nullptr || !HasHardwareBackend(GDynamicRHI->GetInterfaceType(), InConfig);
	if (!bNoHardwareBackend)
	{
		Impl->Child = FVideoEncoder::Create<FVideoResourceRHI>(FAVDevice::GetHardwareDevice(), MakePlayCheckH264Config(InConfig));
	}
	if (!Impl->Child.IsValid() || !Impl->Child->IsOpen())
	{
		const TCHAR* const RHIName = GDynamicRHI != nullptr ? GDynamicRHI->GetName() : TEXT("<no RHI>");
		LastError = bNoHardwareBackend
			? FString::Printf(TEXT("AVCodecs has no hardware H.264 encoder backend for a %dx%d %ls frame on this device (none registered, or none compatible with it)"),
				InConfig.Width, InConfig.Height, RHIName)
			: FString::Printf(TEXT("AVCodecs' hardware H.264 encoder refused to open for a %dx%d %ls frame (its sessions may be exhausted; LogAVCodecs may say why)"),
				InConfig.Width, InConfig.Height, RHIName);
		Impl.Reset();
		return false;
	}

	Impl->WorkEvent = FPlatformProcess::GetSynchEventFromPool(false);
	Impl->FrameDoneEvent = FPlatformProcess::GetSynchEventFromPool(false);
	Impl->Thread = FRunnableThread::Create(Impl.Get(), TEXT("PlayCheck Video Encoder"));
	if (Impl->Thread == nullptr)
	{
		// Encoding on the render thread instead would block it on the GPU for every frame.
		FPlatformProcess::ReturnSynchEventToPool(Impl->WorkEvent);
		Impl->WorkEvent = nullptr;
		FPlatformProcess::ReturnSynchEventToPool(Impl->FrameDoneEvent);
		Impl->FrameDoneEvent = nullptr;
		Impl.Reset();
		LastError = TEXT("the encoder's worker thread could not be created");
		return false;
	}
	Impl->bAcceptingFrames.store(true, std::memory_order_release);

	// The warm-up texture is made and queued on the render thread, which never waits for it; the worker does.
	if (IsInRenderingThread())
	{
		Impl->QueueWarmUp_RenderThread();
	}
	else
	{
		// Flush and Close flush rendering commands before the worker or Impl goes, so this runs while both are alive.
		ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderWarmUp)(
			[ImplPtr = Impl.Get()](FRHICommandListImmediate&)
			{
				ImplPtr->QueueWarmUp_RenderThread();
			});
	}
	return true;
}

bool FPlayCheckVideoEncoder::IsOpen() const
{
	// Not the child's own IsOpen: the worker may be inside the child, which may close itself there.
	return Impl.IsValid() && Impl->Child.IsValid() && !Impl->bChildClosed.load(std::memory_order_acquire);
}

bool FPlayCheckVideoEncoder::SendFrame(const FTextureRHIRef& Source, const double TimestampSeconds, const bool bForceKeyframe, const double TimeoutSeconds,
	double* const OutWaitedSeconds)
{
	check(IsInRenderingThread());
	// After Flush the worker is gone, and a frame queued then would never be encoded.
	if (!IsOpen() || !Source.IsValid() || !Impl->bAcceptingFrames.load(std::memory_order_acquire))
	{
		return false;
	}

	const TSharedRef<FAVDevice> Device = Impl->Child->GetDevice().ToSharedRef();
	const FVideoDescriptor SourceDescriptor = FVideoResourceRHI::GetDescriptorFrom(Device, Source);
	TSharedPtr<FVideoResourceRHI> Resource;
	// With every texture in flight, waits for the worker to hand one back, at most TimeoutSeconds; not again after a wait
	// that ran out until one has come back, so an encoder that stopped costs one wait.
	const double WaitStartSeconds = FPlatformTime::Seconds();
	double WaitedSeconds = 0.0;
	while (WaitedSeconds < TimeoutSeconds && !Impl->bSendWaitRanOut && Impl->ResourceCount >= MaxFramesInFlight && Impl->Pool.IsEmpty() && IsOpen())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckVideoEncoder_WaitForEncoder);
		// D3D11 sees a fence signalled only when a later submit polls for it, and none comes while this thread waits.
		if (WaitedSeconds == 0.0 && RHIGetInterfaceType() == ERHIInterfaceType::D3D11 && Impl->LastCopyFence.IsValid())
		{
			Impl->LastCopyFence->Wait(FRHICommandListExecutor::GetImmediateCommandList(), FRHIGPUMask::All());
		}
		Impl->FrameDoneEvent->Wait(static_cast<uint32>(FMath::Clamp((TimeoutSeconds - WaitedSeconds) * 1000.0, 1.0, 50.0)));
		WaitedSeconds = FPlatformTime::Seconds() - WaitStartSeconds;
	}
	Impl->bSendWaitRanOut = Impl->Pool.IsEmpty() && (Impl->bSendWaitRanOut || (TimeoutSeconds > 0.0 && WaitedSeconds >= TimeoutSeconds));
	if (OutWaitedSeconds != nullptr)
	{
		*OutWaitedSeconds = WaitedSeconds;
	}
	// A child that closed itself during the wait has a worker that takes no more frames.
	if (!IsOpen())
	{
		return false;
	}
	while (!Resource.IsValid() && Impl->Pool.Dequeue(Resource))
	{
		// Pooled textures are created from the source's descriptor, which is all a copy needs to match. Their layout is
		// not compared: on Vulkan it carries each texture's own allocation offset, so no pooled texture would ever match.
		if (Resource->GetDescriptor() != SourceDescriptor)
		{
			Resource.Reset();
			--Impl->ResourceCount;
		}
	}
	if (!Resource.IsValid())
	{
		if (Impl->ResourceCount >= MaxFramesInFlight)
		{
			// Every pooled texture is waiting for the worker: the encoder is behind, and a new texture per frame would
			// only grow the backlog that Flush must encode.
			if (Impl->InFlightDropCount.fetch_add(1) == 0)
			{
				UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: %d frames are already waiting for the encoder, so a frame is dropped; later ones are counted, not logged",
					MaxFramesInFlight);
			}
			Impl->bKeyframeOwedOnSend |= bForceKeyframe;
			return false;
		}
		Resource = Impl->CreateResource(SourceDescriptor);
		if (!Resource.IsValid())
		{
			Impl->bKeyframeOwedOnSend |= bForceKeyframe;
			return false;
		}
		++Impl->ResourceCount;
	}

	// On the render thread these run inline: the copy, then the fence after it.
	Resource->CopyFrom(Source);
	FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
	FPlayCheckQueuedFrame Frame;
	Frame.Resource = Resource;
	Frame.CopyFence = RHICreateGPUFence(TEXT("PlayCheckVideoEncoderCopy"));
	Frame.TimestampMs = static_cast<uint32>(TimestampSeconds * 1000);
	Frame.bForceKeyframe = bForceKeyframe || Impl->bKeyframeOwedOnSend;
	Impl->bKeyframeOwedOnSend = false;
	RHICmdList.WriteGPUFence(Frame.CopyFence);
	RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
	Frame.QueuedSeconds = FPlatformTime::Seconds();
	Impl->LastCopyFence = Frame.CopyFence;

	Impl->Queue.Enqueue(MoveTemp(Frame));
	Impl->WorkEvent->Trigger();
	return true;
}

int32 FPlayCheckVideoEncoder::GetCopyTimeoutCount() const
{
	return Impl.IsValid() ? Impl->CopyTimeoutCount.load(std::memory_order_relaxed) : 0;
}

void FPlayCheckVideoEncoder::ReceivePackets(TArray<FPlayCheckVideoPacket>& OutPackets)
{
	if (!Impl.IsValid())
	{
		return;
	}
	FScopeLock Lock(&Impl->PacketsLock);
	OutPackets.Append(MoveTemp(Impl->Packets));
	Impl->Packets.Reset();
}

void FPlayCheckVideoEncoder::Flush()
{
	if (Impl.IsValid() && Impl->Thread != nullptr)
	{
		// Frames are queued from render commands, after their copy is recorded.
		if (IsInGameThread())
		{
			// D3D11 sees a fence signalled only when a later submit polls for it, and none may come while this thread
			// waits here, so the worker would wait out the timeout on every copy still in flight. Waiting for the last
			// copy's fence on the render thread completes it and every one before it.
			if (RHIGetInterfaceType() == ERHIInterfaceType::D3D11)
			{
				ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderWaitForCopies)(
					[ImplPtr = Impl.Get()](FRHICommandListImmediate& RHICmdList)
					{
						if (ImplPtr->LastCopyFence.IsValid())
						{
							ImplPtr->LastCopyFence->Wait(RHICmdList, FRHIGPUMask::All());
						}
					});
			}
			FlushRenderingCommands();
		}
		else if (IsInRenderingThread() && RHIGetInterfaceType() == ERHIInterfaceType::D3D11 && Impl->LastCopyFence.IsValid())
		{
			// The same, for a close on the render thread: it queued every frame itself, and nothing else submits while it
			// waits for the worker.
			Impl->LastCopyFence->Wait(FRHICommandListExecutor::GetImmediateCommandList(), FRHIGPUMask::All());
		}
		Impl->StopThread();
	}
}

void FPlayCheckVideoEncoder::Close()
{
	if (!Impl.IsValid())
	{
		return;
	}
	Impl->bDiscardQueued.store(true, std::memory_order_release);
	Flush();
	// The worker has stopped, so its samples are settled.
	if (Impl->CopyWaitMs.Num() > 0)
	{
		float LatencyP95 = 0.0f, LatencyMax = 0.0f, WaitP95 = 0.0f, WaitMax = 0.0f;
		SummarizePlayCheckMilliseconds(Impl->CopyLatencyMs, LatencyP95, LatencyMax);
		SummarizePlayCheckMilliseconds(Impl->CopyWaitMs, WaitP95, WaitMax);
		// The first figure bounds when a fence signalled from above: it includes any time its frame queued behind earlier
		// encodes before the worker looked.
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckVideoEncoder: copy fences of %d frames: seen signalled %.2f ms (95th percentile) / %.2f ms (max) after the copy was queued, for the %d whose copy landed; the worker blocked on them %.2f / %.2f ms",
			Impl->CopyWaitMs.Num(), LatencyP95, LatencyMax, Impl->CopyLatencyMs.Num(), WaitP95, WaitMax);
	}
	const int32 Failed = Impl->FailedEncodeCount.load();
	const int32 InFlightDropped = Impl->InFlightDropCount.load();
	const int32 CopyTimeouts = Impl->CopyTimeoutCount.load();
	if (Failed > 0 || InFlightDropped > 0 || CopyTimeouts > 0)
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckVideoEncoder: in all, the encoder refused %d frames, %d were dropped with %d already waiting, and %d were encoded though their copy had not completed within %.1f s",
			Failed, InFlightDropped, MaxFramesInFlight, CopyTimeouts, PlayCheckCopyFenceTimeoutSeconds);
	}
	Impl->Child.Reset();
	Impl->Queue.Empty();
	Impl->Pool.Empty();
	Impl.Reset();
}
