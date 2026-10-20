// Copyright Epic Games, Inc. All Rights Reserved.

#include "PixelInspectorSampler.h"
#include "PixelInspectorResult.h"
#include "PixelInspectorView.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "SceneViewExtension.h"
#include "SceneViewRenderStateAccess.h"
#include "FXRenderingUtils.h"
#include "SceneInterface.h"
#include "SceneUtils.h"
#include "UnrealClient.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "RHISurfaceDataConversion.h"
#include "RenderUtils.h"
#include "Math/Float16Color.h"
#include <atomic>


namespace PixelInspector
{
static constexpr int32 MaxBatchSize = 256;
/** Half-width of the final-color context grid shown by the panel and returned to scripting. */
static constexpr int32 ContextRadius = FinalColorContextGridSize / 2;
static constexpr int32 ContextCenterIndex = FinalColorContextGridSize * FinalColorContextGridSize / 2;

/** Immutable request inputs and render-thread outputs, shared with the game thread through atomic publication. */
struct FPixelSampleBatch
{
	int32 ViewportId = INDEX_NONE;
	/** Viewport size at submission; a resize invalidates the result. */
	FIntPoint ViewportSize;
	/** Caller order, duplicates preserved. */
	TArray<FIntPoint> Coordinates;
	/** Readable on the game thread after bComplete is acquired. */
	TArray<FPixelInspectorSample> Samples;
	FString Error;
	/** Game-thread cancellation; prevents capture or decoding while pending GPU copies drain. */
	std::atomic<bool> bCanceled{false};
	/** Set by the render thread when this request owns the staging buffers and can receive a frame. */
	std::atomic<bool> bArmed{false};
	/** Used to explain timeouts. */
	std::atomic<bool> bViewRendered{false};
	std::atomic<bool> bCaptureStarted{false};
	/** Release-publishes Samples and Error after readback retirement. */
	std::atomic<bool> bComplete{false};
};

FEditorViewportClient* FindViewport(int32 Id)
{
	if (GEditor)
	{
		for (FEditorViewportClient* Client : GEditor->GetAllViewportClients())
		{
			FSceneViewStateInterface* ViewState = Client->Viewport ? Client->ViewState.GetForWorld(Client->GetWorld()) : nullptr;
			if (ViewState && static_cast<int32>(ViewState->GetViewKey()) == Id)
			{
				return Client;
			}
		}
	}
	return nullptr;
}

/** Keep in sync with the deferred IsPostProcessingEnabled path, where after-pass callbacks are registered. */
static bool HasCapturePass(const FEngineShowFlags& Flags)
{
	return Flags.PostProcessing && !Flags.VisualizeDistanceFieldAO && !Flags.VisualizeShadingModels
		&& !Flags.VisualizeVolumetricCloudConservativeDensity && !Flags.ShaderComplexity && !Flags.VisualizeDOF;
}

static const TCHAR* UnsupportedCaptureError = TEXT("Pixel Inspector requires deferred rendering with full post-processing; minimal post-processing and depth-of-field visualization are unsupported.");

bool CanSampleViewport(const FEditorViewportClient& Client)
{
	return HasCapturePass(Client.EngineShowFlags)
		&& Client.GetScene() && Client.GetScene()->GetShadingPath() == EShadingPath::Deferred;
}

/** 8-bit UNorm formats whose bytes must be reinterpreted rather than sRGB-decoded when they hold material data. */
static bool IsUNorm8Format(EPixelFormat Format)
{
	return Format == PF_B8G8R8A8 || Format == PF_R8G8B8A8;
}

BEGIN_SHADER_PARAMETER_STRUCT(FPixelInspectorCopyPassParameters, )
	RDG_TEXTURE_ACCESS(Texture, ERHIAccess::CopySrc)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FPixelInspectorPackPassParameters, )
	RDG_TEXTURE_ACCESS(Source, ERHIAccess::CopySrc)
	RDG_TEXTURE_ACCESS(Packed, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()

/** AddEnqueueCopyPass, except the pass shares ownership of the readback so releasing the sampler is always safe. */
static void AddSharedReadbackCopyPass(FRDGBuilder& Graph, TSharedPtr<FRHIGPUTextureReadback, ESPMode::ThreadSafe> Readback,
	FRDGTextureRef Texture, FResolveRect Rect)
{
	FPixelInspectorCopyPassParameters* Parameters = Graph.AllocParameters<FPixelInspectorCopyPassParameters>();
	Parameters->Texture = Texture;
	Graph.AddPass(RDG_EVENT_NAME("PixelInspectorCopy(%s)", Texture->Name), Parameters, ERDGPassFlags::Readback,
		[Readback = MoveTemp(Readback), Texture, Rect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			Readback->EnqueueCopy(RHICmdList, Texture->GetRHI(), Rect);
		});
}

/** Render-thread-owned readbacks, independent of scene request pointers and Slate widget ownership. */
class FPixelSamplerExtension : public FSceneViewExtensionBase
{
public:
	FPixelSamplerExtension(const FAutoRegister& AutoRegister) : FSceneViewExtensionBase(AutoRegister) {}

	/** Whether render-thread capture or readback work still needs game-thread polling. */
	std::atomic<bool> bHasWork{false};

	/** Queue replacement work, draining any canceled batch before reusing its resources. */
	void Queue(TSharedPtr<FPixelSampleBatch, ESPMode::ThreadSafe> InBatch)
	{
		check(IsInRenderingThread());
		Next = MoveTemp(InBatch);
		bHasWork.store(true);
		Poll();
	}

	/** Retire ready readbacks and arm queued work without waiting for the GPU. */
	void Poll()
	{
		check(IsInRenderingThread());
		if (Current && (bFinalCaptured || Current->bCanceled.load()))
		{
			for (FChannel& Channel : Channels)
			{
				if (Channel.bCopied && !Channel.Readback->IsReady())
				{
					return;
				}
			}
			if (!Current->bCanceled.load() && Current->Error.IsEmpty())
			{
				Decode();
			}
			Current->bComplete.store(true, std::memory_order_release);
			Current.Reset();
		}
		if (!Current && Next)
		{
			Current = MoveTemp(Next);
			bFinalCaptured = false;
			for (FChannel& Channel : Channels)
			{
				Channel.bCopied = false;
				Channel.ViewRect = FIntRect(0, 0, 0, 0);
			}
			Current->bArmed.store(true, std::memory_order_release);
		}
		bHasWork.store(Current.IsValid() || Next.IsValid());
	}

	/** Drain and release GPU resources during exit, before rendering and the RHI shut down. */
	void Shutdown(FRHICommandListImmediate& RHICmdList)
	{
		check(IsInRenderingThread());
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		ReleaseResources();
	}

	/** Drop this extension's readback references; copy passes still in flight hold their own. */
	void ReleaseResources()
	{
		check(IsInRenderingThread());
		Current.Reset();
		Next.Reset();
		for (FChannel& Channel : Channels)
		{
			Channel.Readback.Reset();
		}
		bHasWork.store(false);
	}

	virtual void PreRenderView_RenderThread(FRDGBuilder& Graph, FSceneView& View) override
	{
		// Unlike after-pass callbacks, this also runs with minimal post-processing.
		for (const TSharedPtr<FPixelSampleBatch, ESPMode::ThreadSafe>& Request : { Current, Next })
		{
			if (Request && !Request->bCanceled.load() && View.State && static_cast<int32>(View.State->GetViewKey()) == Request->ViewportId)
			{
				Request->bViewRendered.store(true);
			}
		}
		if (Current && !bFinalCaptured && !Current->bCanceled.load() && View.State
			&& static_cast<int32>(View.State->GetViewKey()) == Current->ViewportId && !HasCapturePass(View.Family->EngineShowFlags))
		{
			// Recheck the actual rendered flags in case the configuration changed after Start.
			Current->Error = UnsupportedCaptureError;
			bFinalCaptured = true;
		}
	}

	virtual void SubscribeToPostProcessingPass(EPostProcessingPass Pass, const FSceneView& View,
		FAfterPassCallbackDelegateArray& Callbacks, bool bEnabled) override
	{
		if (!Current || Current->bCanceled.load() || !View.State || static_cast<int32>(View.State->GetViewKey()) != Current->ViewportId)
		{
			return;
		}
		// Final color contract: the tonemapped, anti-aliased scene color after the after-tonemapping material chain.
		// This callback runs even when DOF visualization is disabled, and precedes selection outlines, editor and
		// debug primitives, visualizations, HMD distortion, the screenshot mask and any upscale. The pre-tonemap HDR
		// color arrives alongside it as FPostProcessMaterialInputs::SceneColorBeforeTonemap, the exact slice the
		// tonemapper consumed, so no aliased material input slot is repurposed.
		if (Pass == EPostProcessingPass::VisualizeDepthOfField && !bFinalCaptured)
		{
			Callbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FPixelSamplerExtension::CaptureFinal));
		}
	}

