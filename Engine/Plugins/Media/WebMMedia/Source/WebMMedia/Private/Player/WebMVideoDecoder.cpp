// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebMVideoDecoder.h"

#if WITH_WEBM_LIBS

#include "WebMMediaPrivate.h"
#include "WebMMediaFrame.h"
#include "WebMMediaTextureSample.h"
#include "WebMSamplesSink.h"
#include "MediaShaders.h"
#include "PipelineStateCache.h"
#include "RHIStaticStates.h"
#include "Containers/DynamicRHIResourceArray.h"
#include "RHIResourceUtils.h"

namespace
{
	/**
	* RHI resources for rendering texture to polygon.
	*/
	class FMoviePlaybackResources
		: public FRenderResource
	{
	public:

		FVertexDeclarationRHIRef VertexDeclarationRHI;
		FBufferRHIRef VertexBufferRHI;

		virtual ~FMoviePlaybackResources() { }

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override
		{
			FVertexDeclarationElementList Elements;
			uint16 Stride = sizeof(FMediaElementVertex);
			Elements.Add(FVertexElement(0, STRUCT_OFFSET(FMediaElementVertex, Position), VET_Float4, 0, Stride));
			Elements.Add(FVertexElement(0, STRUCT_OFFSET(FMediaElementVertex, TextureCoordinate), VET_Float2, 1, Stride));
			VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);

			const FMediaElementVertex Vertices[] =
			{
				FMediaElementVertex(FVector4f(-1.0f,  1.0f, 1.0f, 1.0f), FVector2f(0.0f, 0.0f)),
				FMediaElementVertex(FVector4f( 1.0f,  1.0f, 1.0f, 1.0f), FVector2f(1.0f, 0.0f)),
				FMediaElementVertex(FVector4f(-1.0f, -1.0f, 1.0f, 1.0f), FVector2f(0.0f, 1.0f)),
				FMediaElementVertex(FVector4f( 1.0f, -1.0f, 1.0f, 1.0f), FVector2f(1.0f, 1.0f)),
			};

			VertexBufferRHI = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("FMoviePlaybackResources"), EBufferUsageFlags::Static, MakeConstArrayView(Vertices));
		}

		virtual void ReleaseRHI() override
		{
			VertexDeclarationRHI.SafeRelease();
			VertexBufferRHI.SafeRelease();
		}
	};

	/** Singleton instance of the RHI resources. */
	TGlobalResource<FMoviePlaybackResources> GMoviePlayerResources;
}

FWebMVideoDecoder::FWebMVideoDecoder(IWebMSamplesSink& InSamples)
	: VideoSamplePool(new FWebMMediaTextureSamplePool)
	, Samples(InSamples)
	, Codec(ECodec::Unknown)
	, CurrentSequenceIndex(0)
	, bTexturesCreated(false)
	, bIsInitialized(false)
{
}

FWebMVideoDecoder::~FWebMVideoDecoder()
{
	Close();
}

bool FWebMVideoDecoder::Initialize(const char* CodecName)
{
	Close();
	return InitializeInternal(FString(CodecName));
}

bool FWebMVideoDecoder::InitializeInternal(FString InCodecName)
{
	const int32 NumOfThreads = 1;
	CodecConfig.threads = NumOfThreads;
	CodecConfig.w = 0;
	CodecConfig.h = 0;
	if (InCodecName.Equals(TEXT("V_VP8")))
	{
		verify(vpx_codec_dec_init(&Context, vpx_codec_vp8_dx(), &CodecConfig, /*VPX_CODEC_USE_FRAME_THREADING*/ 0) == 0);
		Codec = ECodec::VP8;
	}
	else if (InCodecName.Equals(TEXT("V_VP9")))
	{
		verify(vpx_codec_dec_init(&Context, vpx_codec_vp9_dx(), &CodecConfig, /*VPX_CODEC_USE_FRAME_THREADING*/ 0) == 0);
		Codec = ECodec::VP9;
	}
	else
	{
		UE_LOG(LogWebMMedia, Display, TEXT("Unsupported video codec: %s"), *InCodecName);
		Codec = ECodec::Unknown;
		return false;
	}
	bIsInitialized = true;
	return true;
}

