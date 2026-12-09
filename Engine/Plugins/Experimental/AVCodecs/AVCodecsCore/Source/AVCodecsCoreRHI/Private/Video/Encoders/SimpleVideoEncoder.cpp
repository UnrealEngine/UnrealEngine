// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Video/Encoders/SimpleVideoEncoder.h"

#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "RHI.h"
#include "HAL/Event.h"
#include "HAL/RunnableThread.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

#include "Video/Encoders/Configs/VideoEncoderConfigH264.h"
#include "Video/Encoders/Configs/VideoEncoderConfigH265.h"
#include "Video/Resources/VideoResourceRHI.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimpleVideoEncoder)

DEFINE_LOG_CATEGORY_STATIC(LogSimpleVideoEncoder, Log, All);


uint32 USimpleVideoEncoder::Run()
{
	while (!bAsyncStopRequested.load(std::memory_order_acquire) && !bAsyncDiscardQueued.load(std::memory_order_acquire) && IsOpen())
	{
		FAsyncFrame Frame;
		if (AsyncQueue.Dequeue(Frame))
		{
			WaitForCopy(Frame);
			this->Child->SendFrame(Frame.Resource, Frame.Timestamp, Frame.bForceKeyframe);

			// Safe to reuse at once: every child encoder has finished reading the texture when SendFrame returns
			// (one frame in, one packet out with no B-frames or lookahead: NVENC blocks in nvEncLockBitstream,
			// AMF waits in QueryOutput, VT copies the bytes out first)
			AsyncPool.Enqueue(Frame.Resource);
		}
		else
		{
			AsyncWorkEvent->Wait();
		}
	}

	FAsyncFrame Frame;
	while (AsyncQueue.Dequeue(Frame))
	{
		if (IsOpen() && !bAsyncDiscardQueued.load(std::memory_order_acquire))
		{
			WaitForCopy(Frame);
			this->Child->SendFrame(Frame.Resource, Frame.Timestamp, Frame.bForceKeyframe);
		}
		AsyncPool.Enqueue(Frame.Resource);
	}

	bAsyncWorkerExited.store(true, std::memory_order_release);
	return 0;
}

void USimpleVideoEncoder::WaitForCopy(FAsyncFrame const& Frame)
{
	// The encoder reads the pooled texture on its own queue, which does not wait on the copy into it
	constexpr double MaxWaitSeconds = 1.0;
	const double StartSeconds = FPlatformTime::Seconds();
	while (!Frame.CopyFence->Poll())
	{
		if (FPlatformTime::Seconds() - StartSeconds > MaxWaitSeconds)
		{
			UE_LOGF(LogSimpleVideoEncoder, Warning, "USimpleVideoEncoder: the frame copy did not complete within %.1fs; encoding it anyway", MaxWaitSeconds);
			return;
		}
		FPlatformProcess::SleepNoStats(0.0005f);
	}
}

void USimpleVideoEncoder::Stop()
{
	bAsyncStopRequested.store(true, std::memory_order_release);
	AsyncWorkEvent->Trigger();
}

bool USimpleVideoEncoder::IsAsync() const
{
	return AsyncThread != nullptr;
}

bool USimpleVideoEncoder::IsOpen() const
{
	return Child.IsValid() && Child->IsOpen();
}