private:
	enum class EChannel : uint8
	{
		Final,
		Scene,
		HDR,
		GBufferA,
		GBufferB,
		GBufferC,
		GBufferD,
		Count
	};

	/** One fixed-size reusable staging allocation and the source view rectangle for this batch. */
	struct FChannel
	{
		/** Shared with the copy pass that fills it, which can execute after this extension is released. */
		TSharedPtr<FRHIGPUTextureReadback, ESPMode::ThreadSafe> Readback;
		EPixelFormat Format = PF_Unknown;
		/** Format of the staging allocation; the readback does not reallocate on its own when the source changes. */
		EPixelFormat StorageFormat = PF_Unknown;
		FIntRect ViewRect = FIntRect(0, 0, 0, 0);
		bool bCopied = false;
		/** Valid only while Decode holds the readback lock. */
		uint8* Data = nullptr;
		int32 Pitch = 0;
	};

	FChannel Channels[static_cast<int32>(EChannel::Count)];
	TSharedPtr<FPixelSampleBatch, ESPMode::ThreadSafe> Current;
	TSharedPtr<FPixelSampleBatch, ESPMode::ThreadSafe> Next;
	/** Viewport-space rendered rectangle; accounts for letterboxing and resolution scaling. */
	FIntRect UnscaledRect;
	uint32 FrameNumber = 0;
	float PreExposure = 1.f;
	float Gamma = 1.f;
	/** Captured with the final-color buffer and retained until this batch is decoded. */
	EDisplayOutputFormat OutputDevice = EDisplayOutputFormat::SDR_sRGB;
	EDisplayColorGamut OutputGamut = EDisplayColorGamut::sRGB_D65;
	/** Whether GBuffer C alpha encodes indirect irradiance rather than material ambient occlusion. */
	bool bStaticLighting = false;
	bool bFinalCaptured = false;

	FChannel& GetChannel(EChannel Channel)
	{
		return Channels[static_cast<int32>(Channel)];
	}

	const FChannel& GetChannel(EChannel Channel) const
	{
		return Channels[static_cast<int32>(Channel)];
	}

	/** Map a viewport pixel center into a source view rectangle, accounting for letterbox offsets and scaling. */
	FIntPoint MapPixel(FIntPoint Pixel, const FIntRect& Rect) const
	{
		const FVector2D UV = (FVector2D(Pixel - UnscaledRect.Min) + FVector2D(0.5, 0.5)) / FVector2D(UnscaledRect.Size());
		return Rect.Min + FIntPoint(FMath::FloorToInt(UV.X * Rect.Width()), FMath::FloorToInt(UV.Y * Rect.Height()));
	}

	/** Pack only requested pixels (and final-color context) before readback, including from array slices. */
	void Copy(FRDGBuilder& Graph, EChannel Index, FRDGTextureRef Texture, const FIntRect& Rect, uint32 SourceSlice = 0)
	{
		if (!Texture || Texture->Desc.NumSamples != 1
			|| (Texture->Desc.Dimension != ETextureDimension::Texture2D && Texture->Desc.Dimension != ETextureDimension::Texture2DArray)
			|| SourceSlice >= Texture->Desc.ArraySize
			|| Rect.Width() <= 0 || Rect.Height() <= 0 || Rect.Min.X < 0 || Rect.Min.Y < 0
			|| Rect.Max.X > Texture->Desc.Extent.X || Rect.Max.Y > Texture->Desc.Extent.Y)
		{
			return;
		}
		// The generic raw converter asserts for unsupported formats; report unavailable channels instead.
		switch (Texture->Desc.Format)
		{
		case PF_B8G8R8A8: case PF_R8G8B8A8: case PF_A2B10G10R10: case PF_A2R10G10B10:
		case PF_FloatRGBA: case PF_FloatRGB: case PF_FloatR11G11B10: case PF_A32B32G32R32F:
			break;
		default:
			return;
		}
		FChannel& Channel = GetChannel(Index);
		Channel.Format = Texture->Desc.Format;
		Channel.ViewRect = Rect;
		const int32 Radius = Index == EChannel::Final ? ContextRadius : 0;
		const int32 TileSize = 2 * Radius + 1;
		// Fixed dimensions keep staging small and reusable, even for scattered samples.
		const FIntPoint PackedExtent(MaxBatchSize * TileSize, TileSize);
		TArray<FRHICopyTextureInfo> Copies;
		Copies.Reserve(Current->Coordinates.Num());
		for (int32 SampleIndex = 0; SampleIndex < Current->Coordinates.Num(); ++SampleIndex)
		{
			const FIntPoint Pixel = Current->Coordinates[SampleIndex];
			if (!UnscaledRect.Contains(Pixel))
			{
				continue;
			}
			const FIntPoint Center = MapPixel(Pixel, Rect);
			const FIntPoint TileMin = Center - FIntPoint(Radius, Radius);
			FIntRect CopyRect(TileMin, TileMin + FIntPoint(TileSize, TileSize));
			CopyRect.Clip(Rect);
			FRHICopyTextureInfo& CopyInfo = Copies.AddDefaulted_GetRef();
			CopyInfo.SourceSliceIndex = SourceSlice;
			CopyInfo.SourcePosition = FIntVector(CopyRect.Min.X, CopyRect.Min.Y, 0);
			const FIntPoint PackedMin = FIntPoint(SampleIndex * TileSize, 0) + CopyRect.Min - TileMin;
			CopyInfo.DestPosition = FIntVector(PackedMin.X, PackedMin.Y, 0);
			CopyInfo.Size = FIntVector(CopyRect.Width(), CopyRect.Height(), 1);
		}
		if (Copies.IsEmpty())
		{
			return;
		}
		const FRDGTextureRef Packed = Graph.CreateTexture(
			FRDGTextureDesc::Create2D(PackedExtent, Channel.Format, FClearValueBinding::None, TexCreate_ShaderResource), TEXT("PixelInspectorPacked"));
		FPixelInspectorPackPassParameters* Parameters = Graph.AllocParameters<FPixelInspectorPackPassParameters>();
		Parameters->Source = Texture;
		Parameters->Packed = Packed;
		Graph.AddPass(RDG_EVENT_NAME("PixelInspectorPack(%s)", Texture->Name), Parameters, ERDGPassFlags::Copy,
			[Texture, Packed, Copies = MoveTemp(Copies)](FRHICommandList& RHICmdList)
			{
				for (const FRHICopyTextureInfo& CopyInfo : Copies)
				{
					RHICmdList.CopyTexture(Texture->GetRHI(), Packed->GetRHI(), CopyInfo);
				}
			});
		if (!Channel.Readback || Channel.StorageFormat != Channel.Format)
		{
			Channel.Readback = MakeShared<FRHIGPUTextureReadback, ESPMode::ThreadSafe>(TEXT("PixelInspectorBatch"));
			Channel.StorageFormat = Channel.Format;
		}
		Channel.Readback->ResetReady();
		AddSharedReadbackCopyPass(Graph, Channel.Readback, Packed, FResolveRect(0, 0, PackedExtent.X, PackedExtent.Y));
		Channel.bCopied = true;
	}

	void Copy(FRDGBuilder& Graph, EChannel Index, const FScreenPassTextureSlice& Slice)
	{
		if (Slice.IsValid())
		{
			Copy(Graph, Index, Slice.TextureSRV->Desc.Texture, Slice.ViewRect, Slice.TextureSRV->Desc.FirstArraySlice);
		}
	}

	/** Capture all channels and frame metadata in one render-thread callback, returning the unchanged scene color. */
	FScreenPassTexture CaptureFinal(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
	{
		if (!Current || bFinalCaptured || Current->bCanceled.load())
		{
			return Inputs.ReturnUntouchedSceneColorForPostProcessing(Graph);
		}
		bFinalCaptured = true;
		Current->bCaptureStarted.store(true);
		UnscaledRect = View.UnscaledViewRect;
		FrameNumber = View.Family->FrameNumber;
		PreExposure = UE::SceneViewRenderStateAccess::GetPreExposure(View);
		bStaticLighting = IsStaticLightingAllowed();
		Copy(Graph, EChannel::Final, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
		const EPixelFormat FinalFormat = GetChannel(EChannel::Final).Format;
		// Match the gamma-only fallback in IsPostProcessingEnabled and DoShowFlagsForceTonemapperGammaOnly.
		const FEngineShowFlags& ShowFlags = View.Family->EngineShowFlags;
		const bool bPostProcessingEnabled = (GetFeatureLevelShadingPath(View.GetFeatureLevel()) == EShadingPath::Deferred)
			? ShowFlags.PostProcessing &&
				!ShowFlags.VisualizeDistanceFieldAO &&
				!ShowFlags.VisualizeShadingModels &&
				!ShowFlags.VisualizeVolumetricCloudConservativeDensity &&
				!ShowFlags.ShaderComplexity
			: ShowFlags.PostProcessing && !ShowFlags.ShaderComplexity && IsMobileHDR();
		const bool bGammaOnly = !bPostProcessingEnabled || !ShowFlags.Tonemapper;
		OutputDevice = bGammaOnly ? EDisplayOutputFormat::SDR_sRGB : View.Family->RenderTarget->GetDisplayOutputFormat();
		OutputGamut = View.Family->RenderTarget->GetDisplayColorGamut();
		// The raw surface converter already linearizes 8-bit SDR. HDR must reach DecodeFinalColor encoded.
		Gamma = IsUNorm8Format(FinalFormat) ? 1.f : View.Family->RenderTarget->GetDisplayGamma();
		Copy(Graph, EChannel::HDR, Inputs.SceneColorBeforeTonemap);
		const TRDGUniformBufferRef<FSceneTextureUniformParameters> Uniform = Inputs.SceneTextures.SceneTextures.GetUniformBuffer();
		if (Uniform)
		{
			const TRDGParameterStruct<FSceneTextureUniformParameters>& Textures = Uniform->GetParameters();
			const FIntRect ViewRect = UE::FXRenderingUtils::GetRawViewRectUnsafe(View);
			Copy(Graph, EChannel::Scene, Textures->SceneColorTexture, ViewRect);
			// Exclude material overrides from view modes. Colors remain available.
			// AO overrides and debug color/roughness ranges are not checked here.
			const bool bOriginalMaterials = ShowFlags.Materials && ShowFlags.Lighting && !ShowFlags.PathTracing
				&& !ShowFlags.Wireframe && !View.Family->UseDebugViewPS()
				&& View.DiffuseOverrideParameter == FVector4f(0, 0, 0, 1)
				&& View.SpecularOverrideParameter == FVector4f(0, 0, 0, 1)
				&& View.NormalOverrideParameter == FVector4f(0, 0, 0, 1)
				&& View.RoughnessOverrideParameter == FVector2f(0, 1);
			if (bOriginalMaterials && (!Substrate::IsSubstrateEnabled() || Substrate::IsSubstrateBlendableGBufferEnabled(View.GetShaderPlatform())))
			{
				const FRDGTextureRef GBuffers[] = { Textures->GBufferATexture, Textures->GBufferBTexture, Textures->GBufferCTexture, Textures->GBufferDTexture };
				const EChannel GBufferChannels[] = { EChannel::GBufferA, EChannel::GBufferB, EChannel::GBufferC, EChannel::GBufferD };
				for (int32 Index = 0; Index < UE_ARRAY_COUNT(GBuffers); ++Index)
				{
					// Scene uniform parameters use 1x1 fallback textures when a buffer is unavailable.
					if (GBuffers[Index] && Textures->SceneColorTexture && GBuffers[Index]->Desc.Extent == Textures->SceneColorTexture->Desc.Extent)
					{
						Copy(Graph, GBufferChannels[Index], GBuffers[Index], ViewRect);
					}
				}
			}
		}
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(Graph);
	}

	/** Decode one packed pixel; callers only read cells copied from inside the rendered view. */
	bool Read(EChannel Index, FIntPoint Position, FLinearColor& Color, bool bLinearize = true) const
	{
		const FChannel& Channel = GetChannel(Index);
		if (!Channel.Data)
		{
			return false;
		}
		const uint32 Bytes = GPixelFormats[Channel.Format].BlockBytes;
		uint8* Pixel = Channel.Data + (Position.Y * Channel.Pitch + Position.X) * Bytes;
		// Material data and HDR output are encoded values, not sRGB colors.
		if (!bLinearize && IsUNorm8Format(Channel.Format))
		{
			const FColor Raw = Channel.Format == PF_B8G8R8A8
				? *reinterpret_cast<const FColor*>(Pixel)
				: FColor(Pixel[0], Pixel[1], Pixel[2], Pixel[3]);
			Color = Raw.ReinterpretAsLinear();
			return true;
		}
		return ConvertRAWSurfaceDataToFLinearColor(Channel.Format, 1, 1, Pixel, Bytes, &Color, FReadSurfaceDataFlags(RCM_MinMax));
	}

	/** Lock ready readbacks, build ordered snapshots with validity flags, then unlock every mapped channel. */
	void Decode()
	{
		for (FChannel& Channel : Channels)
		{
			if (Channel.bCopied)
			{
				Channel.Data = static_cast<uint8*>(Channel.Readback->Lock(Channel.Pitch));
			}
		}
		const FChannel& Final = GetChannel(EChannel::Final);
		const bool bFinalOutputHDR = OutputDevice == EDisplayOutputFormat::HDR_ST2084
			|| OutputDevice == EDisplayOutputFormat::HDR_ACES_2000nit_ST2084_DEPRECATED
			|| OutputDevice == EDisplayOutputFormat::HDR_scRGB
			|| OutputDevice == EDisplayOutputFormat::HDR_ACES_2000nit_ScRGB_DEPRECATED;
		const FChannel& HDR = GetChannel(EChannel::HDR);
		const EChannel GBufferChannels[] = { EChannel::GBufferA, EChannel::GBufferB, EChannel::GBufferC, EChannel::GBufferD };
		for (int32 SampleIndex = 0; SampleIndex < Current->Coordinates.Num(); ++SampleIndex)
		{
			const FIntPoint Pixel = Current->Coordinates[SampleIndex];
			FPixelInspectorSample Sample;
			Sample.ViewportId = Current->ViewportId;
			Sample.ViewportSize = Current->ViewportSize;
			Sample.ViewRect = UnscaledRect;
			Sample.Coordinate = Pixel;
			Sample.FrameNumber = FrameNumber;
			Sample.PreExposure = PreExposure;
			Sample.FinalColorViewSize = Final.ViewRect.Size();
			if (!UnscaledRect.Contains(Pixel))
			{
				// A letterbox pixel does not invalidate the rest of the batch.
				Sample.FinalColorContext.Init(FLinearColor::Black, FinalColorContextGridSize * FinalColorContextGridSize);
				Sample.FinalColorContextValid.Init(false, FinalColorContextGridSize * FinalColorContextGridSize);
				Current->Samples.Add(MoveTemp(Sample));
				continue;
			}
			if (!Final.bCopied || !GetChannel(EChannel::Scene).bCopied || !HDR.bCopied)
			{
				Current->Error = TEXT("Pixel Inspector could not copy all color buffers for this renderer configuration.");
				break;
			}
			PixelInspectorResult Decoded;
			Decoded.PreExposure = PreExposure;
			Decoded.OneOverPreExposure = PreExposure > 0.f ? 1.f / PreExposure : 1.f;
			TArray<FLinearColor> Colors;
			const FIntPoint Center = MapPixel(Pixel, Final.ViewRect);
			bool bColorValid = true;
			for (int32 Y = -ContextRadius; Y <= ContextRadius; ++Y)
			{
				for (int32 X = -ContextRadius; X <= ContextRadius; ++X)
				{
					const FIntPoint Position = Center + FIntPoint(X, Y);
					const bool bInside = Final.ViewRect.Contains(Position);
					FLinearColor Color = FLinearColor::Black;
					const FIntPoint PackedPosition(SampleIndex * FinalColorContextGridSize + X + ContextRadius, Y + ContextRadius);
					bColorValid &= !bInside || Read(EChannel::Final, PackedPosition, Color, !bFinalOutputHDR);
					Colors.Add(Color);
					Sample.FinalColorContextValid.Add(bInside);
				}
			}
			Decoded.DecodeFinalColor(Colors, Gamma, EnumHasAnyFlags(GetPixelFormatValidChannels(Final.Format), EPixelFormatChannelFlags::A),
				OutputDevice, OutputGamut);
			Sample.FinalColorContext = MoveTemp(Decoded.FinalColor);
			Sample.FinalColor = Sample.FinalColorContext[ContextCenterIndex];
			FLinearColor SceneColor;
			FLinearColor HDRColor;
			bColorValid &= Read(EChannel::Scene, FIntPoint(SampleIndex, 0), SceneColor);
			bColorValid &= Read(EChannel::HDR, FIntPoint(SampleIndex, 0), HDRColor);
			if (!bColorValid)
			{
				Current->Error = TEXT("Pixel Inspector could not read all color buffers for this renderer configuration.");
				break;
			}
			Colors = { SceneColor };
			Decoded.DecodeSceneColorBeforePostProcessing(Colors);
			Colors = { HDRColor };
			Decoded.DecodeSceneColorBeforeToneMap(Colors, EnumHasAnyFlags(GetPixelFormatValidChannels(HDR.Format), EPixelFormatChannelFlags::A));
			Sample.SceneColorBeforePostProcessing = Decoded.SceneColorBeforePostProcessing;
			Sample.SceneColorBeforeTonemap = Decoded.SceneColorBeforeTonemap;
			Sample.LuminanceBeforeTonemap = Decoded.LuminanceBeforeTonemap;
			FLinearColor Material[4] = { FLinearColor::Black, FLinearColor::Black, FLinearColor::Black, FLinearColor::Black };
			Sample.bGBufferValid = true;
			bool bDValid = false;
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(GBufferChannels); ++Index)
			{
				const bool bRead = Read(GBufferChannels[Index], FIntPoint(SampleIndex, 0), Material[Index], false);
				if (Index < 3)
				{
					Sample.bGBufferValid &= bRead;
				}
				else
				{
					bDValid = bRead;
				}
			}
			if (Sample.bGBufferValid)
			{
				const EPixelFormat FormatB = GetChannel(EChannel::GBufferB).Format;
				const EPixelFormat FormatC = GetChannel(EChannel::GBufferC).Format;
				if (IsUNorm8Format(FormatB) && IsUNorm8Format(FormatC))
				{
					TArray<FLinearColor> BufferA = { Material[0] };
					TArray<FColor> BufferBCD = { Material[1].ToFColor(false), Material[2].ToFColor(false), Material[3].ToFColor(false) };
					Decoded.DecodeBufferData(BufferA, BufferBCD, bStaticLighting);
				}
				else if (FormatB == PF_FloatRGBA && FormatC == PF_FloatRGBA)
				{
					TArray<FFloat16Color> BufferA = { FFloat16Color(Material[0]) };
					TArray<FFloat16Color> BufferBCD = { FFloat16Color(Material[1]), FFloat16Color(Material[2]), FFloat16Color(Material[3]) };
					Decoded.DecodeBufferData(BufferA, BufferBCD, bStaticLighting);
				}
				else
				{
					Sample.bGBufferValid = false;
				}
			}
			if (Sample.bGBufferValid)
			{
				Sample.Normal = Decoded.Normal;
				Sample.PerObjectGBufferData = Decoded.PerObjectGBufferData;
				Sample.Metallic = Decoded.Metallic;
				Sample.Specular = Decoded.Specular;
				Sample.Roughness = Decoded.Roughness;
				Sample.MaterialShadingModel = Decoded.ShadingModel;
				Sample.SelectiveOutputMask = Decoded.SelectiveOutputMask;
				Sample.BaseColor = Decoded.BaseColor;
				Sample.IndirectIrradiance = Decoded.IndirectIrradiance;
				Sample.AmbientOcclusion = Decoded.AmbientOcclusion;
				// The legacy Eye decoder does not match the current shader layout.
				Sample.bCustomDataValid = bDValid && (Decoded.ShadingModel == MSM_Subsurface || Decoded.ShadingModel == MSM_PreintegratedSkin
					|| Decoded.ShadingModel == MSM_TwoSidedFoliage || Decoded.ShadingModel == MSM_SubsurfaceProfile
					|| Decoded.ShadingModel == MSM_ClearCoat || Decoded.ShadingModel == MSM_Hair || Decoded.ShadingModel == MSM_Cloth);
				if (Sample.bCustomDataValid)
				{
					Sample.SubSurfaceColor = Decoded.SubSurfaceColor;
					Sample.SubsurfaceProfile = Decoded.ShadingModel == MSM_SubsurfaceProfile ? Decoded.SubsurfaceProfile : FVector::ZeroVector;
					Sample.Opacity = Decoded.Opacity;
					Sample.ClearCoat = Decoded.ClearCoat;
					Sample.ClearCoatRoughness = Decoded.ClearCoatRoughness;
					Sample.WorldNormal = Decoded.WorldNormal;
					Sample.BackLit = Decoded.BackLit;
					Sample.Cloth = Decoded.Cloth;
				}
			}
			Sample.bIsValid = true;
			Current->Samples.Add(MoveTemp(Sample));
		}
		for (FChannel& Channel : Channels)
		{
			if (Channel.Data)
			{
				Channel.Readback->Unlock();
			}
			Channel.Data = nullptr;
		}
	}
};
} // namespace PixelInspector

