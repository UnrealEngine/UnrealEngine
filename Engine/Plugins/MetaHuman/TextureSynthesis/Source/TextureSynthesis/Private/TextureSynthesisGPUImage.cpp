// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesisGPUImage.h"

#include "Async/Async.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "DynamicRHI.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "PooledRenderTarget.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "Stylization/TextureRequest.h"
#include "Tasks/Task.h"
#include "TextureResource.h"
#include "TextureSynthesisGPUImagePrivate.h"
#include "TextureSynthesisLog.h"
#include "Tests/TextureSynthesisTestHooks.h"
#include "Misc/App.h"

#include <atomic>

namespace UE::TextureSynthesis
{
namespace GPUImagePrivate
{
std::atomic<int32> NumReadbacksStarted{0};

/** The readback tasks, so that the module's shutdown waits for them. Pruned of completed tasks on every add. */
struct FReadbacksInFlight
{
	UE::FMutex Mutex;
	TArray<UE::Tasks::FTask> Tasks;
};

FReadbacksInFlight& ReadbacksInFlight()
{
	static FReadbacksInFlight Readbacks;
	return Readbacks;
}

void TrackReadback(const UE::Tasks::FTask& Task)
{
	FReadbacksInFlight& Readbacks = ReadbacksInFlight();
	UE::TUniqueLock Lock(Readbacks.Mutex);
	Readbacks.Tasks.RemoveAllSwap([](const UE::Tasks::FTask& Tracked)
	{
		return Tracked.IsCompleted();
	});
	Readbacks.Tasks.Add(Task);
}

void ReleaseOnRenderThread(TRefCountPtr<IPooledRenderTarget>&& InTexture)
{
	if (InTexture.IsValid())
	{
		ENQUEUE_RENDER_COMMAND(TextureSynthesisReleaseGPUImage)([Released = MoveTemp(InTexture)](FRHICommandListImmediate&) mutable
		{
			Released.SafeRelease();
		});
	}
}

FImage ReadBack(const TRefCountPtr<IPooledRenderTarget>& InTexture, FIntPoint InSize, EGammaSpace InGammaSpace)
{
	FImage Image(InSize.X, InSize.Y, FTextureSynthesisGPUImage::GetFormat(), InGammaSpace);
	const TArrayView64<FColor> Pixels = Image.AsBGRA8();
	double Seconds = 0.0;
	FString Error;
	if (!UE::TextureSynthesis::Stylization::ReadBackRequestOutputTexture(InTexture, TArrayView<FColor>(Pixels.GetData(), static_cast<int32>(Pixels.Num())), Seconds, Error))
	{
		UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis: the readback of a %dx%d GPU image failed: %ls", InSize.X, InSize.Y, *Error);
		return FImage();
	}
	UE_LOGF(LogTextureSynthesis, Verbose, "Texture synthesis: a %dx%d GPU image read back in %.2f ms", InSize.X, InSize.Y, Seconds * 1000.0);
	return Image;
}

void WaitForReadbacks(double InTimeoutSeconds)
{
	TArray<UE::Tasks::FTask> Tasks;
	{
		FReadbacksInFlight& Readbacks = ReadbacksInFlight();
		UE::TUniqueLock Lock(Readbacks.Mutex);
		Tasks = MoveTemp(Readbacks.Tasks);
	}
	if (!Tasks.IsEmpty() && !UE::Tasks::Wait(Tasks, FTimespan::FromSeconds(FMath::Max(InTimeoutSeconds, 0.0))))
	{
		UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis: GPU image readbacks still run after %.0f s at shutdown", InTimeoutSeconds);

		// A later wait, as at module shutdown, still has to wait for what did not end.
		FReadbacksInFlight& Readbacks = ReadbacksInFlight();
		UE::TUniqueLock Lock(Readbacks.Mutex);
		for (const UE::Tasks::FTask& Task : Tasks)
		{
			if (!Task.IsCompleted())
			{
				Readbacks.Tasks.Add(Task);
			}
		}
	}
}
}

FTextureSynthesisGPUImage::FTextureSynthesisGPUImage(TRefCountPtr<IPooledRenderTarget> InTexture, EGammaSpace InGammaSpace)
	: Texture(MoveTemp(InTexture))
	, Size(Texture.IsValid() ? Texture->GetDesc().Extent : FIntPoint::ZeroValue)
	, GammaSpace(InGammaSpace)
{
	check(!Texture.IsValid() || Texture->GetDesc().Format == PF_B8G8R8A8);
}

FTextureSynthesisGPUImage::~FTextureSynthesisGPUImage()
{
	GPUImagePrivate::ReleaseOnRenderThread(MoveTemp(Texture));
}

bool FTextureSynthesisGPUImage::EnqueueCopyTo(TNotNull<UTexture*> InTexture) const
{
	check(IsInGameThread());
	FTextureResource* Resource = InTexture->GetResource();
	if (!Resource || !Texture.IsValid() || FMath::RoundToInt32(InTexture->GetSurfaceWidth()) != Size.X || FMath::RoundToInt32(InTexture->GetSurfaceHeight()) != Size.Y)
	{
		return false;
	}
	// The render command checks the RHI texture too; a texture object that already says another format fails here, where the caller can see it.
	const UTexture2D* Texture2D = Cast<UTexture2D>(InTexture);
	if (Texture2D && Texture2D->GetPixelFormat() != PF_B8G8R8A8)
	{
		return false;
	}
	// The resource is released by a render command enqueued after this one, so it is valid when this one runs.
	ENQUEUE_RENDER_COMMAND(TextureSynthesisCopyGPUImage)([Source = Texture, Resource](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* Destination = Resource->GetTextureRHI();
		if (!Destination || Destination->GetDesc().Extent != Source->GetDesc().Extent || Destination->GetDesc().Format != PF_B8G8R8A8)
		{
			UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis: a GPU image was not copied: the destination texture has no RHI texture of its size and format");
			return;
		}
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("TextureSynthesis.CopyGPUImage"));
		const FRDGTextureRef SourceTexture = GraphBuilder.RegisterExternalTexture(Source);
		const FRDGTextureRef DestinationTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(Destination, TEXT("TextureSynthesis.CopyDestination")));
		AddCopyTexturePass(GraphBuilder, SourceTexture, DestinationTexture, FRHICopyTextureInfo());
		// Materials sample the destination after the graph, and a readback samples the source.
		GraphBuilder.SetTextureAccessFinal(SourceTexture, ERHIAccess::SRVMask);
		GraphBuilder.SetTextureAccessFinal(DestinationTexture, ERHIAccess::SRVMask);
		GraphBuilder.Execute();
	});
	return true;
}