bool USimpleVideoEncoder::Open(ESimpleVideoCodec Codec, FSimpleVideoEncoderConfig Config, bool bAsynchronous)
{
	// Frames are queued from render commands, so a reopen must be ordered with them
	check(IsInGameThread() || IsInRenderingThread());

	if (IsOpen())
	{
		return false;
	}

	// A child that closed itself (AMF does when a reconfigure fails) leaves the last session's worker behind
	if (AsyncThread != nullptr)
	{
		UE_LOGF(LogSimpleVideoEncoder, Warning, "USimpleVideoEncoder: the encoder closed itself; stopping the previous session's worker before reopening");
		if (IsInGameThread())
		{
			FlushRenderingCommands();
		}
		StopAsyncThread();
	}
	Child.Reset();
	AsyncQueue.Empty();
	AsyncPool.Empty();

	switch (Codec)
	{
	case ESimpleVideoCodec::H264:
		{
			FVideoEncoderConfigH264 AVConfig;
			FAVExtension::TransformConfig<FVideoEncoderConfigH264, FVideoEncoderConfig>(AVConfig, Config);
			
			Child = FVideoEncoder::Create<FVideoResourceRHI>(FAVDevice::GetHardwareDevice(), AVConfig);
		}

		break;
	case ESimpleVideoCodec::H265:
		{
			FVideoEncoderConfigH265 AVConfig;
			FAVExtension::TransformConfig<FVideoEncoderConfigH265, FVideoEncoderConfig>(AVConfig, Config);
			
			Child = FVideoEncoder::Create<FVideoResourceRHI>(FAVDevice::GetHardwareDevice(), AVConfig);
		}

		break;
	}

	if (IsOpen() && bAsynchronous && FPlatformProcess::SupportsMultithreading())
	{
		bAsyncStopRequested.store(false, std::memory_order_relaxed);
		bAsyncDiscardQueued.store(false, std::memory_order_relaxed);
		bAsyncWorkerExited.store(false, std::memory_order_relaxed);
		AsyncWorkEvent = FPlatformProcess::GetSynchEventFromPool(false);
		AsyncThread = FRunnableThread::Create(this, TEXT("Simple Video"));
		if (AsyncThread == nullptr)
		{
			FPlatformProcess::ReturnSynchEventToPool(AsyncWorkEvent);
			AsyncWorkEvent = nullptr;
		}
	}

	return IsOpen();
}

void USimpleVideoEncoder::FlushAsync()
{
	if (AsyncThread != nullptr)
	{
		check(IsInGameThread());

		// Frames are handed to the worker from the render thread, after their copy is recorded
		FlushRenderingCommands();

		StopAsyncThread();
	}
}

void USimpleVideoEncoder::StopAsyncThread()
{
	// ~FRunnableThread calls Kill(true): Stop() then join, after Run() has drained the queue
	FRunnableThread* const Thread = AsyncThread;
	delete Thread;
	AsyncThread = nullptr;

	FPlatformProcess::ReturnSynchEventToPool(AsyncWorkEvent);
	AsyncWorkEvent = nullptr;
}

void USimpleVideoEncoder::BeginDestroy()
{
	// Stop without flushing rendering or joining the worker inside GC; IsReadyForFinishDestroy waits instead
	if (AsyncThread != nullptr)
	{
		bAsyncDiscardQueued.store(true, std::memory_order_release);
		Stop();
		DestroyFence.BeginFence();
	}

	Super::BeginDestroy();
}

bool USimpleVideoEncoder::IsReadyForFinishDestroy()
{
	return Super::IsReadyForFinishDestroy()
		&& DestroyFence.IsFenceComplete()
		&& (AsyncThread == nullptr || bAsyncWorkerExited.load(std::memory_order_acquire));
}

void USimpleVideoEncoder::FinishDestroy()
{
	if (AsyncThread != nullptr)
	{
		StopAsyncThread();
	}

	Child.Reset();
	AsyncQueue.Empty();
	AsyncPool.Empty();

	Super::FinishDestroy();
}

void USimpleVideoEncoder::Close()
{
	// Child is reset below, so packets from frames still queued could never be received
	bAsyncDiscardQueued.store(true, std::memory_order_release);
	FlushAsync();

	Child.Reset();

	AsyncQueue.Empty();
	AsyncPool.Empty();
}

bool USimpleVideoEncoder::SendFrameRenderTarget(UTextureRenderTarget2D* Resource, double Timestamp, bool bForceKeyframe)
{
	if (!IsOpen())
	{
		return FAVResult(EAVResult::ErrorInvalidState, TEXT("Encoder not open"));
	}

	if (Resource == nullptr)
	{
		return FAVResult(EAVResult::ErrorResolving, TEXT("Encoder resource is null"));
	}

	USimpleVideoHelper::ShareRenderTarget2D(Resource);

	return SendFrame(Resource->GetResource()->GetTexture2DRHI(), Timestamp, bForceKeyframe);
}

bool USimpleVideoEncoder::SendFrameTexture(UTexture2D* Resource, double Timestamp, bool bForceKeyframe)
{
	if (!IsOpen())
	{
		return FAVResult(EAVResult::ErrorInvalidState, TEXT("Encoder not open"));
	}

	if (Resource == nullptr)
	{
		return FAVResult(EAVResult::ErrorResolving, TEXT("Encoder resource is null"));
	}

	return SendFrame(Resource->GetResource()->GetTexture2DRHI(), Timestamp, bForceKeyframe);
}

