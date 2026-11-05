// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderBroker.h"

#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "SceneRendering.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"

#define LOCTEXT_NAMESPACE "RenderBroker"

static bool IsDepthTexture(const FRDGTextureDesc& Desc)
{
	return EnumHasAnyFlags(Desc.Flags, TexCreate_DepthStencilTargetable);
}

class FRenderResponseResampleCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRenderResponseResampleCS);
	SHADER_USE_PARAMETER_STRUCT(FRenderResponseResampleCS, FGlobalShader);

	class FValueType : SHADER_PERMUTATION_INT("VALUE_TYPE", 3);
	using FPermutationDomain = TShaderPermutationDomain<FValueType>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SourceTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D, OutputTexture)
		SHADER_PARAMETER(FIntPoint, SourceMin)
		SHADER_PARAMETER(FIntPoint, SourceSize)
		SHADER_PARAMETER(FIntPoint, OutputMin)
		SHADER_PARAMETER(FIntPoint, OutputSize)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	enum class EValueType : uint8
	{
		Float,
		Uint,
		Int,
	};

	/** How shaders read and write the texture: depth reads as float. */
	static EValueType GetValueType(const FRDGTextureDesc& Desc)
	{
		if (IsDepthTexture(Desc) || !IsInteger(Desc.Format))
		{
			return EValueType::Float;
		}

		switch (Desc.Format)
		{
		case PF_R32_SINT:
		case PF_R16_SINT:
		case PF_R16G16B16A16_SINT:
		case PF_R32G32B32_SINT:
		case PF_R8_SINT:
		case PF_R16G16_SINT:
			return EValueType::Int;
		default:
			return EValueType::Uint;
		}
	}

	/** Whether the resample shader can load the texels of a texture, so it can be resampled at all. */
	static bool CanResample(const FRDGTextureDesc& Desc)
	{
		return Desc.Format != PF_R64_UINT && (IsDepthTexture(Desc) || UE::PixelFormat::HasCapabilities(Desc.Format, EPixelFormatCapabilities::TextureLoad));
	}
};

IMPLEMENT_GLOBAL_SHADER(FRenderResponseResampleCS, "/Engine/Private/RenderResponseResample.usf", "MainCS", SF_Compute);

namespace UE::Renderer::Requests
{
	FBroker& FBroker::Get(const FSceneView& View)
	{
		check(View.Family && View.Family->bIsViewFamilyInfo);
		return *static_cast<FSceneRenderer*>(View.Family->GetSceneRenderer())->RenderBroker;
	}

	FBroker::FBroker(const FSceneViewFamily& InViewFamily)
		: ViewFamily(InViewFamily)
	{
		for (const TSharedRef<const FRequest>& Request : ViewFamily.RenderRequests)
		{
			// Requests for other render contexts are left to renders of those contexts. The same request may be added twice,
			// e.g. by two extensions; it is answered once.
			if (Request->Context != ViewFamily.RenderContext || FindSlot(*Request))
			{
				continue;
			}

			Slots.Emplace(Request);
		}

		OfferedRequests.Reserve(Slots.Num());
	}

	void FBroker::AddRequest(const TSharedRef<const FRequest>& Request)
	{
		check(IsInRenderingThread());

		// Offer returns views into OfferedRequests, which must not reallocate once anything is offered.
		if (!ensureMsgf(OfferedRequests.IsEmpty() && !bFinished, TEXT("Render request for %s is added after endpoints were offered."), *Request->Endpoint.ToString()))
		{
			return;
		}

		if (!FindSlot(*Request))
		{
			Slots.Emplace(Request);
			OfferedRequests.Reserve(Slots.Num());
		}
	}

	FBroker::FSlot* FBroker::FindSlot(const FRequest& Request)
	{
		return Slots.FindByPredicate([&Request](const FSlot& Slot) { return &Slot.Request.Get() == &Request; });
	}

	bool FBroker::TakePoolEntry(FSlot& Slot)
	{
		const FRequest& Request = *Slot.Request;
		// Without a pool, the request is only answered in the graph and needs no entry.
		if (Slot.bHasPoolEntry || !Private::HasResponsePool(Request))
		{
			return true;
		}

		TOptional<FResponse> Entry = Private::TakePoolEntry(Request);
		if (!Entry)
		{
			return false;
		}

		ensureMsgf(Entry->Buffers.IsEmpty(), TEXT("The response pool of a %s request holds buffers. Client-provided buffers are currently not (yet) supported."), *Request.Endpoint.ToString());
		Slot.PoolTextures = MoveTemp(Entry->Textures);
		Slot.bHasPoolEntry = true;
		return true;
	}

	FPendingResponse FBroker::MakePendingResponse(const FSlot& Slot) const
	{
		const FSlot& Served = Slot.ServedSlot != INDEX_NONE ? Slots[Slot.ServedSlot] : Slot;

		FPendingResponse Response;
		Response.FrameNumber = ViewFamily.FrameCounter;
		Response.RequestParameters = Served.Request->Parameters;
		return Response;
	}

	void FBroker::FailSlot(FSlot& Slot, EResultCode ResultCode, FText Reason)
	{
		Slot.Response = MakePendingResponse(Slot);
		Slot.UsedPoolTextures.Empty();
		Slot.Response.ResultCode = ResultCode;
		Slot.Response.Reason = MoveTemp(Reason);
		Slot.State = ESlotState::Answered;
	}

	TConstArrayView<const FRequest*> FBroker::Offer(const FSceneView& View, const FEndpointOffer& EndpointOffer)
	{
		check(IsInRenderingThread());
		return OfferEndpoint(View, EndpointOffer, /*bOnlyFirst*/ false);
	}

	const FRequest* FBroker::OfferOne(const FSceneView& View, const FEndpointOffer& EndpointOffer)
	{
		check(IsInRenderingThread());
		const TConstArrayView<const FRequest*> Requests = OfferEndpoint(View, EndpointOffer, /*bOnlyFirst*/ true);
		return Requests.IsEmpty() ? nullptr : Requests[0];
	}