struct FTextureSynthesisGPUImage::FReadBackState
{
	FImage Image;
	bool bDone = false;
	TArray<TFunction<void(const FImage&)>> Callbacks;

	void Complete(FImage&& InImage)
	{
		check(IsInGameThread());
		// ReadBackNow completes a readback whose task is still running; the task's pixels then come too late.
		if (bDone)
		{
			return;
		}
		Image = MoveTemp(InImage);
		bDone = true;
		for (TFunction<void(const FImage&)>& Callback : TArray<TFunction<void(const FImage&)>>(MoveTemp(Callbacks)))
		{
			Callback(Image);
		}
	}
};

void FTextureSynthesisGPUImage::ReadBackAsync(TFunction<void(const FImage&)> InOnReadBack) const
{
	using namespace GPUImagePrivate;
	check(IsInGameThread());
	if (ReadBack.IsValid())
	{
		if (ReadBack->bDone)
		{
			InOnReadBack(ReadBack->Image);
		}
		else
		{
			ReadBack->Callbacks.Add(MoveTemp(InOnReadBack));
		}
		return;
	}
	++NumReadbacksStarted;
	const TSharedRef<FReadBackState> State = MakeShared<FReadBackState>();
	State->Callbacks.Add(MoveTemp(InOnReadBack));
	ReadBack = State;
	if (!GIsThreadedRendering)
	{
		// The game thread runs the render commands, so a task would wait for the thread that waits for it.
		State->Complete(GPUImagePrivate::ReadBack(Texture, Size, GammaSpace));
		return;
	}
	// The state, not this object, is shared with the task: a host may drop the image while its readback runs.
	const UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Source = Texture, ImageSize = Size, Gamma = GammaSpace, State]() mutable
	{
		FImage Image = GPUImagePrivate::ReadBack(Source, ImageSize, Gamma);
		ReleaseOnRenderThread(MoveTemp(Source));
		AsyncTask(ENamedThreads::GameThread, [State, Image = MoveTemp(Image)]() mutable
		{
			State->Complete(MoveTemp(Image));
		});
	}, LowLevelTasks::ETaskPriority::BackgroundNormal);
	TrackReadback(Task);
}