namespace PixelInspector
{
/** Release a retired client's staging resources synchronously; only valid during engine shutdown. */
static void ReleaseSamplerAtExit(TSharedPtr<FPixelSamplerExtension, ESPMode::ThreadSafe> Extension)
{
	ENQUEUE_RENDER_COMMAND(ShutdownPixelSampler)(
		[KeepAlive = MoveTemp(Extension)](FRHICommandListImmediate& RHICmdList)
		{
			KeepAlive->Shutdown(RHICmdList);
		});
	FlushRenderingCommands();
}

FPixelSampler::~FPixelSampler()
{
	Cancel();
	if (!Extension)
	{
		return;
	}
	if (IsEngineExitRequested())
	{
		ReleaseSamplerAtExit(MoveTemp(Extension));
		return;
	}
	// Copy passes share ownership of their readbacks, so releasing here cannot free a readback that parallel RDG
	// execution or RHI submission still uses. Release on the render thread, after any queued polls.
	ENQUEUE_RENDER_COMMAND(ReleasePixelSampler)(
		[KeepAlive = MoveTemp(Extension)](FRHICommandListImmediate&)
		{
			KeepAlive->ReleaseResources();
		});
}

FString FPixelSampler::Start(int32 ViewportId, const TArray<FIntPoint>& Coordinates, bool bRenderIfNeeded)
{
	check(IsInGameThread());
	if (IsSampling())
	{
		return TEXT("A Pixel Inspector sample is already pending. Await it or cancel sampling first.");
	}
	FEditorViewportClient* Target = FindViewport(ViewportId);
	if (!Target)
	{
		return TEXT("Viewport not found. The viewport may have closed or changed worlds.");
	}
	if (Coordinates.IsEmpty() || Coordinates.Num() > MaxBatchSize)
	{
		return FString::Printf(TEXT("Supply between 1 and %d pixel coordinates."), MaxBatchSize);
	}
	const FIntPoint Size = Target->Viewport->GetSizeXY();
	for (FIntPoint Pixel : Coordinates)
	{
		if (Pixel.X < 0 || Pixel.Y < 0 || Pixel.X >= Size.X || Pixel.Y >= Size.Y)
		{
			return TEXT("Pixel coordinate is outside the viewport.");
		}
	}
	if (!CanSampleViewport(*Target))
	{
		return UnsupportedCaptureError;
	}
	if (!Target->IsRealtime() && !bRenderIfNeeded)
	{
		return TEXT("Viewport is paused and a one-time draw was not requested.");
	}
	if (!Extension)
	{
		Extension = FSceneViewExtensions::NewExtension<FPixelSamplerExtension>();
	}
	Batch = MakeShared<FPixelSampleBatch, ESPMode::ThreadSafe>();
	Batch->ViewportId = ViewportId;
	Batch->ViewportSize = Size;
	Batch->Coordinates = Coordinates;
	StartTime = FPlatformTime::Seconds();
	bDrawIfNeeded = bRenderIfNeeded;
	bDrawIssued = false;
	ENQUEUE_RENDER_COMMAND(QueuePixelBatch)(
		[KeepAlive = Extension, Request = Batch](FRHICommandListImmediate&)
		{
			KeepAlive->Queue(Request);
		});
	return FString();
}

void FPixelSampler::Cancel()
{
	check(IsInGameThread());
	if (Batch)
	{
		Batch->bCanceled.store(true);
		Batch.Reset();
	}
}

bool FPixelSampler::NeedsPolling() const
{
	return Extension && (Batch || Extension->bHasWork.load());
}

EPixelSampleOutcome FPixelSampler::Poll(TArray<FPixelInspectorSample>& OutSamples, FString& OutError)
{
	check(IsInGameThread());
	if (NeedsPolling())
	{
		ENQUEUE_RENDER_COMMAND(PollPixelBatch)(
			[KeepAlive = Extension](FRHICommandListImmediate&)
			{
				KeepAlive->Poll();
			});
	}
	if (!Batch)
	{
		return EPixelSampleOutcome::Pending;
	}
	EPixelSampleOutcome Outcome = EPixelSampleOutcome::Pending;
	FEditorViewportClient* Target = FindViewport(Batch->ViewportId);
	if (!Target)
	{
		OutError = TEXT("Inspected viewport closed before sampling completed.");
		Outcome = EPixelSampleOutcome::Stale;
	}
	else if (Target->Viewport->GetSizeXY() != Batch->ViewportSize)
	{
		OutError = TEXT("Inspected viewport resized before sampling completed.");
		Outcome = EPixelSampleOutcome::Stale;
	}
	else if (Batch->bComplete.load(std::memory_order_acquire))
	{
		OutError = MoveTemp(Batch->Error);
		OutSamples = MoveTemp(Batch->Samples);
		Outcome = OutError.IsEmpty() ? EPixelSampleOutcome::Completed : EPixelSampleOutcome::Failed;
	}
	else if (FPlatformTime::Seconds() - StartTime > 10.0)
	{
		if (!Batch->bArmed.load(std::memory_order_acquire))
		{
			OutError = TEXT("Pixel Inspector timed out waiting for previous GPU readbacks to drain.");
		}
		else if (Batch->bCaptureStarted.load())
		{
			OutError = TEXT("Pixel Inspector timed out waiting for captured GPU readbacks to complete.");
		}
		else if (Batch->bViewRendered.load())
		{
			OutError = TEXT("Pixel Inspector timed out: the target view rendered but did not reach the capture point for its configuration.");
		}
		else
		{
			OutError = TEXT("Pixel Inspector timed out: the target view never rendered (it may be hidden, minimized or throttled).");
		}
		Outcome = EPixelSampleOutcome::TimedOut;
	}
	else if (bDrawIfNeeded && !bDrawIssued && !Target->IsRealtime() && Batch->bArmed.load(std::memory_order_acquire))
	{
		bDrawIssued = true;
		Target->Viewport->Draw();
	}
	if (Outcome != EPixelSampleOutcome::Pending)
	{
		Cancel();
	}
	return Outcome;
}
} // namespace PixelInspector
