// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImageViewer/MediaImageViewer.h"

#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Math/Vector2D.h"
#include "Misc/TVariant.h"
#include "Widgets/SMediaViewer.h"

namespace UE::MediaViewer
{

const FSlateColorBrush FMediaImageViewer::BackgroundColorBrush(FLinearColor::White);

FMediaImageViewer::FMediaImageViewer(const FMediaImageViewerInfo& InImageInfo)
	: ImageInfo(InImageInfo)
	, PanelSettings(MakeShared<TStructOnScope<FMediaImageViewerPanelSettings>>())
	, PaintSettings(MakeShared<TStructOnScope<FMediaImagePaintSettings>>())
	, BackgroundImageBrush(static_cast<UObject*>(nullptr), FVector2D(1))
	, Brush(nullptr)
{
	PanelSettings->InitializeAs<FMediaImageViewerPanelSettings>();
	PaintSettings->InitializeAs<FMediaImagePaintSettings>();
}

FMediaImageViewer::~FMediaImageViewer()
{
	static_cast<FStructOnScope&>(PanelSettings.Get()).Destroy();
	static_cast<FStructOnScope&>(PaintSettings.Get()).Destroy();
}

void FMediaImageViewer::UpdateId(const FGuid& InId)
{
	ImageInfo.Id = InId;
}

void FMediaImageViewer::NotifyPostChange(const FPropertyChangedEvent& InPropertyChangedEvent, FProperty* InPropertyThatChanged)
{
	if (UTexture* Texture = GetPanelSettings().BackgroundTexture.LoadSynchronous())
	{
		BackgroundImageBrush.SetResourceObject(Texture);
		BackgroundImageBrush.ImageSize.X = Texture->GetSurfaceWidth();
		BackgroundImageBrush.ImageSize.Y = Texture->GetSurfaceHeight();
	}
	else
	{
		BackgroundImageBrush.SetResourceObject(nullptr);
	}
}

FVector2D FMediaImageViewer::GetViewerCenter(const FVector2D& InViewerSize) const
{
	return InViewerSize * 0.5;
}

FVector2D FMediaImageViewer::GetPaintOffsetForViewerCenter(const FVector2D& InViewerSize) const
{
	return GetViewerCenter(InViewerSize) - (FVector2D(ImageInfo.Size.X, ImageInfo.Size.Y) * 0.5 * GetPaintSettings().Scale);
}

FVector2D FMediaImageViewer::GetPaintOffset(const FVector2D& InViewerSize, const FVector2D& InViewerPosition) const
{
	return GetPaintOffsetForViewerCenter(InViewerSize) + (FVector2D(GetPaintSettings().Offset)) + InViewerPosition;
}

FVector2D FMediaImageViewer::GetPaintSize() const
{
	return FVector2D(ImageInfo.Size.X, ImageInfo.Size.Y) * GetPaintSettings().Scale;
}

FSlateClippingZone FMediaImageViewer::CreateSlateClippingZone(const FGeometry& InGeometry, const FVector2D& InViewerSize, 
	const FVector2D& InViewerPosition, EOrientation InOrientation, const FFloatRange& InUVRange) const
{
	FSlateClippingZone Zone(InGeometry);

	if (InOrientation == Orient_Horizontal)
	{
		const float Offset = InUVRange.GetLowerBound().GetValue() * InViewerSize.X;
		const float Width = InUVRange.Size<float>() * InViewerSize.X;

		Zone.TopLeft.X += Offset + InViewerPosition.X;
		Zone.TopRight.X = Zone.TopLeft.X + Width;

		Zone.BottomLeft.X += Offset + InViewerPosition.X;
		Zone.BottomRight.X = Zone.BottomLeft.X + Width;
	}
	else
	{
		const float Offset = InUVRange.GetLowerBound().GetValue() * InViewerSize.Y;
		const float Height = InUVRange.Size<float>() * InViewerSize.Y;

		Zone.TopLeft.Y += Offset + InViewerPosition.Y;
		Zone.BottomLeft.Y = Zone.TopLeft.Y + Height;

		Zone.TopRight.Y += Offset + InViewerPosition.Y;
		Zone.BottomRight.Y = Zone.TopRight.Y + Height;
	}

	Zone.TopLeft *= InGeometry.Scale;
	Zone.TopRight *= InGeometry.Scale;
	Zone.BottomLeft *= InGeometry.Scale;
	Zone.BottomRight *= InGeometry.Scale;

	return Zone;
}

void FMediaImageViewer::Paint(FMediaImagePaintParams& InPaintParams)
{
	FVector2D PaintOffset = GetPaintOffset(InPaintParams.ViewerSize, InPaintParams.ViewerPosition);
	FVector2D PaintSize = GetPaintSize();
	FPaintGeometry PaintGeometry = InPaintParams.AllottedGeometry.ToPaintGeometry(PaintSize, FSlateLayoutTransform(PaintOffset));

	const FMediaImagePaintGeometry Geometry = {
		MoveTemp(PaintOffset),
		MoveTemp(PaintSize),
		MoveTemp(PaintGeometry)
	};

	const FSlateClippingZone ClippingZone = CreateSlateClippingZone(
		InPaintParams.AllottedGeometry,
		InPaintParams.ViewerSize,
		InPaintParams.ViewerPosition,
		InPaintParams.Orientation,
		InPaintParams.UVRange
	);

	InPaintParams.DrawElements.PushClip(ClippingZone);

	PaintPanel(InPaintParams, Geometry);
	PaintImage(InPaintParams, Geometry);

	InPaintParams.DrawElements.PopClip();
}

void FMediaImageViewer::PaintPanel(FMediaImagePaintParams& InPaintParams, const FMediaImagePaintGeometry& InPaintGeometry)
{
	const FLinearColor AlphaTint = FLinearColor(1.f, 1.f, 1.f, InPaintParams.ImageOpacity);

	if (GetPanelSettings().BackgroundColor.IsSet())
	{
		FSlateDrawElement::MakeBox(
			InPaintParams.DrawElements,
			InPaintParams.LayerId,
			InPaintGeometry.Geometry,
			&BackgroundColorBrush,
			ESlateDrawEffect::NoPixelSnapping,
			GetPanelSettings().BackgroundColor.GetValue() * AlphaTint
		);

		++InPaintParams.LayerId;
	}

	if (BackgroundImageBrush.GetResourceObject())
	{
		FSlateDrawElement::MakeBox(
			InPaintParams.DrawElements,
			InPaintParams.LayerId,
			InPaintGeometry.Geometry,
			&BackgroundImageBrush,
			ESlateDrawEffect::NoPixelSnapping,
			AlphaTint
		);

		++InPaintParams.LayerId;
	}
}

void FMediaImageViewer::PaintImage(FMediaImagePaintParams& InPaintParams, const FMediaImagePaintGeometry& InPaintGeometry)
{
	if (!Brush.IsValid())
	{
		return;
	}

	ESlateDrawEffect DrawEffects = ESlateDrawEffect::NoPixelSnapping;
	
	if (UTextureRenderTarget2D* RenderTarget = Cast<UTextureRenderTarget2D>(Brush->GetResourceObject()))
	{
		DrawEffects |= ESlateDrawEffect::PreMultipliedAlpha | ESlateDrawEffect::NoGamma;
	}

	FSlateDrawElement::MakeBox(
		InPaintParams.DrawElements,
		InPaintParams.LayerId,
		InPaintGeometry.Geometry,
		Brush.Get(),
		DrawEffects,
		GetPaintSettings().Tint * FLinearColor(1.f, 1.f, 1.f, InPaintParams.ImageOpacity)
	);

	++InPaintParams.LayerId;
}

} // UE::MediaViewer
