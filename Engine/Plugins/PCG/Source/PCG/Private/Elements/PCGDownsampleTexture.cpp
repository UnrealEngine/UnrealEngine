// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGDownsampleTexture.h"

#include "PCGContext.h"
#include "PCGData.h"
#include "PCGTextureCopy.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGGPUTimingStat.h"
#include "Data/PCGTexture2DArrayData.h"
#include "Data/PCGTextureData.h"

#include "GlobalShader.h"
#include "PooledRenderTarget.h"
#include "RenderCaptureInterface.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "RHIStaticStates.h"
#include "Algo/AnyOf.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDownsampleTexture)

#define LOCTEXT_NAMESPACE "PCGDownsampleTextureElement"

namespace PCGDownsampleTexture
{
#if !UE_BUILD_SHIPPING
	static int32 TriggerGPUCaptureDispatchIndex = 0;
	static FAutoConsoleVariableRef CVarTriggerGPUCaptureDispatchIndex(
		TEXT("pcg.GPU.TriggerRenderCaptures.DownsampleTexture"),
		TriggerGPUCaptureDispatchIndex,
		TEXT("Index of the next dispatch to capture. I.e. if set to 2, will ignore one dispatch and then trigger a capture on the next one."),
		ECVF_RenderThreadSafe
	);
#endif // !UE_BUILD_SHIPPING
}

#if WITH_EDITOR
FText UPCGDownsampleTextureSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Downsample Texture");
}

FText UPCGDownsampleTextureSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Downsample a texture and populate its mip chain.");
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UPCGDownsampleTextureSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoTexture2DBase::AsId(), /*bInAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true);

	return PinProperties;
}

TArray<FPCGPinProperties> UPCGDownsampleTextureSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);

	return PinProperties;
}

FPCGElementPtr UPCGDownsampleTextureSettings::CreateElement() const
{
	return MakeShared<FPCGDownsampleTextureElement>();
}

bool FPCGDownsampleTextureElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDownsampleTextureElement::Execute);
	check(InContext);
	FPCGDownsampleTextureContext* Context = static_cast<FPCGDownsampleTextureContext*>(InContext);

	const UPCGDownsampleTextureSettings* Settings = Context->GetInputSettings<UPCGDownsampleTextureSettings>();
	check(Settings);

	if (!Context->bSubmittedRenderCommands)
	{
		// Collect per-input dispatch info on the game thread, then submit a single ENQUEUE_RENDER_COMMAND that builds one FRDGBuilder containing all downsamples.
		struct FDispatchInfo
		{
			TRefCountPtr<IPooledRenderTarget> InputTextureHandle = nullptr;
			FRDGTextureDesc OutputDesc;
			int32 OutputIndex = INDEX_NONE;
			int32 SourceSliceIndex = 0;
			// Alternative to InputTextureHandle if the input texture is backed by a UTexture rather than an exported texture handle.
			FTextureRHIRef InputTextureRHI = nullptr;
		};
		TArray<FDispatchInfo, TInlineAllocator<1>> Dispatches;

		for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
		{
			const UPCGTexture2DBaseData* InputTexture2D = Cast<UPCGTexture2DBaseData>(Input.Data);
			if (!InputTexture2D)
			{
				continue;
			}

			const EPCGTextureResourceType ResourceType = InputTexture2D->GetResourceType();
			TRefCountPtr<IPooledRenderTarget> InputTextureHandle = nullptr;
			FTextureRHIRef InputTextureRHI = nullptr;

			if (ResourceType == EPCGTextureResourceType::ExportedTexture)
			{
				InputTextureHandle = InputTexture2D->GetRefCountedTexture();
			}
			else if (ResourceType == EPCGTextureResourceType::TextureObject)
			{
				InputTextureRHI = InputTexture2D->GetRHI();
			}

			if (!InputTextureHandle && !InputTextureRHI)
			{
				PCGE_LOG(Verbose, LogOnly, LOCTEXT("NoInputTexture", "No texture, skipping input."));
				continue;
			}

			// The mip pass renders into the output, so the output must be a render-targetable format.
			const EPixelFormat InputFormat = InputTexture2D->GetFormat();
			const bool bFormatRenderTargetable = UE::PixelFormat::HasCapabilities(InputFormat, EPixelFormatCapabilities::RenderTarget);
			const EPixelFormat OutputFormat = bFormatRenderTargetable
				? InputFormat
				: PCGComputeHelpers::GetPixelFormatFromPCGRenderTargetFormat(PCGComputeHelpers::GetPCGRenderTargetFormatFromPixelFormat(InputFormat));

			const int32 OutputIndex = Context->TextureOutputInfo.Num();

			FPCGDownsampleTextureContext::FTextureOutputInfo& OutputInfo = Context->TextureOutputInfo.Emplace_GetRef();
			OutputInfo.Transform = InputTexture2D->GetTransform();
			OutputInfo.Filter = InputTexture2D->Filter;
			OutputInfo.ArraySize = InputTexture2D->GetArraySize();
			OutputInfo.bIsArray = InputTexture2D->IsA<UPCGTexture2DArrayData>();

			const FIntPoint InputResolution = InputTexture2D->GetResolution();
			FIntPoint Resolution = InputResolution;

			if (Settings->PadResolutionToNextPowerOfTwo())
			{
				Resolution.X = 1u << FMath::CeilLogTwo(Resolution.X);
				Resolution.Y = 1u << FMath::CeilLogTwo(Resolution.Y);
			}

			if (Settings->PadResolutionToSquare())
			{
				const int32 MaxDim = FMath::Max(Resolution.X, Resolution.Y);
				Resolution.X = Resolution.Y = MaxDim;
			}

			if (Resolution != InputResolution)
			{
				// Mip zero is copied at (0, 0), so preserve its minimum corner and world-space texel size as the bounds expand.
				const FVector ResolutionScale(double(Resolution.X) / InputResolution.X, double(Resolution.Y) / InputResolution.Y, 1.0);
				const FVector PaddedOrigin = OutputInfo.Transform.TransformPosition(ResolutionScale - FVector::OneVector);
				OutputInfo.Transform.SetTranslation(PaddedOrigin);
				OutputInfo.Transform.SetScale3D(OutputInfo.Transform.GetScale3D() * ResolutionScale);
			}

			// RenderTargetable lets the mip pass render into each mip. Arrays also need TargetArraySlicesIndependently so individual slices can be bound as render targets.
			FRDGTextureDesc OutputTextureDesc;
			if (OutputInfo.bIsArray)
			{
				OutputTextureDesc = FRDGTextureDesc::Create2DArray(
					Resolution,
					OutputFormat,
					FClearValueBinding::Transparent,
					ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV | ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::TargetArraySlicesIndependently,
					InputTexture2D->GetArraySize()
				);
			}
			else
			{
				OutputTextureDesc = FRDGTextureDesc::Create2D(
					Resolution,
					OutputFormat,
					FClearValueBinding::Transparent,
					ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV | ETextureCreateFlags::RenderTargetable
				);
			}

			OutputTextureDesc.NumMips = FMath::FloorLog2(FMath::Max(Resolution.X, Resolution.Y)) + 1;

			// For a single texture backed by one slice of an array resource, copy that slice (not slice 0) into the 2D output.
			int32 SourceSliceIndex = 0;
			if (!OutputInfo.bIsArray)
			{
				if (const UPCGTexture2DSingleBaseData* SingleData = Cast<UPCGTexture2DSingleBaseData>(InputTexture2D))
				{
					SourceSliceIndex = SingleData->GetTextureSlice();
				}
			}

			FDispatchInfo& Dispatch = Dispatches.Emplace_GetRef();
			Dispatch.InputTextureHandle = InputTextureHandle;
			Dispatch.InputTextureRHI = InputTextureRHI;
			Dispatch.OutputDesc = OutputTextureDesc;
			Dispatch.OutputIndex = OutputIndex;
			Dispatch.SourceSliceIndex = SourceSliceIndex;
		}

		if (Dispatches.IsEmpty())
		{
			// No valid inputs - fall through; subsequent phases will be no-ops.
			return true;
		}

		Context->bSubmittedRenderCommands = true;

		const EPCGTextureDownsampleMode Mode = Settings->GetMode();
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
		TUniquePtr<TPromise<FPCGGPUTimingData>> TimingPromise = Context->CreateGPUTimingPromise();
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

		ENQUEUE_RENDER_COMMAND(PCGDownsampleTexture)([
			ContextHandle = Context->GetOrCreateHandle(),
			Dispatches = MoveTemp(Dispatches),
			Mode
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
			, TimingPromise = MoveTemp(TimingPromise)
#endif
		](FRHICommandListImmediate& RHICmdList) mutable
		{
			LLM_SCOPE_BYTAG(PCG);

			FPCGContext::FSharedContext<FPCGDownsampleTextureContext> SharedContext(ContextHandle);
			FPCGDownsampleTextureContext* ContextInner = SharedContext.Get();
			if (!ContextInner)
			{
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
				if (TimingPromise)
				{
					TimingPromise->SetValue(FPCGGPUTimingData{});
				}
#endif
				return;
			}

			FRDGBuilder GraphBuilder(RHICmdList);

			TArray<TRefCountPtr<IPooledRenderTarget>> ExportedTextures;
			ExportedTextures.SetNum(Dispatches.Num());

			{
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
				UE::RHI::GPUProfiler::FGPUStat* GPUStat = nullptr;
				if (TimingPromise)
				{
					GPUStat = new FPCGGPUTimingStat(TEXT("PCGDownsampleTexture"), TEXT("PCG Downsample Texture"), MoveTemp(*TimingPromise));
				}
				const ERDGScopeFlags ScopeFlags = GPUStat ? ERDGScopeFlags::Stat : ERDGScopeFlags::None;
				RDG_EVENT_SCOPE_IMPL(GraphBuilder, true, ScopeFlags, GPUStat, TEXT("PCGDownsampleTexture"), nullptr);
#else
				RDG_EVENT_SCOPE(GraphBuilder, "PCGDownsampleTexture");
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

#if !UE_BUILD_SHIPPING
				RenderCaptureInterface::FScopedCapture RenderCapture(PCGDownsampleTexture::TriggerGPUCaptureDispatchIndex > 0, GraphBuilder, TEXT("PCGDownsampleTexture"));
				PCGDownsampleTexture::TriggerGPUCaptureDispatchIndex = FMath::Max(PCGDownsampleTexture::TriggerGPUCaptureDispatchIndex - 1, 0);
#endif // !UE_BUILD_SHIPPING

				for (int32 DispatchIndex = 0; DispatchIndex < Dispatches.Num(); ++DispatchIndex)
				{
					const FDispatchInfo& Dispatch = Dispatches[DispatchIndex];

					const TRefCountPtr<IPooledRenderTarget> InputPooled = Dispatch.InputTextureHandle ? Dispatch.InputTextureHandle : CreateRenderTarget(Dispatch.InputTextureRHI, TEXT("PCGDownsampleInput"));
					FRDGTextureRef InputTexture = GraphBuilder.RegisterExternalTexture(InputPooled);
					FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(Dispatch.OutputDesc, TEXT("PCGDownsampledTexture"));

					if (InputTexture->Desc.Extent != OutputTexture->Desc.Extent)
					{
						// Clear every slice so added texels cannot introduce arbitrary values into the mip chain.
						FRDGTextureClearInfo ClearInfo;
						ClearInfo.NumSlices = Dispatch.OutputDesc.ArraySize;
						AddClearRenderTargetPass(GraphBuilder, OutputTexture, ClearInfo);
					}

					// Populate mip 0
					if (InputTexture->Desc.Format != OutputTexture->Desc.Format)
					{
						const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

						FRDGDrawTextureInfo DrawInfo;
						DrawInfo.Size = InputTexture->Desc.Extent;
						DrawInfo.NumMips = 1;
						DrawInfo.SourceSliceIndex = static_cast<uint32>(Dispatch.SourceSliceIndex);
						DrawInfo.DestSliceIndex = 0;
						DrawInfo.NumSlices = Dispatch.OutputDesc.ArraySize;

						if (InputTexture->Desc.IsTextureArray())
						{
							// For arrays we can't use AddDrawTexturePass since it binds the source slice via a texture view, which the OpenGL-ES RHI does not support. AddCopyTextureArraySlicePass selects the slice in-shader instead.
							PCGTextureCopy::AddCopyTextureArraySlicePass(GraphBuilder, ShaderMap, InputTexture, OutputTexture, DrawInfo);
						}
						else
						{
							AddDrawTexturePass(GraphBuilder, ShaderMap, InputTexture, OutputTexture, DrawInfo);
						}
					}
					else
					{
						FRHICopyTextureInfo CopyInfo;
						CopyInfo.Size = FIntVector(InputTexture->Desc.Extent.X, InputTexture->Desc.Extent.Y, 1);
						CopyInfo.SourceMipIndex = 0;
						CopyInfo.DestMipIndex = 0;
						CopyInfo.NumMips = 1;
						CopyInfo.SourceSliceIndex = Dispatch.SourceSliceIndex;
						CopyInfo.DestSliceIndex = 0;
						CopyInfo.NumSlices = Dispatch.OutputDesc.ArraySize;

						AddCopyTexturePass(GraphBuilder, InputTexture, OutputTexture, CopyInfo);
					}

					// Downsample passes to populate rest of mips
					{
						PCGTextureDownsample::FParams Params;
						Params.Texture = OutputTexture;
						Params.Sampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
						Params.SliceIndex = 0;
						Params.NumSlices = Dispatch.OutputDesc.ArraySize;
						Params.Mode = Mode;

						PCGTextureDownsample::DownsampleTexture(GraphBuilder, Params);
					}

					ExportedTextures[DispatchIndex] = GraphBuilder.ConvertToExternalTexture(OutputTexture);
					GraphBuilder.SetTextureAccessFinal(OutputTexture, ERHIAccess::SRVCompute);
				}
			}

			GraphBuilder.Execute();

			// Pass exported buffer back to game thread and wake up this element.
			ExecuteOnGameThread(UE_SOURCE_LOCATION, [ContextHandle, ExportedTextures = MoveTemp(ExportedTextures), Dispatches = MoveTemp(Dispatches)]() mutable
			{
				LLM_SCOPE_BYTAG(PCG);

				FPCGContext::FSharedContext<FPCGDownsampleTextureContext> SharedContext(ContextHandle);
				if (FPCGDownsampleTextureContext* Context = SharedContext.Get())
				{
					for (int32 DispatchIndex = 0; DispatchIndex < Dispatches.Num(); ++DispatchIndex)
					{
						Context->TextureOutputInfo[Dispatches[DispatchIndex].OutputIndex].OutputHandle = MoveTemp(ExportedTextures[DispatchIndex]);
					}
					Context->bIsPaused = false;
				}
			});
		});

		// Render command will wake this task up after completing.
		Context->bIsPaused = true;

		return false;
	}

	if (Algo::AnyOf(Context->TextureOutputInfo, [](const FPCGDownsampleTextureContext::FTextureOutputInfo& InInfo) { return !InInfo.OutputHandle; }))
	{
		UE_LOGF(LogPCG, Error, "Downsample operation failed - null output texture handle encountered.");
		return true;
	}

	if (!Context->bCreatedOutputData)
	{
		for (FPCGDownsampleTextureContext::FTextureOutputInfo& OutputInfo : Context->TextureOutputInfo)
		{
			if (!OutputInfo.bIsArray)
			{
				OutputInfo.OutputData = FPCGContext::NewObject_AnyThread<UPCGTextureData>(Context);
				OutputInfo.OutputData->Filter = OutputInfo.Filter;
			}
			else
			{
				OutputInfo.OutputData = FPCGContext::NewObject_AnyThread<UPCGTexture2DArrayData>(Context);
			}

			FPCGTaggedData& OutTaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
			OutTaggedData.Data = OutputInfo.OutputData;
			OutTaggedData.Pin = PCGPinConstants::DefaultOutputLabel;
		}

		Context->bCreatedOutputData = true;
	}

	bool bAllInitialized = true;

	for (FPCGDownsampleTextureContext::FTextureOutputInfo& OutputInfo : Context->TextureOutputInfo)
	{
		if (UPCGTextureData* TextureData = Cast<UPCGTextureData>(OutputInfo.OutputData))
		{
			bAllInitialized &= TextureData->Initialize(OutputInfo.OutputHandle, /*InTextureIndex=*/0, OutputInfo.Transform);
		}
		else if (UPCGTexture2DArrayData* TextureArrayData = Cast<UPCGTexture2DArrayData>(OutputInfo.OutputData))
		{
			FPCGTexture2DArrayDataInitParams Params;
			Params.Transform = OutputInfo.Transform;
			Params.Filter = OutputInfo.Filter;

			bAllInitialized &= TextureArrayData->Initialize(OutputInfo.OutputHandle, Params);
		}
	}

	return bAllInitialized;
}

#undef LOCTEXT_NAMESPACE
