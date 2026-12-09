// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Video/SimpleVideo.h"
#include "Video/VideoEncoder.h"

#include "CoreMinimal.h"
#include "Containers/Queue.h"
#include "HAL/Runnable.h"
#include "HAL/Platform.h"
#include "RHIFwd.h"
#include "RHIResources.h"
#include "RenderCommandFence.h"

#include <atomic>

class FEvent;

#include "SimpleVideoEncoder.generated.h"

#define UE_API AVCODECSCORERHI_API

USTRUCT(BlueprintType)
struct FSimpleVideoEncoderConfig
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Video")
	int32 Width;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Video")
	int32 Height;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Video")
	int32 TargetFramerate;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Video")
	int32 TargetBitrate;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Video")
	int32 MaxBitrate;
	
	FSimpleVideoEncoderConfig(ESimpleAVPreset Preset = ESimpleAVPreset::Default)
		: FSimpleVideoEncoderConfig(FVideoEncoderConfig(USimpleVideoHelper::ConvertPreset(Preset)))
	{
	}

	FSimpleVideoEncoderConfig(FVideoEncoderConfig const& From)
		: Width(From.Width)
		, Height(From.Height)
		, TargetFramerate(From.TargetFramerate)
		, TargetBitrate(From.TargetBitrate)
		, MaxBitrate(From.MaxBitrate)
	{
	}
	
	operator FVideoEncoderConfig() const
    {
		FVideoEncoderConfig Result;
		Result.Width = Width;
		Result.Height = Height;
		Result.TargetFramerate = TargetFramerate;
		Result.TargetBitrate = TargetBitrate;
		Result.MaxBitrate = MaxBitrate;

		return Result;
    }
};

UCLASS(MinimalAPI, Blueprintable)
class USimpleVideoEncoder : public UObject, public FRunnable
{
	GENERATED_BODY()

private:
	TSharedPtr<TVideoEncoder<class FVideoResourceRHI>> Child;

	struct FAsyncFrame
	{
		TSharedPtr<FVideoResourceRHI> Resource;
		FGPUFenceRHIRef CopyFence;
		uint32 Timestamp;
		bool bForceKeyframe;

		FAsyncFrame() = default;
		FAsyncFrame(TSharedPtr<FVideoResourceRHI> const& Resource, uint32 Timestamp, bool bForceKeyframe)
			: Resource(Resource)
			, Timestamp(Timestamp)
			, bForceKeyframe(bForceKeyframe)
		{
		}
	};

	FRunnableThread* AsyncThread = nullptr;
	TQueue<FAsyncFrame> AsyncQueue;
	TQueue<TSharedPtr<FVideoResourceRHI>> AsyncPool;

	FEvent* AsyncWorkEvent = nullptr;
	std::atomic<bool> bAsyncStopRequested{ false };
	std::atomic<bool> bAsyncDiscardQueued{ false };
	std::atomic<bool> bAsyncWorkerExited{ false };

	// Render commands queued before BeginDestroy still hand frames to the worker; IsReadyForFinishDestroy waits for them
	FRenderCommandFence DestroyFence;

	UE_API virtual uint32 Run() override;
	UE_API virtual void Stop() override;

	void WaitForCopy(FAsyncFrame const& Frame);
	void StopAsyncThread();

public:
	UE_API virtual void BeginDestroy() override;
	UE_API virtual bool IsReadyForFinishDestroy() override;
	UE_API virtual void FinishDestroy() override;

public:
	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API bool IsAsync() const;

	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API bool IsOpen() const;

	// Not internally synchronized: call Open, SetConfig, SendFrame and ReceivePacket(s) from one thread, either the game
	// thread or the render thread. An asynchronous encoder is closed or flushed on the game thread, after the last
	// SendFrame has returned.
	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API UPARAM(DisplayName = "Was Success") bool Open(ESimpleVideoCodec Codec, FSimpleVideoEncoderConfig Config, bool bAsynchronous);

	// Drops frames still queued without encoding them; call FlushAsync() first to encode and receive them.
	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API void Close();

	// Encodes every queued frame and stops the worker, leaving the encoder open so ReceivePackets() can collect the tail.
	// Game thread only when asynchronous. Any SendFrame after this encodes synchronously.
	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API void FlushAsync();

	UFUNCTION(BlueprintCallable, Category = "Video", meta = (DisplayName = "Send Frame (Render Target)"))
	UE_API UPARAM(DisplayName = "Was Success") bool SendFrameRenderTarget(UTextureRenderTarget2D* Resource, double Timestamp, bool bForceKeyframe = false);
	
	UFUNCTION(BlueprintCallable, Category = "Video", meta = (DisplayName = "Send Frame (Texture)"))
	UE_API UPARAM(DisplayName = "Was Success") bool SendFrameTexture(UTexture2D* Resource, double Timestamp, bool bForceKeyframe = false);

	UE_API bool SendFrame(FTextureRHIRef const& Resource, double Timestamp, bool bForceKeyframe = false);

	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API UPARAM(DisplayName = "Was Success") bool ReceivePacket(FSimpleVideoPacket& OutPacket);

	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API void ReceivePackets(TArray<FSimpleVideoPacket>& OutPackets);

	// Configuration
public:
	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API ESimpleVideoCodec GetCodec() const;

	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API FSimpleVideoEncoderConfig GetConfig() const;
	
	UFUNCTION(BlueprintCallable, Category = "Video")
	UE_API void SetConfig(FSimpleVideoEncoderConfig NewConfig);
};

#undef UE_API