void FWebMVideoDecoder::DecodeVideoFramesAsync(const TArray<TSharedPtr<FWebMFrame, ESPMode::ThreadSafe>>& VideoFrames)
{
	static bool bUseRenderThread = FPlatformMisc::UseRenderThread();
	if (bUseRenderThread)
	{
		FGraphEventArray Prerequisites;
		if (VideoDecodingTask)
		{
			Prerequisites.Emplace(VideoDecodingTask);
		}
		VideoDecodingTask = FFunctionGraphTask::CreateAndDispatchWhenReady([this, VideoFrames]()
			{
				DoDecodeVideoFrames(VideoFrames);
			}, TStatId(), &Prerequisites, ENamedThreads::AnyThread);
	}
	else
	{
		DoDecodeVideoFrames(VideoFrames);
	}
}

bool FWebMVideoDecoder::IsBusy() const
{
	return VideoDecodingTask && !VideoDecodingTask->IsComplete();
}

void FWebMVideoDecoder::DoDecodeVideoFrames(const TArray<TSharedPtr<FWebMFrame, ESPMode::ThreadSafe>>& VideoFrames)
{
	auto CreateDecoder = [&](const FString& InCodec) -> bool
	{
		if (bIsInitialized)
		{
			// If we have a decoder then we need to save it since its video frames
			// may still be referenced by the image conversion RHI task.
			FScopeLock lock(&PreviousContextsLock);
			PreviousContexts.Emplace(Context);
			FMemory::Memzero(Context);
			bIsInitialized = false;
		}
		return InitializeInternal(InCodec);
	};
	for (const TSharedPtr<FWebMFrame, ESPMode::ThreadSafe>& VideoFrame : VideoFrames)
	{
		if (!bIsInitialized)
		{
			if (VideoFrame->CodecName.IsEmpty())
			{
				UE_LOG(LogWebMMedia, Display, TEXT("No codec specified to initialize the codec lazily"));
				Samples.ReportVideoDecodingError(TEXT("No codec specified to initialize the codec lazily"));
				return;
			}
		}
		if (VideoFrame->CodecName.Len())
		{
			if (!CreateDecoder(VideoFrame->CodecName))
			{
				UE_LOG(LogWebMMedia, Display, TEXT("Failed to create codec lazily"));
				Samples.ReportVideoDecodingError(TEXT("Failed to create codec lazily"));
				return;
			}
		}

		// Change in sequence?
		if (VideoFrame->SequenceIndex != CurrentSequenceIndex)
		{
			if (!CreateDecoder(Codec == ECodec::VP8 ? TEXT("V_VP8"): TEXT("V_VP9")))
			{
				Samples.ReportVideoDecodingError(TEXT("Failed to reset codec"));
				return;
			}
			CurrentSequenceIndex = VideoFrame->SequenceIndex;
		}

		if (vpx_codec_decode(&Context, VideoFrame->Data.GetData(), VideoFrame->Data.Num(), nullptr, 0) != 0)
		{
			UE_LOG(LogWebMMedia, Display, TEXT("Error decoding video frame"));
			Samples.ReportVideoDecodingError(TEXT("Error decoding video frame"));
			return;
		}

		const void* ImageIter = nullptr;
		while (const vpx_image_t* Image = vpx_codec_get_frame(&Context, &ImageIter))
		{
			// We only handle 8 bit bitdepth for now.
			if (Image->bit_depth > 8)
			{
				UE_LOG(LogWebMMedia, Display, TEXT("%d bit video frames are not supported"), Image->bit_depth);
				Samples.ReportVideoDecodingError(FString::Printf(TEXT("%d bit video frames are not supported"), Image->bit_depth));
				return;
			}
			FWebMVideoDecoder* Self = this;
			if (!bTexturesCreated)
			{
				// First creation of conversion textures
				/*
					NOTE: If there is playback of a movie with several video tracks and switching between them
					      on the fly is intended, then the conversion texture may need to be resized if the new
					      track video is larger than what we had before.
				*/
				bTexturesCreated = true;
				ENQUEUE_RENDER_COMMAND(WebMMediaPlayerCreateTextures)(
					[Self, Image](FRHICommandListImmediate& RHICmdList)
					{
						Self->CreateTextures(RHICmdList, Image);
					});
			}

			TSharedRef<FWebMMediaTextureSample, ESPMode::ThreadSafe> VideoSample = VideoSamplePool->AcquireShared();

			VideoSample->Initialize(FIntPoint(Image->d_w, Image->d_h), FIntPoint(Image->d_w, Image->d_h), FMediaTimeStamp(VideoFrame->Time, VideoFrame->SequenceIndex), VideoFrame->Duration, VideoFrame->DecoderIndex);

			FConvertParams Params;
			Params.VideoSample = VideoSample;
			Params.Image = Image;
			ENQUEUE_RENDER_COMMAND(WebMMediaPlayerConvertYUVToRGB)(
				[Self, Params](FRHICommandListImmediate& RHICmdList)
				{
					Self->ConvertYUVToRGBAndSubmit(RHICmdList, Params);
				});
		}
	}
}