	TConstArrayView<const FRequest*> FBroker::OfferEndpoint(const FSceneView& View, const FEndpointOffer& EndpointOffer, bool bOnlyFirst)
	{
		if (View.Family != &ViewFamily)
		{
			return {};
		}

		if (!ensureMsgf(!bFinished, TEXT("Render endpoint %s is offered after the render's requests were finished."), *EndpointOffer.EndpointName.ToString()))
		{
			return {};
		}

		const FName Endpoint = EndpointOffer.EndpointName;
		const UScriptStruct* ParametersType = EndpointOffer.ParametersType;

		const int32 ViewIndex = ViewFamily.Views.IndexOfByKey(&View);
		check(ViewIndex != INDEX_NONE);

#if UE_WITH_RENDER_ENDPOINT_DISCOVERY || DO_CHECK
		const TPair<FName, int32> OfferKey(Endpoint, ViewIndex);
		const uint32 OfferKeyHash = GetTypeHash(OfferKey);
		if (!ensureMsgf(!Offers.ContainsByHash(OfferKeyHash, OfferKey), TEXT("Render endpoint %s is offered twice for view %d."), *Endpoint.ToString(), ViewIndex))
		{
			return {};
		}
		Offers.AddByHash(OfferKeyHash, OfferKey, EndpointOffer);
#endif

		const int32 FirstOffered = OfferedRequests.Num();
		int32 ServedSlotIndex = INDEX_NONE;
		for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); SlotIndex++)
		{
			FSlot& Slot = Slots[SlotIndex];
			if (Slot.State != ESlotState::Pending || Slot.Request->Endpoint != Endpoint || Slot.Request->ViewIndex != ViewIndex)
			{
				continue;
			}

			// Before anything can answer it, so every response returns a pool entry.
			if (!TakePoolEntry(Slot))
			{
				Slot.State = ESlotState::Skipped;
				continue;
			}

			const UScriptStruct* RequestParametersType = Slot.Request->Parameters.GetScriptStruct();
			if (RequestParametersType && RequestParametersType != ParametersType)
			{
				FailSlot(Slot, EResultCode::BadRequest, FText::Format(
					LOCTEXT("ParametersMismatch", "{0} takes parameters of type {1}, but the request has {2}."),
					FText::FromName(Endpoint),
					ParametersType ? FText::FromString(ParametersType->GetName()) : LOCTEXT("NoParameters", "none"),
					FText::FromString(RequestParametersType->GetName())));
				continue;
			}

			Slot.PrimaryOutput = EndpointOffer.PrimaryOutput;

			if (bOnlyFirst && ServedSlotIndex != INDEX_NONE)
			{
				Slot.State = ESlotState::Limited;
				Slot.ServedSlot = ServedSlotIndex;
				continue;
			}

			if (ServedSlotIndex == INDEX_NONE)
			{
				ServedSlotIndex = SlotIndex;
			}
			OfferedRequests.Add(&Slot.Request.Get());
			Slot.State = ESlotState::Offered;
		}

		return TConstArrayView<const FRequest*>(OfferedRequests.GetData() + FirstOffered, OfferedRequests.Num() - FirstOffered);
	}

	namespace
	{
		/** Where MapTransform takes source pixels from and draws them. */
		struct FOutputMapping
		{
			/** The pixels of the source that are drawn. */
			FIntRect SourceRect;

			/** Where they are drawn: at the top-left of the viewport, clipped to it. */
			FIntRect DrawnRect;

			float Scale = 1.0f;

			bool NeedsResampling() const
			{
				return SourceRect.Size() != DrawnRect.Size();
			}
		};

		/**
		 * Maps the source region SourceViewRect into Viewport, which is the region to draw into, or empty for unbounded.
		 * bCanScale is false for formats that can only be copied. Returns false if the transform can't be applied: the crop
		 * selects no pixels, the scale limits are invalid, or the format can't be scaled and the limits exclude 1.
		 */
		bool MapTransform(const FOutputTransform& Transform, const FIntRect& SourceViewRect, const FIntRect& Viewport, bool bCanScale, FOutputMapping& OutMapping)
		{
			const float MinScale = Transform.MinScale;
			const float MaxScale = Transform.MaxScale;
			if (!(MinScale >= 0.0f && MaxScale > 0.0f && MinScale <= MaxScale))
			{
				return false;
			}

			// Crop
			const FBox2f& Crop = Transform.Crop;
			const FVector2f ViewSize(SourceViewRect.Size());
			FIntRect CropRect(
				SourceViewRect.Min + FIntPoint(FMath::RoundToInt32(Crop.Min.X * ViewSize.X), FMath::RoundToInt32(Crop.Min.Y * ViewSize.Y)),
				SourceViewRect.Min + FIntPoint(FMath::RoundToInt32(Crop.Max.X * ViewSize.X), FMath::RoundToInt32(Crop.Max.Y * ViewSize.Y)));
			CropRect.Clip(SourceViewRect);
			if (CropRect.IsEmpty())
			{
				return false;
			}

			const bool bBounded = !Viewport.IsEmpty();
			const FIntPoint CropSize = CropRect.Size();

			// Scale
			float Scale = MaxScale;
			if (bBounded)
			{
				const float FitScale = FMath::Min(float(Viewport.Width()) / float(CropSize.X), float(Viewport.Height()) / float(CropSize.Y));
				Scale = FMath::Clamp(FitScale, MinScale, MaxScale);
			}

			if (!bCanScale)
			{
				if (MinScale > 1.0f || MaxScale < 1.0f)
				{
					return false;
				}
				Scale = 1.0f;
			}

			FIntPoint SourceSize = CropSize;
			FIntPoint DrawnSize(FMath::Max(FMath::RoundToInt32(CropSize.X * Scale), 1), FMath::Max(FMath::RoundToInt32(CropSize.Y * Scale), 1));

			// Clipping drops whole source pixels, so the drawn pixels keep the exact scale and may fall short of the viewport.
			const auto ClipAxis = [Scale](int32 ViewportSize, int32 CropAxisSize, int32& InOutSourceSize, int32& InOutDrawnSize)
			{
				if (InOutDrawnSize > ViewportSize)
				{
					InOutSourceSize = FMath::Clamp(FMath::FloorToInt32(float(ViewportSize) / Scale + UE_KINDA_SMALL_NUMBER), 1, CropAxisSize);
					InOutDrawnSize = FMath::Min(ViewportSize, FMath::Max(FMath::RoundToInt32(InOutSourceSize * Scale), 1));
				}
			};

			if (bBounded)
			{
				ClipAxis(Viewport.Width(), CropSize.X, SourceSize.X, DrawnSize.X);
				ClipAxis(Viewport.Height(), CropSize.Y, SourceSize.Y, DrawnSize.Y);
			}

			OutMapping.SourceRect = FIntRect(CropRect.Min, CropRect.Min + SourceSize);
			OutMapping.DrawnRect = FIntRect(Viewport.Min, Viewport.Min + DrawnSize);
			OutMapping.Scale = Scale;
			return true;
		}

		/**
		 * How an output is written into its destination. ResampleRaster and ResampleCompute point sample identically; both also
		 * convert formats at 1:1.
		 */
		enum class EOutputPass : uint8
		{
			None,
			Copy,

			/** Supports destinations that are render targets but not UAVs, sRGB formats, formats without typed UAV store support on every platform. */
			ResampleRaster,

			/** Loads and stores texels of any type, so it covers integer and depth sources. Needs SM5 and a typed UAV. */
			ResampleCompute,
		};

		/**
		 * A raster pass, which samples and renders float data, when it can be used. Otherwise a copy, which needs matching formats and
		 * no resampling, or the compute pass, which loads and stores texels of any type but needs a UAV.
		 */
		EOutputPass SelectOutputPass(const FRDGTextureDesc& Source, const FRDGTextureDesc& Destination, bool bNeedsResampling, EShaderPlatform ShaderPlatform)
		{
			// Copies need matching sample counts, and neither pass reads or writes multisampled textures.
			if (Source.NumSamples > 1 || Destination.NumSamples > 1
				|| Source.Dimension != ETextureDimension::Texture2D || Destination.Dimension != ETextureDimension::Texture2D)
			{
				return EOutputPass::None;
			}

			const FRenderResponseResampleCS::EValueType ValueType = FRenderResponseResampleCS::GetValueType(Source);
			const bool bSameValueType = ValueType == FRenderResponseResampleCS::GetValueType(Destination) && !IsDepthTexture(Destination);

			// Drawn rather than copied when possible: the source may not be a copy source, without its description saying so.
			// E.g. Vulkan swapchain images, which the view family texture can be, lack transfer source usage.
			if (bSameValueType && ValueType == FRenderResponseResampleCS::EValueType::Float && !IsDepthTexture(Source)
				&& EnumHasAnyFlags(Source.Flags, TexCreate_ShaderResource)
				&& UE::PixelFormat::HasCapabilities(Source.Format, EPixelFormatCapabilities::TextureSample)
				&& EnumHasAnyFlags(Destination.Flags, TexCreate_RenderTargetable))
			{
				return EOutputPass::ResampleRaster;
			}

			if (!bNeedsResampling && Source.Format == Destination.Format)
			{
				return EOutputPass::Copy;
			}

			if (!bSameValueType)
			{
				return EOutputPass::None;
			}

			// UAV stores don't encode sRGB.
			if (FRenderResponseResampleCS::CanResample(Source) && IsFeatureLevelSupported(ShaderPlatform, ERHIFeatureLevel::SM5)
				&& EnumHasAnyFlags(Destination.Flags, TexCreate_UAV) && !EnumHasAnyFlags(Destination.Flags, TexCreate_SRGB)
				&& UE::PixelFormat::HasCapabilities(Destination.Format, EPixelFormatCapabilities::TypedUAVStore))
			{
				return EOutputPass::ResampleCompute;
			}

			return EOutputPass::None;
		}

		/**
		 * The texture the broker allocates for an output. Depth becomes float, written by the resample shader. sRGB is kept, so
		 * copied texels read back as they do from the source.
		 */
		FRDGTextureDesc GetAllocatedOutputDesc(const FRDGTextureDesc& Source, FIntPoint Extent)
		{
			const EPixelFormat Format = IsDepthTexture(Source) ? PF_R32_FLOAT : Source.Format;
			const bool bSRGB = !IsDepthTexture(Source) && EnumHasAnyFlags(Source.Flags, TexCreate_SRGB);

			ETextureCreateFlags Flags = TexCreate_ShaderResource;
			if (bSRGB)
			{
				Flags |= TexCreate_SRGB;
			}
			if (!IsDepthTexture(Source) && FRenderResponseResampleCS::GetValueType(Source) == FRenderResponseResampleCS::EValueType::Float && UE::PixelFormat::HasCapabilities(Format, EPixelFormatCapabilities::RenderTarget))
			{
				Flags |= TexCreate_RenderTargetable;
			}

			// UAV stores don't encode sRGB.
			if (!bSRGB && UE::PixelFormat::HasCapabilities(Format, EPixelFormatCapabilities::TypedUAVStore))
			{
				Flags |= TexCreate_UAV;
			}
			return FRDGTextureDesc::Create2D(Extent, Format, FClearValueBinding::None, Flags);
		}

		void AddOutputPass(FRDGBuilder& GraphBuilder, ERHIFeatureLevel::Type FeatureLevel, EShaderPlatform ShaderPlatform, EOutputPass Pass, FRDGTextureRef Source, FRDGTextureRef Destination, const FOutputMapping& Mapping)
		{
			const FScreenPassViewInfo ViewInfo(FeatureLevel);

			if (Pass == EOutputPass::ResampleCompute)
			{
				FRenderResponseResampleCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FRenderResponseResampleCS::FParameters>();
				PassParameters->SourceTexture = Source;
				PassParameters->OutputTexture = GraphBuilder.CreateUAV(Destination);
				PassParameters->SourceMin = Mapping.SourceRect.Min;
				PassParameters->SourceSize = Mapping.SourceRect.Size();
				PassParameters->OutputMin = Mapping.DrawnRect.Min;
				PassParameters->OutputSize = Mapping.DrawnRect.Size();

				FRenderResponseResampleCS::FPermutationDomain PermutationVector;
				PermutationVector.Set<FRenderResponseResampleCS::FValueType>(int32(FRenderResponseResampleCS::GetValueType(Source->Desc)));
				TShaderMapRef<FRenderResponseResampleCS> ComputeShader(GetGlobalShaderMap(ShaderPlatform), PermutationVector);

				FComputeShaderUtils::AddPass(
					GraphBuilder,
					RDG_EVENT_NAME("RenderResponseResample %dx%d -> %dx%d", Mapping.SourceRect.Width(), Mapping.SourceRect.Height(), Mapping.DrawnRect.Width(), Mapping.DrawnRect.Height()),
					ComputeShader,
					PassParameters,
					FComputeShaderUtils::GetGroupCount(Mapping.DrawnRect.Size(), 8));
			}
			else if (Pass == EOutputPass::ResampleRaster)
			{
				// Pixels outside the drawn region may belong to the client, so they're loaded unless the draw covers the whole texture.
				const bool bCoversDestination = Mapping.DrawnRect == FIntRect(FIntPoint::ZeroValue, Destination->Desc.Extent);
				const ERenderTargetLoadAction LoadAction = bCoversDestination ? ERenderTargetLoadAction::ENoAction : ERenderTargetLoadAction::ELoad;

				// Not AddDrawTexturePass: it copies when formats and sizes match, which SelectOutputPass avoids.
				FCopyRectPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
				PassParameters->InputTexture = Source;
				PassParameters->InputSampler = TStaticSamplerState<SF_Point>::GetRHI();
				PassParameters->RenderTargets[0] = FRenderTargetBinding(Destination, LoadAction);

				TShaderMapRef<FCopyRectPS> PixelShader(GetGlobalShaderMap(ShaderPlatform));
				AddDrawScreenPass(
					GraphBuilder,
					RDG_EVENT_NAME("RenderResponseResample %dx%d -> %dx%d", Mapping.SourceRect.Width(), Mapping.SourceRect.Height(), Mapping.DrawnRect.Width(), Mapping.DrawnRect.Height()),
					ViewInfo,
					FScreenPassTextureViewport(Destination->Desc.Extent, Mapping.DrawnRect),
					FScreenPassTextureViewport(Source->Desc.Extent, Mapping.SourceRect),
					PixelShader,
					PassParameters);
			}
			else if (ensure(Pass == EOutputPass::Copy))
			{
				AddCopyTexturePass(GraphBuilder, Source, Destination, Mapping.SourceRect.Min, Mapping.DrawnRect.Min, Mapping.DrawnRect.Size());
			}
		}

		/** The request's transform for an output, or null. The None key is for the primary output. OutKey is the key it was found by. */
		const FOutputTransform* FindOutputTransform(const FRequest& Request, FName PrimaryOutput, FName Output, FName& OutKey)
		{
			OutKey = Output;
			if (const FOutputTransform* Transform = Request.OutputTransforms.Find(Output))
			{
				return Transform;
			}

			if (Output == PrimaryOutput && !Output.IsNone())
			{
				OutKey = NAME_None;
				return Request.OutputTransforms.Find(NAME_None);
			}
			return nullptr;
		}

		/** The index of the pool texture for an output, or INDEX_NONE. An unnamed pool texture is for the primary output. */
		int32 FindPoolTextureIndex(TConstArrayView<FResponseTexture> PoolTextures, FName PrimaryOutput, FName Output)
		{
			int32 PoolTextureIndex = PoolTextures.IndexOfByPredicate([Output](const FResponseTexture& PoolTexture) { return PoolTexture.Name == Output; });
			if (PoolTextureIndex == INDEX_NONE && Output == PrimaryOutput)
			{
				PoolTextureIndex = PoolTextures.IndexOfByPredicate([](const FResponseTexture& PoolTexture) { return PoolTexture.Name.IsNone(); });
			}
			return PoolTextureIndex;
		}

		/** Whether a producer writing with the format and RenderTargetable / UAV flags of OutputDesc can write Target directly. */
		bool CanWriteDirectly(const FRDGTextureDesc& Target, const FRDGTextureDesc& OutputDesc)
		{
			const bool bWritesRenderTarget = EnumHasAnyFlags(OutputDesc.Flags, TexCreate_RenderTargetable);
			const bool bWritesUAV = EnumHasAnyFlags(OutputDesc.Flags, TexCreate_UAV);

			if (IsDepthTexture(Target) || Target.NumSamples > 1 || Target.Dimension != ETextureDimension::Texture2D
				|| FRenderResponseResampleCS::GetValueType(Target) != FRenderResponseResampleCS::GetValueType(OutputDesc))
			{
				return false;
			}

			if (bWritesRenderTarget && !EnumHasAnyFlags(Target.Flags, TexCreate_RenderTargetable))
			{
				return false;
			}

			// UAV stores don't encode sRGB.
			if (bWritesUAV && (!EnumHasAnyFlags(Target.Flags, TexCreate_UAV) || EnumHasAnyFlags(Target.Flags, TexCreate_SRGB)
				|| !UE::PixelFormat::HasCapabilities(Target.Format, EPixelFormatCapabilities::TypedUAVStore)))
			{
				return false;
			}
			return bWritesRenderTarget || bWritesUAV;
		}

		/** The transform as the broker applied it, for the response. */
		FOutputTransform MakeAppliedTransform(const FOutputMapping& Mapping, const FIntRect& SourceViewRect)
		{
			const FVector2f ViewMin(SourceViewRect.Min);
			const FVector2f ViewSize(SourceViewRect.Size());

			FOutputTransform Applied;
			Applied.Crop = FBox2f((FVector2f(Mapping.SourceRect.Min) - ViewMin) / ViewSize, (FVector2f(Mapping.SourceRect.Max) - ViewMin) / ViewSize);
			Applied.MinScale = Mapping.Scale;
			Applied.MaxScale = Mapping.Scale;
			Applied.Viewport = Mapping.DrawnRect;
			return Applied;
		}
	}

	void FBroker::Respond(FRDGBuilder& GraphBuilder, const FRequest& Request, FResponseBuilder&& Response)
	{
		check(IsInRenderingThread());

		FSlot* Slot = FindSlot(Request);
		if (!ensureMsgf(Slot, TEXT("Responding to a request that isn't part of this render.")))
		{
			return;
		}

		if (!ensureMsgf(Slot->State == ESlotState::Offered, TEXT("Render request for %s is answered twice, or was never offered."), *Request.Endpoint.ToString()))
		{
			return;
		}

		AnswerSlot(GraphBuilder, *Slot, Response);

		// The requests OfferOne didn't return get the served request's outputs, drawn into their own textures. Outputs the producer
		// mapped with MapOutputTexture keep the served request's transform: whether they're still useful is up to the client.
		const int32 ServedSlotIndex = UE_PTRDIFF_TO_INT32(Slot - Slots.GetData());
		for (FSlot& OtherSlot : Slots)
		{
			if (OtherSlot.State != ESlotState::Limited || OtherSlot.ServedSlot != ServedSlotIndex)
			{
				continue;
			}

			OtherSlot.AppliedTransforms = Slots[ServedSlotIndex].AppliedTransforms;
			AnswerSlot(GraphBuilder, OtherSlot, Response);
			if (!IsError(OtherSlot.Response.ResultCode))
			{
				OtherSlot.Response.ResultCode = EResultCode::Limited;
			}
		}
	}

	bool FBroker::ResolveViewport(FRDGBuilder& GraphBuilder, FSlot& Slot, FName Output, const FOutputTransform& Transform, const TRefCountPtr<IPooledRenderTarget>& PoolTexture,
		FRDGTextureRef& OutTexture, FIntRect& OutViewport)
	{
		const FRequest& Request = *Slot.Request;

		OutViewport = Transform.Viewport;
		OutTexture = nullptr;
		if (!PoolTexture)
		{
			if (OutViewport.Min != FIntPoint::ZeroValue)
			{
				FailSlot(Slot, EResultCode::BadRequest, FText::Format(
					LOCTEXT("ViewportOffsetWithoutTexture", "The viewport for {0} of the {1} request has an offset, but there is no texture to draw into."),
					FText::FromName(Output),
					FText::FromName(Request.Endpoint)));
				return false;
			}
			return true;
		}

		// Returns the texture already registered, e.g. by a producer that rendered into it directly.
		OutTexture = GraphBuilder.RegisterExternalTexture(PoolTexture);

		const FIntPoint TextureExtent = OutTexture->Desc.Extent;
		if (OutViewport.IsEmpty())
		{
			OutViewport = FIntRect(FIntPoint::ZeroValue, TextureExtent);
		}

		if (OutViewport.Min.X < 0 || OutViewport.Min.Y < 0 || OutViewport.Max.X > TextureExtent.X || OutViewport.Max.Y > TextureExtent.Y)
		{
			FailSlot(Slot, EResultCode::BadRequest, FText::Format(
				LOCTEXT("ViewportOutsideTarget", "The viewport for {0} of the {1} request doesn't lie inside its texture."),
				FText::FromName(Output),
				FText::FromName(Request.Endpoint)));
			return false;
		}
		return true;
	}

	bool FBroker::MapOutputTexture(FRDGBuilder& GraphBuilder, const FRequest& Request, FName Output, const FScreenPassTextureViewport& Input,
		const FRDGTextureDesc& OutputDesc, FOutputTextureMapping& OutMapping)
	{
		check(IsInRenderingThread());

		FSlot* Slot = FindSlot(Request);
		if (!ensureMsgf(Slot && Slot->State == ESlotState::Offered, TEXT("Mapping an output of a request for %s that wasn't offered, or was already answered."), *Request.Endpoint.ToString()))
		{
			return false;
		}

		FName TransformKey;
		const FOutputTransform* RequestedTransform = FindOutputTransform(Request, Slot->PrimaryOutput, Output, TransformKey);
		const FOutputTransform Transform = RequestedTransform ? *RequestedTransform : FOutputTransform();

		const int32 PoolTextureIndex = FindPoolTextureIndex(Slot->PoolTextures, Slot->PrimaryOutput, Output);
		const TRefCountPtr<IPooledRenderTarget> PoolTexture = PoolTextureIndex != INDEX_NONE ? Slot->PoolTextures[PoolTextureIndex].Texture : nullptr;

		FRDGTextureRef RequestTexture = nullptr;
		FIntRect Viewport;
		if (!ResolveViewport(GraphBuilder, *Slot, Output, Transform, PoolTexture, RequestTexture, Viewport))
		{
			return false;
		}

		// The producer computes each output pixel, so it can scale any format.
		FOutputMapping Mapping;
		if (!MapTransform(Transform, Input.Rect, Viewport, /*bCanScale*/ true, Mapping))
		{
			FailSlot(*Slot, EResultCode::BadRequest, FText::Format(
				LOCTEXT("InvalidProducerTransform", "The output transform for {0} of the {1} request can't be applied: the crop must select pixels, and MinScale must not exceed MaxScale."),
				FText::FromName(Output),
				FText::FromName(Request.Endpoint)));
			return false;
		}

		if (RequestTexture && CanWriteDirectly(RequestTexture->Desc, OutputDesc))
		{
			// Loaded: the rest of the pool texture belongs to the client.
			OutMapping.Output = FScreenPassRenderTarget(RequestTexture, Mapping.DrawnRect, ERenderTargetLoadAction::ELoad);
		}
		else
		{
			// Drawn at the origin; when there is a pool texture, Respond copies it into the viewport. Without one, a sized
			// viewport sets the size of the output.
			FRDGTextureDesc Desc = OutputDesc;
			Desc.Extent = !RequestTexture && !Viewport.IsEmpty() ? Viewport.Size() : Mapping.DrawnRect.Size();
			FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, TEXT("RenderResponse.Output"));
			OutMapping.Output = FScreenPassRenderTarget(Texture, FIntRect(FIntPoint::ZeroValue, Mapping.DrawnRect.Size()), ERenderTargetLoadAction::ENoAction);
		}

		OutMapping.Input = FScreenPassTextureViewport(Input.Extent, Mapping.SourceRect);
		OutMapping.OutputToInput = FScreenTransform::ChangeRectFromTo(OutMapping.Output.ViewRect, Mapping.SourceRect);

		Slot->AppliedTransforms.Emplace(Output, MakeAppliedTransform(Mapping, Input.Rect));
		return true;
	}

	void FBroker::AnswerSlot(FRDGBuilder& GraphBuilder, FSlot& Slot, const FResponseBuilder& Response)
	{
		const FRequest& Request = *Slot.Request;
		const ERHIFeatureLevel::Type FeatureLevel = ViewFamily.GetFeatureLevel();
		const EShaderPlatform ShaderPlatform = ViewFamily.GetShaderPlatform();
		const FOutputTransform DefaultTransform;
		const TRefCountPtr<IPooledRenderTarget> NoPoolTexture;

		// Pending responses hold graph resources, so Finish must run in the graph they're built in.
		ensureMsgf(!AnswerGraphBuilder || AnswerGraphBuilder == &GraphBuilder, TEXT("%s is answered in a different graph than the render's other requests."), *Request.Endpoint.ToString());
		AnswerGraphBuilder = &GraphBuilder;

		FPendingResponse Answer = MakePendingResponse(Slot);
		Answer.ResultCode = Response.ResultCode;
		Answer.Data = Response.Data;

		// Each transform and pool texture serves one output; a second output of the same name is returned unchanged.
		TArray<FName, TInlineAllocator<2>> UsedTransformKeys;
		TBitArray<> UsedPoolTextures(false, Slot.PoolTextures.Num());
		for (int32 TextureIndex = 0; TextureIndex < Response.Textures.Num(); TextureIndex++)
		{
			const FProducedTexture& Produced = Response.Textures[TextureIndex];
			const FName Output = Produced.Name;
			FRDGTextureRef Texture = Produced.Texture.Texture;
			if (!ensureMsgf(Texture, TEXT("%s responded with output %s without a texture."), *Request.Endpoint.ToString(), *Output.ToString()))
			{
				FailSlot(Slot, EResultCode::InternalError, FText::Format(
					LOCTEXT("MissingTexture", "{0} returned {1} without a texture."),
					FText::FromName(Request.Endpoint),
					FText::FromName(Output)));
				return;
			}

			const FIntRect SourceViewRect = Produced.Texture.ViewRect.IsEmpty() ? FIntRect(FIntPoint::ZeroValue, Texture->Desc.Extent) : Produced.Texture.ViewRect;

			FName TransformKey;
			const FOutputTransform* RequestedTransform = FindOutputTransform(Request, Slot.PrimaryOutput, Output, TransformKey);
			if (RequestedTransform && UsedTransformKeys.Contains(TransformKey))
			{
				RequestedTransform = nullptr;
			}
			if (RequestedTransform)
			{
				UsedTransformKeys.Add(TransformKey);
			}
			const FOutputTransform& Requested = RequestedTransform ? *RequestedTransform : DefaultTransform;

			int32 PoolTextureIndex = FindPoolTextureIndex(Slot.PoolTextures, Slot.PrimaryOutput, Output);
			if (PoolTextureIndex != INDEX_NONE && UsedPoolTextures[PoolTextureIndex])
			{
				PoolTextureIndex = INDEX_NONE;
			}
			if (PoolTextureIndex != INDEX_NONE)
			{
				UsedPoolTextures[PoolTextureIndex] = true;
			}
			const TRefCountPtr<IPooledRenderTarget>& PoolTexture = PoolTextureIndex != INDEX_NONE ? Slot.PoolTextures[PoolTextureIndex].Texture : NoPoolTexture;

			// A producer that applied the transform rendered the final pixels: they're only placed into the viewport, unscaled.
			const bool bTransformApplied = EnumHasAnyFlags(Produced.Flags, EResourceExportFlags::TransformApplied);
			FOutputTransform Transform = Requested;
			if (bTransformApplied)
			{
				Transform = FOutputTransform();
				Transform.MinScale = 1.0f;
				Transform.Viewport = Requested.Viewport;
			}

			const auto MakeResponseTransform = [&Slot, &Produced, &Requested, &SourceViewRect, bTransformApplied](const FOutputMapping& Mapping)
			{
				if (bTransformApplied)
				{
					const TPair<FName, FOutputTransform>* MappedOutput = Slot.AppliedTransforms.FindByPredicate([&Produced](const TPair<FName, FOutputTransform>& Entry)
					{
						return Entry.Key == Produced.Name;
					});

					FOutputTransform Applied = MappedOutput ? MappedOutput->Value : Requested;
					Applied.Viewport = Mapping.DrawnRect;
					return Applied;
				}
				return MakeAppliedTransform(Mapping, SourceViewRect);
			};

			FRDGTextureRef TargetTexture = nullptr;
			FIntRect Viewport;
			if (!ResolveViewport(GraphBuilder, Slot, Output, Requested, PoolTexture, TargetTexture, Viewport))
			{
				return;
			}
			const bool bRenderedIntoTarget = TargetTexture && TargetTexture == Texture;

			// Mapped textures are never copied: the request's own texture can't be copied into itself, and the texture created in its place
			// belongs to the response. A Copy here means the producer expects to keep writing a texture the client receives as is.
			ensureMsgf(!EnumHasAllFlags(Produced.Flags, EResourceExportFlags::TransformApplied | EResourceExportFlags::Copy),
				TEXT("%s responded with %s as both TransformApplied and Copy. The broker doesn't copy mapped textures: drop Copy, and don't write it after Respond."),
				*Request.Endpoint.ToString(), *Output.ToString());
			ensureMsgf(!bRenderedIntoTarget || bTransformApplied,
				TEXT("%s rendered %s into the request's texture without the TransformApplied flag."),
				*Request.Endpoint.ToString(), *Output.ToString());

			const bool bCanScale = FRenderResponseResampleCS::CanResample(Texture->Desc);

			FOutputMapping Mapping;
			if (!MapTransform(Transform, SourceViewRect, Viewport, bCanScale, Mapping))
			{
				FailSlot(Slot, EResultCode::BadRequest, FText::Format(
					LOCTEXT("InvalidTransform", "The output transform for {0} of the {1} request can't be applied: the crop must select pixels, MinScale must not exceed MaxScale, and since format {2} can't be resampled, the scale range must include 1."),
					FText::FromName(Output),
					FText::FromName(Request.Endpoint),
					FText::FromString(GPixelFormats[Texture->Desc.Format].Name)));
				return;
			}

			// A response may reference the producer's texture only if nothing writes to it later: a texture created in this graph that
			// the producer is done with, which the response then holds exclusively, or the request's own target. Other external textures,
			// like the view family target or history buffers, are written again by later renders while the response is still queued.
			const bool bResponseOwnsTexture = bTransformApplied || !EnumHasAnyFlags(Produced.Flags, EResourceExportFlags::Copy);
			const bool bCanReferenceTexture = (!Texture->IsExternal() && bResponseOwnsTexture) || bRenderedIntoTarget;

			if (!TargetTexture)
			{
				// The broker allocates the output when it resamples, when the request sized it, or when it can't reference the producer's texture.
				const bool bAllocate = Mapping.NeedsResampling() || (!bTransformApplied && !Viewport.IsEmpty()) || !bCanReferenceTexture;
				if (!bAllocate)
				{
					// The output is a region of the producer's texture: nothing to copy.
					Mapping.DrawnRect = Mapping.SourceRect;
					Answer.Textures.Add({ Output, Texture, MakeResponseTransform(Mapping), /*bRendererOwned*/ true });
					continue;
				}

				const FIntPoint Extent = Viewport.IsEmpty() ? Mapping.DrawnRect.Size() : Viewport.Size();
				const FRDGTextureDesc OutputDesc = GetAllocatedOutputDesc(Texture->Desc, Extent);
				const EOutputPass Pass = SelectOutputPass(Texture->Desc, OutputDesc, Mapping.NeedsResampling(), ShaderPlatform);
				if (Pass == EOutputPass::None)
				{
					FailSlot(Slot, EResultCode::Unavailable, FText::Format(
						LOCTEXT("CantAllocateOutput", "{0} of the {1} request has format {2}, which can't be resampled on this platform."),
						FText::FromName(Output),
						FText::FromName(Request.Endpoint),
						FText::FromString(GPixelFormats[Texture->Desc.Format].Name)));
					return;
				}

				FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("RenderResponse.Output"));
				AddOutputPass(GraphBuilder, FeatureLevel, ShaderPlatform, Pass, Texture, OutputTexture, Mapping);
				Answer.Textures.Add({ Output, OutputTexture, MakeResponseTransform(Mapping), /*bRendererOwned*/ true });
				continue;
			}

			// A producer that rendered into the target directly can't have its output moved or resampled afterwards.
			if (bRenderedIntoTarget)
			{
				if (Mapping.SourceRect != Mapping.DrawnRect)
				{
					FailSlot(Slot, EResultCode::InternalError, FText::Format(
						LOCTEXT("DirectTargetMismatch", "{0} rendered {1} directly into the target, but not where the output transform draws it."),
						FText::FromName(Request.Endpoint),
						FText::FromName(Output)));
					return;
				}

				Answer.Textures.Add({ Output, TargetTexture, MakeResponseTransform(Mapping) });
				continue;
			}

			const EOutputPass Pass = SelectOutputPass(Texture->Desc, TargetTexture->Desc, Mapping.NeedsResampling(), ShaderPlatform);
			if (Pass == EOutputPass::None)
			{
				FailSlot(Slot, EResultCode::BadRequest, FText::Format(
					LOCTEXT("TargetNotWritable", "The texture for {0} of the {1} request can't be written: unless it matches the output's {2} format and nothing is resampled, it must hold the same kind of values (float, uint or int; depth reads as float) and be render targetable (float only) or a typed UAV."),
					FText::FromName(Output),
					FText::FromName(Request.Endpoint),
					FText::FromString(GPixelFormats[Texture->Desc.Format].Name)));
				return;
			}

			AddOutputPass(GraphBuilder, FeatureLevel, ShaderPlatform, Pass, Texture, TargetTexture, Mapping);
			Answer.Textures.Add({ Output, TargetTexture, MakeResponseTransform(Mapping) });
		}

		// An output the client asked for, with a transform or a texture, that the producer didn't produce isn't an error: the
		// endpoint may produce it in some renders only. The response reports Partial, and the client's texture comes back holding
		// nothing. An error response keeps the producer's result code.
		if (!IsError(Response.ResultCode))
		{
			TOptional<FName> MissingOutput;
			for (const TPair<FName, FOutputTransform>& Transform : Request.OutputTransforms)
			{
				if (!UsedTransformKeys.Contains(Transform.Key))
				{
					MissingOutput = Transform.Key;
					break;
				}
			}

			const int32 UnusedPoolTextureIndex = UsedPoolTextures.Find(false);
			if (!MissingOutput && UnusedPoolTextureIndex != INDEX_NONE)
			{
				MissingOutput = Slot.PoolTextures[UnusedPoolTextureIndex].Name;
			}

			if (MissingOutput)
			{
				Answer.ResultCode = EResultCode::Partial;
				Answer.Reason = FText::Format(
					LOCTEXT("OutputNotProduced", "{0} didn't produce output {1}."),
					FText::FromName(Request.Endpoint),
					FText::FromName(MissingOutput->IsNone() ? Slot.PrimaryOutput : *MissingOutput));
			}
		}

		for (const FProducedBuffer& Produced : Response.Buffers)
		{
			if (!ensureMsgf(Produced.Buffer, TEXT("%s responded with buffer %s without a buffer."), *Request.Endpoint.ToString(), *Produced.Name.ToString()))
			{
				continue;
			}

			ensureMsgf(!EnumHasAnyFlags(Produced.Flags, EResourceExportFlags::TransformApplied),
				TEXT("%s responded with buffer %s as TransformApplied, which only applies to textures."),
				*Request.Endpoint.ToString(), *Produced.Name.ToString());

			// Copied unless the response can hold the buffer exclusively, as for textures.
			FRDGBufferRef Buffer = Produced.Buffer;
			if (Buffer->IsExternal() || EnumHasAnyFlags(Produced.Flags, EResourceExportFlags::Copy))
			{
				FRDGBufferRef Copy = GraphBuilder.CreateBuffer(Buffer->Desc, TEXT("RenderResponse.Buffer"));
				AddCopyBufferPass(GraphBuilder, Copy, Buffer);
				Buffer = Copy;
			}
			Answer.Buffers.Add({ Produced.Name, Buffer });
		}

		Slot.Response = MoveTemp(Answer);
		Slot.UsedPoolTextures = MoveTemp(UsedPoolTextures);
		Slot.State = ESlotState::Answered;
	}

	void FBroker::Fail(const FRequest& Request, EResultCode ResultCode, FText Reason)
	{
		check(IsInRenderingThread());
		ensureMsgf(IsRequestError(ResultCode) || IsRendererError(ResultCode), TEXT("Failing a render request needs an error result code."));

		FSlot* Slot = FindSlot(Request);
		if (!ensureMsgf(Slot, TEXT("Failing a request that isn't part of this render.")))
		{
			return;
		}

		if (!ensureMsgf(Slot->State == ESlotState::Offered, TEXT("Render request for %s is answered twice, or was never offered."), *Request.Endpoint.ToString()))
		{
			return;
		}

		FailSlot(*Slot, ResultCode, MoveTemp(Reason));
	}

	const FPendingResponse* FBroker::GetPendingResponse(const FRequest& Request) const
	{
		check(IsInRenderingThread());

		const FSlot* Slot = Slots.FindByPredicate([&Request](const FSlot& Slot) { return &Slot.Request.Get() == &Request; });
		return Slot && Slot->State == ESlotState::Answered ? &Slot->Response : nullptr;
	}

	void FBroker::Finish(FRDGBuilder& GraphBuilder)
	{
		check(IsInRenderingThread());
		ensureMsgf(!AnswerGraphBuilder || AnswerGraphBuilder == &GraphBuilder, TEXT("The render's requests are finished in a different graph than they were answered in."));
		bFinished = true;

		for (FSlot& Slot : Slots)
		{
			const FRequest& Request = *Slot.Request;

			if (Slot.State == ESlotState::Pending)
			{
				if (!TakePoolEntry(Slot))
				{
					Slot.State = ESlotState::Skipped;
				}
				else if (!ViewFamily.Views.IsValidIndex(Request.ViewIndex))
				{
					FailSlot(Slot, EResultCode::BadRequest, FText::Format(
						LOCTEXT("InvalidView", "The view family has no view {0}."), FText::AsNumber(Request.ViewIndex)));
				}
				else
				{
					FailSlot(Slot, EResultCode::NotFound, FText::Format(
						LOCTEXT("NotOffered", "Nothing offered {0} for view {1}."), FText::FromName(Request.Endpoint), FText::AsNumber(Request.ViewIndex)));
				}
			}
			else if (Slot.State == ESlotState::Offered)
			{
				FailSlot(Slot, EResultCode::InternalError, FText::Format(
					LOCTEXT("NotAnswered", "{0} was offered for view {1}, but the request wasn't answered."), FText::FromName(Request.Endpoint), FText::AsNumber(Request.ViewIndex)));
			}
		}

		// After the loop above, so the served slot has its final answer.
		TArray<TPair<TSharedRef<const FRequest>, FResponse>> Exported;
		for (FSlot& Slot : Slots)
		{
			// Still waiting means the served request got no outputs to share, only an error: share that, keeping the slot's own pool textures.
			if (Slot.State == ESlotState::Limited)
			{
				const FPendingResponse& ServedResponse = Slots[Slot.ServedSlot].Response;
				FailSlot(Slot, ServedResponse.ResultCode, ServedResponse.Reason);
				Slot.Response.Data = ServedResponse.Data;
			}

			// Requests without a response pool are only answered in the graph, so their resources stay transient.
			if (Slot.State == ESlotState::Skipped || !Private::HasResponsePool(*Slot.Request))
			{
				continue;
			}

			FResponse Response;
			Response.FrameNumber = Slot.Response.FrameNumber;
			Response.ResultCode = Slot.Response.ResultCode;
			Response.Reason = Slot.Response.Reason;
			Response.Data = Slot.Response.Data;
			Response.RequestParameters = Slot.Response.RequestParameters;

			// The client's pool textures were registered in the graph, so exporting returns the client's texture.
			for (const FPendingResponseTexture& Texture : Slot.Response.Textures)
			{
				Response.Textures.Add({ Texture.Name, GraphBuilder.ConvertToExternalTexture(Texture.Texture), Texture.Transform, Texture.bRendererOwned });
			}
			for (const FPendingResponseBuffer& Buffer : Slot.Response.Buffers)
			{
				Response.Buffers.Add({ Buffer.Name, GraphBuilder.ConvertToExternalBuffer(Buffer.Buffer) });
			}

			// The pool's textures go back to the client with the response; those no output was drawn into hold none.
			// Tracked by index, as a client may use one texture for several outputs.
			for (int32 PoolTextureIndex = 0; PoolTextureIndex < Slot.PoolTextures.Num(); PoolTextureIndex++)
			{
				const bool bHoldsOutput = Slot.UsedPoolTextures.IsValidIndex(PoolTextureIndex) && Slot.UsedPoolTextures[PoolTextureIndex];
				if (!bHoldsOutput)
				{
					const FResponseTexture& PoolTexture = Slot.PoolTextures[PoolTextureIndex];
					Response.Textures.Add({ PoolTexture.Name, PoolTexture.Texture });
				}
			}

			Exported.Emplace(Slot.Request, MoveTemp(Response));
		}

		if (!Exported.IsEmpty())
		{
			GraphBuilder.AddPostExecuteCallback([Exported = MoveTemp(Exported)]() mutable
			{
				for (TPair<TSharedRef<const FRequest>, FResponse>& Entry : Exported)
				{
					Private::EnqueueResponse(*Entry.Key, MoveTemp(Entry.Value));
				}
			});
		}

#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
		// An endpoint offered for several views is listed once per view; PublishOffers keeps one per endpoint.
		TArray<FEndpointAdvertisement, SceneRenderingAllocator> Advertisements;
		Advertisements.Reserve(Offers.Num());
		for (const TPair<TPair<FName, int32>, FEndpointOffer>& Offer : Offers)
		{
			FEndpointAdvertisement& Advertisement = Advertisements.AddDefaulted_GetRef();
			Advertisement.Endpoint = Offer.Value.EndpointName;
			Advertisement.Context = ViewFamily.RenderContext;
			Advertisement.ParametersType = Offer.Value.ParametersType;
			Advertisement.PrimaryOutput = Offer.Value.PrimaryOutput;
			Advertisement.Description = Offer.Value.Description;
			Advertisement.FrameNumber = ViewFamily.FrameCounter;
		}
		UE::Renderer::Requests::Private::PublishOffers(Advertisements);
#endif
	}
}

#undef LOCTEXT_NAMESPACE
