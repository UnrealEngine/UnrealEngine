// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"

#include "TattooBuilder/CharacterTattooBuilderThumbnailPasses.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "Streaming/StreamableRenderResourceState.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtr.h"

#include <atomic>

#if WITH_EDITOR
#include "TextureCompiler.h"
#endif

#define LOCTEXT_NAMESPACE "CharacterEditTattooBuilderTool"

namespace
{
	/** Requests every built mip without changing the resource-wide residency timer. */
	class FScopedTattooArtworkResidency
	{
	public:
		explicit FScopedTattooArtworkResidency(UTexture2D& InTexture)
			: Texture(&InTexture)
			, bForceMiplevelsToBeResident(InTexture.bForceMiplevelsToBeResident)
			, bIgnoreStreamingMipBias(InTexture.bIgnoreStreamingMipBias)
			, bIgnoreDynamicMipBias(InTexture.bIgnoreDynamicMipBias)
		{
			InTexture.bForceMiplevelsToBeResident = true;
			InTexture.bIgnoreStreamingMipBias = true;
			InTexture.bIgnoreDynamicMipBias = true;
			InTexture.StreamIn(FStreamableRenderResourceState::MAX_LOD_COUNT, /*bHighPrio*/ true);
		}

		~FScopedTattooArtworkResidency()
		{
			if (UTexture2D* LiveTexture = Texture.Get())
			{
				LiveTexture->bForceMiplevelsToBeResident = bForceMiplevelsToBeResident;
				LiveTexture->bIgnoreStreamingMipBias = bIgnoreStreamingMipBias;
				LiveTexture->bIgnoreDynamicMipBias = bIgnoreDynamicMipBias;
			}
		}

		/**
		 * Waits for the requested mips and returns whether every built mip is resident. In the editor, a streamed mip missing from
		 * the DDC queues a texture rebuild: that rebuild is finished and the mips requested again before giving up.
		 */
		bool WaitForFullResidency()
		{
			UTexture2D* const LiveTexture = Texture.Get();
			if (LiveTexture == nullptr)
			{
				return false;
			}

			LiveTexture->WaitForStreaming();
#if WITH_EDITOR
			if (!IsFullyResident())
			{
				UTexture* const BaseTexture = LiveTexture;
				FTextureCompilingManager::Get().FinishCompilation(MakeArrayView(&BaseTexture, 1));
				LiveTexture->StreamIn(FStreamableRenderResourceState::MAX_LOD_COUNT, /*bHighPrio*/ true);
				LiveTexture->WaitForStreaming();
			}
#endif
			return IsFullyResident();
		}

		bool IsFullyResident() const
		{
			const UTexture2D* LiveTexture = Texture.Get();
			if (LiveTexture == nullptr)
			{
				return false;
			}

			const FStreamableRenderResourceState State = LiveTexture->GetStreamableResourceState();
			// AssetLODBias mips (LOD bias, cooked out) never reach the GPU, so the compositor can't sample them either.
			return State.IsValid() && State.NumResidentLODs >= State.MaxNumLODs;
		}

	private:
		TWeakObjectPtr<UTexture2D> Texture;
		bool bForceMiplevelsToBeResident = false;
		bool bIgnoreStreamingMipBias = false;
		bool bIgnoreDynamicMipBias = false;
	};
}

UTextureRenderTarget2D* UCharacterEditTattooBuilderTool::MakeArtworkThumbnail(UTexture2D* InArtwork, int32 InSize, FText& OutError)
{
	if (!InArtwork)
	{
		OutError = LOCTEXT("ThumbnailNoArtwork", "A thumbnail needs an artwork texture.");
		return nullptr;
	}
	if (InSize < 8 || InSize > 1024)
	{
		OutError = FText::Format(LOCTEXT("ThumbnailSize", "Thumbnail size {0} must be between 8 and 1024."), InSize);
		return nullptr;
	}
	if (!UE::CharacterEditTools::Shaders::IsTattooThumbnailShadersAvailable())
	{
		OutError = LOCTEXT("ThumbnailNoGPU", "The thumbnail compute pass is not available on this RHI (no renderer).");
		return nullptr;
	}
#if WITH_EDITOR
	if (InArtwork->IsCompiling())
	{
		FTextureCompilingManager::Get().FinishCompilation({ InArtwork });
	}
#endif
	// The pass reads the whole top mip: ignore mip biases and wait for all built mips to avoid a blurry thumbnail.
	FScopedTattooArtworkResidency Residency(*InArtwork);
	const bool bFullyResident = Residency.WaitForFullResidency();
	FTextureResource* const SourceResource = InArtwork->GetResource();
	if (!SourceResource)
	{
		OutError = FText::Format(LOCTEXT("ThumbnailNoResource", "Artwork '{0}' has no texture resource."), FText::FromString(InArtwork->GetPathName()));
		return nullptr;
	}
	if (!bFullyResident)
	{
		OutError = FText::Format(LOCTEXT("ThumbnailIncompleteMipResidency", "Artwork '{0}' could not make every mip resident for thumbnail generation."), FText::FromString(InArtwork->GetPathName()));
		return nullptr;
	}

	UTextureRenderTarget2D* const Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Target->ClearColor = FLinearColor::Transparent;
	// sRGB R8G8B8A8 (the pass writes linear-light results encoded to sRGB, as the gallery cache does).
	Target->InitCustomFormat(InSize, InSize, PF_R8G8B8A8, /*bInForceLinearGamma*/ false);
	Target->UpdateResourceImmediate(/*bClearRenderTarget*/ true);
	FTextureRenderTargetResource* const TargetResource = Target->GameThread_GetRenderTargetResource();
	if (!TargetResource)
	{
		OutError = LOCTEXT("ThumbnailNoTarget", "The thumbnail render target could not be created.");
		return nullptr;
	}
	const bool bSourceSRGB = InArtwork->SRGB;
	const TSharedRef<std::atomic<bool>> bRendered = MakeShared<std::atomic<bool>>(false);
	ENQUEUE_RENDER_COMMAND(TattooArtworkThumbnail)([SourceResource, TargetResource, bSourceSRGB, bRendered](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* const SourceRHI = SourceResource->TextureRHI.GetReference();
		FRHITexture* const TargetRHI = TargetResource->GetRenderTargetTexture();
		if (!SourceRHI || !TargetRHI)
		{
			return;
		}
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("TattooArtworkThumbnail"));
		const FRDGTextureRef Source = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(SourceRHI, TEXT("TattooBuilder.ArtworkThumbnailSource")));
		const FRDGTextureRef Destination = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(TargetRHI, TEXT("TattooBuilder.ArtworkThumbnailTarget")));
		UE::CharacterEditTools::Shaders::AddTattooThumbnailDownsamplePass(GraphBuilder, Source, bSourceSRGB, Destination);
		GraphBuilder.SetTextureAccessFinal(Destination, ERHIAccess::SRVMask);
		GraphBuilder.Execute();
		bRendered->store(true);
	});
	FlushRenderingCommands();
	if (!bRendered->load())
	{
		OutError = FText::Format(LOCTEXT("ThumbnailNoRHI", "Artwork '{0}' has no ordinary RHI texture for thumbnail generation."), FText::FromString(InArtwork->GetPathName()));
		return nullptr;
	}
	OutError = FText::GetEmpty();
	return Target;
}

#undef LOCTEXT_NAMESPACE