void FWebMVideoDecoder::CreateTextures(FRHICommandListBase& RHICmdList, const vpx_image_t* Image)
{
	const FRHITextureCreateDesc DecodedYDesc =
		FRHITextureCreateDesc::Create2D(TEXT("FWebMVideoDecoder_DecodedY"), Image->stride[0], Image->d_h, PF_G8);

	const FRHITextureCreateDesc DecodedUDesc =
		FRHITextureCreateDesc::Create2D(TEXT("FWebMVideoDecoder_DecodedU"), Image->stride[1], Image->d_h / 2, PF_G8);

	const FRHITextureCreateDesc DecodedVDesc =
		FRHITextureCreateDesc::Create2D(TEXT("FWebMVideoDecoder_DecodedV"), Image->stride[2], Image->d_h / 2, PF_G8);

	DecodedY = RHICmdList.CreateTexture(DecodedYDesc);
	DecodedU = RHICmdList.CreateTexture(DecodedUDesc);
	DecodedV = RHICmdList.CreateTexture(DecodedVDesc);
}

void FWebMVideoDecoder::Close()
{
	if (VideoDecodingTask && !VideoDecodingTask->IsComplete())
	{
		FTaskGraphInterface::Get().WaitUntilTaskCompletes(VideoDecodingTask);
	}

	// Make sure all compute shader decoding is done
	//
	// This function can also be called on a rendering thread (the streamer is ticked there during a startup movie, and decoder gets deleted on StartNextMovie()
	// if there are >1 movie queued). In this case we will ensure that the resources survive for one more frame after use by other means.
	if (IsInGameThread())
	{
		FlushRenderingCommands();
	}

	if (bIsInitialized)
	{
		vpx_codec_destroy(&Context);
		bIsInitialized = false;
	}
	ResetPendingDecoders();

	bTexturesCreated = false;
}

void FWebMVideoDecoder::ResetPendingDecoders()
{
	PreviousContextsLock.Lock();
	TArray<vpx_codec_ctx_t> prev;
	Swap(prev, PreviousContexts);
	PreviousContextsLock.Unlock();
	for(int32 i=0; i<prev.Num(); ++i)
	{
		vpx_codec_destroy(&prev[i]);
	}
}


