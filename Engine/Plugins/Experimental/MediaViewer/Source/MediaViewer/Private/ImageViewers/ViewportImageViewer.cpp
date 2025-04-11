// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImageViewers/ViewportImageViewer.h"

#include "Brushes/SlateImageBrush.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GlobalShader.h"
#include "Math/Vector2D.h"
#include "MediaViewerUtils.h"
#include "Misc/Optional.h"
#include "Misc/TVariant.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "TextureResource.h"
#include "UnrealClient.h"

namespace UE::MediaViewer::Private
{

FViewportImageViewer::FViewportImageViewer(const FMediaImageViewerInfo& InImageInfo)
	: FMediaImageViewer(InImageInfo)
{
}

FViewportImageViewer::~FViewportImageViewer()
{
}

bool FViewportImageViewer::IsValid() const
{
	return FMediaImageViewer::IsValid() && !!GetViewport();
}

TOptional<TVariant<FColor, FLinearColor>> FViewportImageViewer::GetPixelColor(const FIntPoint& InPixelCoords, int32 InMipLevel) const
{
	if (InPixelCoords.X < 0 || InPixelCoords.Y < 0)
	{
		return {};
	}

	UTextureRenderTarget2D* RenderTarget = ViweportSettings.RenderTarget;

	if (!RenderTarget)
	{
		return {};
	}

	const FIntPoint RenderTargetSize = {static_cast<int32>(RenderTarget->Source.GetSizeX()), static_cast<int32>(RenderTarget->Source.GetSizeY())};

	if (InPixelCoords.X >= RenderTargetSize.X || InPixelCoords.Y >= RenderTargetSize.Y)
	{
		return {};
	}

	const FImage* CachedMip = MipCache.GetMipImage(InMipLevel);

	if (!CachedMip)
	{
		return {};
	}

	TVariant<FColor, FLinearColor> Pixel;
	Pixel.Set<FLinearColor>(CachedMip->GetOnePixelLinear(InPixelCoords.X, InPixelCoords.Y));

	return Pixel;
}

TSharedPtr<FStructOnScope> FViewportImageViewer::GetCustomSettingsOnScope() const
{
	return MakeShared<FStructOnScope>(
		FViewportImageViewerSettings::StaticStruct(), 
		reinterpret_cast<uint8*>(&const_cast<FViewportImageViewerSettings&>(ViweportSettings))
	);
}

void FViewportImageViewer::PaintImage(FMediaImagePaintParams& InPaintParams, const FMediaImagePaintGeometry& InPaintGeometry)
{
	if (ViweportSettings.bRealTime)
	{
		RenderViewport();
	}

	FMediaImageViewer::PaintImage(InPaintParams, InPaintGeometry);
}

FString FViewportImageViewer::GetReferencerName() const
{
	static const FString ReferencerName = TEXT("FViewportImageViewer");
	return ReferencerName;
}

void FViewportImageViewer::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddPropertyReferencesWithStructARO(
		FViewportImageViewerSettings::StaticStruct(),
		&ViweportSettings
	);
}

void FViewportImageViewer::CreateBrush()
{
	FViewport* Viewport = GetViewport();

	if (!Viewport)
	{
		return;
	}

	ImageInfo.Size = Viewport->GetSizeXY();

	UTextureRenderTarget2D* RenderTarget = FMediaViewerUtils::CreateRenderTarget(ImageInfo.Size, /* Transparent */ false);
	ViweportSettings.RenderTarget = RenderTarget;

	MipCache = FTextureMipCache(RenderTarget);

	Brush = MakeShared<FSlateImageBrush>(RenderTarget, FVector2D(RenderTarget->GetSurfaceWidth(), RenderTarget->GetSurfaceDepth()));
}

void FViewportImageViewer::RenderViewport(TNotNull<FViewport*> InViewport, TNotNull<UTextureRenderTarget2D*> InRenderTarget, 
	bool bResizeTargetToViewport)
{
	if (bResizeTargetToViewport)
	{
		const FIntPoint ViewportSize = InViewport->GetSizeXY();

		if (ViewportSize.X != InRenderTarget->GetSurfaceWidth()
			|| ViewportSize.Y != InRenderTarget->GetSurfaceHeight())
		{
			InRenderTarget->ResizeTarget(ViewportSize.X, ViewportSize.Y);
		}
	}

	ENQUEUE_RENDER_COMMAND(CopyViewportRenderTarget)(
		[Viewport = InViewport, RenderTarget = InRenderTarget](FRHICommandListImmediate& InRHICmdList)
		{
			FTextureRenderTargetResource* RenderTargetResource = RenderTarget->GetRenderTargetResource();;

			if (!RenderTargetResource)
			{
				return;
			}

			FRDGBuilder GraphBuilder(InRHICmdList);

			FRDGTexture* InputTexture = Viewport->GetRenderTargetTexture(GraphBuilder);

			if (!InputTexture)
			{
				return;
			}

			FRDGTexture* OutputTexture = RenderTargetResource->GetRenderTargetTexture(GraphBuilder);

			if (!OutputTexture)
			{
				return;
			}

			const FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);

			AddDrawTexturePass(GraphBuilder, GlobalShaderMap, InputTexture, OutputTexture, FRDGDrawTextureInfo());

			GraphBuilder.Execute();
		}
	);
}

void FViewportImageViewer::RenderViewport()
{
	FViewport* Viewport = GetViewport();

	if (!Viewport || !::IsValid(ViweportSettings.RenderTarget))
	{
		return;
	}

	ImageInfo.Size = Viewport->GetSizeXY();

	RenderViewport(TNotNull<FViewport*>(Viewport), TNotNull<UTextureRenderTarget2D*>(ViweportSettings.RenderTarget));

	MipCache.Invalidate();
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