const FImage& FTextureSynthesisGPUImage::ReadBackNow() const
{
	check(IsInGameThread());
	if (ReadBack.IsValid() && ReadBack->bDone)
	{
		return ReadBack->Image;
	}
	if (!ReadBack.IsValid())
	{
		++GPUImagePrivate::NumReadbacksStarted;
		ReadBack = MakeShared<FReadBackState>();
	}
	// RunBlockingGraph's game-thread path: one graph, then FlushRenderingCommands.
	const TSharedRef<FReadBackState> State = ReadBack.ToSharedRef();
	State->Complete(GPUImagePrivate::ReadBack(Texture, Size, GammaSpace));
	return State->Image;
}

const FImage* FTextureSynthesisGPUImage::GetReadBackImage() const
{
	check(IsInGameThread());
	return ReadBack.IsValid() && ReadBack->bDone ? &ReadBack->Image : nullptr;
}

bool FTextureSynthesisGPUImage::IsReadBackStarted() const
{
	return ReadBack.IsValid();
}

int32 FTextureSynthesisGPUImage::GetNumReadbacksStarted()
{
	return GPUImagePrivate::NumReadbacksStarted.load();
}
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
TSharedPtr<const UE::TextureSynthesis::FTextureSynthesisGPUImage> UE::TextureSynthesis::Tests::MakeGPUImageForTests(const FImage& InImage)
{
	check(IsInGameThread());
	if (!FApp::CanEverRender() || !GDynamicRHI || InImage.GetNumPixels() <= 0)
	{
		return nullptr;
	}
	FImage Pixels;
	InImage.CopyTo(Pixels, ERawImageFormat::BGRA8, InImage.GammaSpace);
	TRefCountPtr<IPooledRenderTarget> Texture;
	ENQUEUE_RENDER_COMMAND(TextureSynthesisMakeGPUImageForTests)([&Texture, &Pixels](FRHICommandListImmediate& RHICmdList)
	{
		const FIntPoint Size(Pixels.SizeX, Pixels.SizeY);
		Texture = AllocatePooledTexture(FRDGTextureDesc::Create2D(Size, PF_B8G8R8A8, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV),
			TEXT("TextureSynthesis.GPUImageForTests"));
		RHICmdList.Transition(FRHITransitionInfo(Texture->GetRHI(), ERHIAccess::Unknown, ERHIAccess::CopyDest));
		RHICmdList.UpdateTexture2D(Texture->GetRHI(), 0, FUpdateTextureRegion2D(0, 0, 0, 0, Size.X, Size.Y), Size.X * sizeof(FColor), Pixels.RawData.GetData());
		RHICmdList.Transition(FRHITransitionInfo(Texture->GetRHI(), ERHIAccess::CopyDest, ERHIAccess::SRVMask));
	});
	FlushRenderingCommands();
	if (!Texture.IsValid())
	{
		return nullptr;
	}
	return MakeShared<const FTextureSynthesisGPUImage>(MoveTemp(Texture), InImage.GammaSpace);
}
#endif