void FWebMVideoDecoder::ConvertYUVToRGBAndSubmit(FRHICommandListImmediate& CommandList, const FConvertParams& Params)
{
	TSharedPtr<FWebMMediaTextureSample, ESPMode::ThreadSafe> VideoSample = Params.VideoSample;
	check(VideoSample.IsValid());
	const vpx_image_t* Image = Params.Image;

	VideoSample->CreateTexture(CommandList);

	// render video frame into output texture

	{
		const auto CopyTextureMemory = [Image](
			FRHICommandListImmediate& InCommandList,
			FRHITexture* RHITexture,
			int ImageIndex,
			int CopyHeight)
		{
			uint32 Stride = 0;
			unsigned char* TextureMemory = (unsigned char*)InCommandList.LockTexture2D(RHITexture, 0, RLM_WriteOnly, Stride, false);

			if (TextureMemory)
			{
				check(Stride >= (uint32)Image->stride[ImageIndex]);
				if (Stride == Image->stride[ImageIndex])
				{
					FMemory::Memcpy(TextureMemory, Image->planes[ImageIndex], Image->stride[ImageIndex] * CopyHeight);
				}
				else
				{
					for (int h = 0; h < CopyHeight; ++h)
					{
						FMemory::Memcpy(TextureMemory + h * Stride, Image->planes[ImageIndex] + h * Image->stride[ImageIndex], Image->stride[ImageIndex]);
					}
				}
				InCommandList.UnlockTexture2D(RHITexture, 0, false);
			}
		};

		// copy the Y plane out of the video buffer
		CopyTextureMemory(CommandList, DecodedY.GetReference(), 0, Image->d_h);

		// copy the U plane out of the video buffer
		CopyTextureMemory(CommandList, DecodedU.GetReference(), 1, Image->d_h / 2);

		// copy the V plane out of the video buffer
		CopyTextureMemory(CommandList, DecodedV.GetReference(), 2, Image->d_h / 2);

		FRHITexture* RenderTarget = VideoSample->GetTexture();
		CommandList.Transition(FRHITransitionInfo(RenderTarget, ERHIAccess::SRVGraphics, ERHIAccess::RTV));
		FRHIRenderPassInfo RPInfo(RenderTarget, ERenderTargetActions::Load_Store);
		CommandList.BeginRenderPass(RPInfo, TEXT("ConvertYUVtoRGBA"));
		{
			// configure media shaders
			auto ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);

			TShaderMapRef<FYUVConvertPS> PixelShader(ShaderMap);
			TShaderMapRef<FMediaShadersVS> VertexShader(ShaderMap);

			FGraphicsPipelineStateInitializer GraphicsPSOInit;
			{
				CommandList.ApplyCachedRenderTargets(GraphicsPSOInit);
				GraphicsPSOInit.BlendState = TStaticBlendStateWriteMask<CW_RGBA, CW_NONE, CW_NONE, CW_NONE, CW_NONE, CW_NONE, CW_NONE, CW_NONE>::GetRHI();
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<>::GetRHI();
				GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GMoviePlayerResources.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				GraphicsPSOInit.PrimitiveType = PT_TriangleStrip;
			}

			SetGraphicsPipelineState(CommandList, GraphicsPSOInit, 0);

			SetShaderParametersLegacyPS(CommandList, PixelShader, DecodedY->GetTexture2D(), DecodedU->GetTexture2D(), DecodedV->GetTexture2D(), FIntPoint(Image->d_w, Image->d_h), MediaShaders::YuvToRgbRec709Scaled, MediaShaders::YUVOffset8bits, true);

			// draw full-size quad
			CommandList.SetViewport(0, 0, 0.0f, Image->d_w, Image->d_h, 1.0f);
			CommandList.SetStreamSource(0, GMoviePlayerResources.VertexBufferRHI, 0);
			CommandList.DrawPrimitive(0, 2, 1);
		}
		CommandList.EndRenderPass();
		CommandList.Transition(FRHITransitionInfo(RenderTarget, ERHIAccess::RTV, ERHIAccess::SRVGraphics));

		Samples.AddVideoSampleFromDecodingThread(VideoSample.ToSharedRef());
		ResetPendingDecoders();
	}
}

#endif // WITH_WEBM_LIBS