bool USimpleVideoEncoder::SendFrame(FTextureRHIRef const& Resource, double Timestamp, bool bForceKeyframe)
{
	if (!IsOpen())
	{
		return FAVResult(EAVResult::ErrorInvalidState, TEXT("Encoder not open"));
	}

	if (IsAsync())
	{
		FAVLayout const ResourceLayout = FVideoResourceRHI::GetLayoutFrom(Child->GetDevice().ToSharedRef(), Resource);
		FVideoDescriptor const ResourceDescriptor = FVideoResourceRHI::GetDescriptorFrom(Child->GetDevice().ToSharedRef(), Resource);

		TSharedPtr<FVideoResourceRHI> ResourceRHI = nullptr;
		while (!ResourceRHI.IsValid() && AsyncPool.Dequeue(ResourceRHI))
		{
			if (ResourceRHI->GetLayout() != ResourceLayout || ResourceRHI->GetDescriptor() != ResourceDescriptor)
			{
				ResourceRHI.Reset();
			}
		}

		if (!ResourceRHI.IsValid())
		{
			// NVENC rejects the default sRGB pool texture (and, on D3D12, its render-target-only flags)
			ERHIInterfaceType const InterfaceType = RHIGetInterfaceType();
			if (InterfaceType == ERHIInterfaceType::D3D11 || InterfaceType == ERHIInterfaceType::D3D12)
			{
				ResourceRHI = FVideoResourceRHI::Create(Child->GetDevice().ToSharedRef(), ResourceDescriptor, ETextureCreateFlags::ShaderResource, false);
			}
			else
			{
				ResourceRHI = FVideoResourceRHI::Create(Child->GetDevice().ToSharedRef(), ResourceDescriptor);
			}
		}

		ResourceRHI->CopyFrom(Resource);

		ENQUEUE_RENDER_COMMAND(SimpleVideoEncoderQueueFrame)
		([this, Frame = FAsyncFrame(ResourceRHI, Timestamp * 1000, bForceKeyframe)](FRHICommandListImmediate& RHICmdList) mutable {
			Frame.CopyFence = RHICreateGPUFence(TEXT("SimpleVideoEncoderCopy"));
			RHICmdList.WriteGPUFence(Frame.CopyFence);
			RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
			AsyncQueue.Enqueue(Frame);
			AsyncWorkEvent->Trigger();
		});

		return true;
	}
	else
	{
//TODO-TE
		TSharedPtr<FVideoResourceRHI> const ResourceRHI = MakeShared<FVideoResourceRHI>(
			Child->GetDevice().ToSharedRef(),
			FVideoResourceRHI::FRawData{ Resource, nullptr, 0 });

		return this->Child->SendFrame(ResourceRHI, Timestamp * 1000, bForceKeyframe);
	}
}

bool USimpleVideoEncoder::ReceivePacket(FSimpleVideoPacket& OutPacket)
{
	if (!IsOpen())
	{
		return FAVResult(EAVResult::ErrorInvalidState, TEXT("Encoder not open"));
	}

	return Child->ReceivePacket(OutPacket.RawPacket);
}

void USimpleVideoEncoder::ReceivePackets(TArray<FSimpleVideoPacket>& OutPackets)
{
	if (IsOpen())
	{
		TArray<FVideoPacket> Packets;
		Child->ReceivePackets(Packets);

		OutPackets.Reserve(Packets.Num());
		for (int i = 0; i < Packets.Num(); ++i)
		{
			OutPackets.AddDefaulted_GetRef().RawPacket = Packets[i];
		}
	}
}

ESimpleVideoCodec USimpleVideoEncoder::GetCodec() const
{
	if (IsOpen())
	{
		return USimpleVideoHelper::GuessCodec(Child->GetInstance().ToSharedRef());
	}

	return ESimpleVideoCodec::H264;
}

FSimpleVideoEncoderConfig USimpleVideoEncoder::GetConfig() const
{
	if (IsOpen())
	{
		return Child->GetMinimalConfig();
	}

	return FSimpleVideoEncoderConfig();
}

void USimpleVideoEncoder::SetConfig(FSimpleVideoEncoderConfig NewConfig)
{
	if (IsOpen())
	{
		Child->SetMinimalConfig(NewConfig);
	}
}
