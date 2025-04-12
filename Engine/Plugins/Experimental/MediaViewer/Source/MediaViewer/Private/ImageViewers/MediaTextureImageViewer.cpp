// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImageViewers/MediaTextureImageViewer.h"

#include "AssetRegistry/AssetData.h"
#include "Brushes/SlateImageBrush.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/Vector2D.h"
#include "MediaTexture.h"
#include "MediaViewerUtils.h"
#include "Misc/Optional.h"
#include "Misc/TVariant.h"

#define LOCTEXT_NAMESPACE "MediaTextureImageViewer"

namespace UE::MediaViewer::Private
{

const FLazyName FMediaTextureImageViewer::ItemTypeName = TEXT("MediaTexture");

bool FMediaTextureImageViewer::FFactory::SupportsAsset(const FAssetData& InAssetData) const
{
	if (UClass* Class = InAssetData.GetClass(EResolveClass::Yes))
	{
		return Class->IsChildOf<UMediaTexture>();
	}

	return false;
}

TSharedPtr<FMediaImageViewer> FMediaTextureImageViewer::FFactory::CreateImageViewer(const FAssetData& InAssetData) const
{
	if (UObject* Object = InAssetData.GetAsset())
	{
		return CreateImageViewer(TNotNull<UObject*>(Object));
	}

	return nullptr;
}

TSharedPtr<FMediaViewerLibraryItem> FMediaTextureImageViewer::FFactory::CreateLibraryItem(const FAssetData& InAssetData) const
{
	if (UObject* Object = InAssetData.GetAsset())
	{
		return CreateLibraryItem(TNotNull<UObject*>(Object));
	}

	return nullptr;
}

bool FMediaTextureImageViewer::FFactory::SupportsObject(TNotNull<UObject*> InObject) const
{
	return InObject->IsA<UMediaTexture>();
}

TSharedPtr<FMediaImageViewer> FMediaTextureImageViewer::FFactory::CreateImageViewer(TNotNull<UObject*> InObject) const
{
	if (UMediaTexture* MediaTexture = Cast<UMediaTexture>(InObject))
	{
		return MakeShared<FMediaTextureImageViewer>(MediaTexture);
	}

	return nullptr;
}

TSharedPtr<FMediaViewerLibraryItem> FMediaTextureImageViewer::FFactory::CreateLibraryItem(TNotNull<UObject*> InObject) const
{
	if (UMediaTexture* MediaTexture = Cast<UMediaTexture>(InObject))
	{
		return MakeShared<FMediaTextureImageViewer::FItem>(
			FText::FromName(MediaTexture->GetFName()),
			FText::Format(LOCTEXT("ToolTipFromat", "{0} [Media Texture - {1}x{2}]"), FText::FromString(MediaTexture->GetPathName()), FText::AsNumber(MediaTexture->GetSurfaceWidth()), FText::AsNumber(MediaTexture->GetSurfaceHeight())),
			MediaTexture->HasAnyFlags(EObjectFlags::RF_Transient) || MediaTexture->IsIn(GetTransientPackage()),
			MediaTexture
		);
	}

	return nullptr;	
}

bool FMediaTextureImageViewer::FFactory::SupportsItemType(FName InItemType) const
{
	return InItemType == FMediaTextureImageViewer::ItemTypeName;
}

TSharedPtr<FMediaViewerLibraryItem> FMediaTextureImageViewer::FFactory::CreateLibraryItem(const FMediaViewerLibraryItem& InSavedItem) const
{
	return MakeShared<FMediaTextureImageViewer::FItem>(FPrivateToken(), InSavedItem);
}

FMediaTextureImageViewer::FItem::FItem(const FText& InName, const FText& InToolTip, bool bInTransient, TNotNull<UMediaTexture*> InMediaTexture)
	: FItem(FGuid::NewGuid(), InName, InToolTip, bInTransient, InMediaTexture)
{
}

FMediaTextureImageViewer::FItem::FItem(const FGuid& InId, const FText& InName, const FText& InToolTip, bool bInTransient,
	TNotNull<UMediaTexture*> InMediaTexture)
	: FMediaViewerLibraryItem(InId, InName, InToolTip, bInTransient, InMediaTexture->GetPathName())
{
}

FMediaTextureImageViewer::FItem::FItem(FPrivateToken&& InPrivateToken, const FMediaViewerLibraryItem& InItem)
	: FMediaViewerLibraryItem(InItem.GetId(), InItem.Name, InItem.ToolTip, InItem.IsTransient(), InItem.GetStringValue())
{
}

FName FMediaTextureImageViewer::FItem::GetItemType() const
{
	return FMediaTextureImageViewer::ItemTypeName;
}

FText FMediaTextureImageViewer::FItem::GetItemTypeDisplayName() const
{
	return LOCTEXT("MediaTexture", "Media Texture");
}

TSharedPtr<FSlateBrush> FMediaTextureImageViewer::FItem::CreateThumbnail()
{
	UMediaTexture* MediaTexture = LoadAssetFromString<UMediaTexture>(StringValue);

	if (!MediaTexture)
	{
		return nullptr;
	}

	TSharedRef<FSlateImageBrush> ThumbnailBrush = MakeShared<FSlateImageBrush>(MediaTexture, FVector2D(MediaTexture->GetSurfaceWidth(), MediaTexture->GetSurfaceDepth()));

	return ThumbnailBrush;
}

TSharedPtr<FMediaImageViewer> FMediaTextureImageViewer::FItem::CreateImageViewer() const
{
	UMediaTexture* MediaTexture = LoadAssetFromString<UMediaTexture>(StringValue);

	if (!MediaTexture)
	{
		return nullptr;
	}

	if (Id.IsValid())
	{
		return MakeShared<FMediaTextureImageViewer>(Id, MediaTexture);
	}

	return MakeShared<FMediaTextureImageViewer>(MediaTexture);
}

TSharedPtr<FMediaViewerLibraryItem> FMediaTextureImageViewer::FItem::Clone() const
{
	if (StringValue.IsEmpty())
	{
		return nullptr;
	}

	return MakeShared<FMediaTextureImageViewer::FItem>(FPrivateToken(), *this);
}

FMediaTextureImageViewer::FMediaTextureImageViewer(TNotNull<UMediaTexture*> InMediaTexture)
	: FMediaTextureImageViewer(FGuid::NewGuid(), InMediaTexture)
{
}

FMediaTextureImageViewer::FMediaTextureImageViewer(const FGuid& InId, TNotNull<UMediaTexture*> InMediaTexture)
	: FMediaImageViewer({
		InId,
		FIntPoint(InMediaTexture->GetSurfaceWidth(), InMediaTexture->GetSurfaceHeight()),
		InMediaTexture->GetTextureNumMips(),
		FText::FromName(InMediaTexture->GetFName())
	})
{
	MediaTextureSettings.MediaTexture = InMediaTexture;

	const FIntPoint Size = {
		FMath::RoundToInt(InMediaTexture->GetSurfaceWidth()),
		FMath::RoundToInt(InMediaTexture->GetSurfaceHeight())
	};

	if (Size.X < 2 || Size.Y < 2)
	{
		return;
	}
	
	MediaTextureSettings.TextureRenderMaterial = UMaterialInstanceDynamic::Create(
		FMediaViewerUtils::GetTextureRenderMaterial(),
		GetTransientPackage()
	);

	MediaTextureSettings.TextureRenderMaterial->SetTextureParameterValue(
		FMediaViewerUtils::TextureRenderMaterial_TextureParameterName,
		InMediaTexture
	);

	MediaTextureSettings.RenderTarget = FMediaViewerUtils::RenderMaterial(MediaTextureSettings.TextureRenderMaterial);

	Brush = MakeShared<FSlateImageBrush>(
		InMediaTexture,
		FVector2D(InMediaTexture->GetSurfaceWidth(), InMediaTexture->GetSurfaceHeight())
	);
}

TSharedPtr<FMediaViewerLibraryItem> FMediaTextureImageViewer::CreateLibraryItem() const
{
	UMediaTexture* MediaTexture = MediaTextureSettings.MediaTexture;

	if (!MediaTexture)
	{
		return nullptr;
	}

	return MakeShared<FItem>(
		ImageInfo.Id,
		FText::FromName(MediaTexture->GetFName()),
		FText::Format(LOCTEXT("ToolTipFromat", "{0} [Media Texture - {1}x{2}]"), FText::FromString(MediaTexture->GetPathName()), FText::AsNumber(MediaTexture->GetSurfaceWidth()), FText::AsNumber(MediaTexture->GetSurfaceHeight())),
		MediaTexture->HasAnyFlags(EObjectFlags::RF_Transient) || MediaTexture->IsIn(GetTransientPackage()),
		MediaTexture
	);
}

TOptional<TVariant<FColor, FLinearColor>> FMediaTextureImageViewer::GetPixelColor(const FIntPoint& InPixelCoords, int32 InMipLevel) const
{
	if (InPixelCoords.X < 0 || InPixelCoords.Y < 0)
	{
		return {};
	}

	UTextureRenderTarget2D* RenderTarget = MediaTextureSettings.RenderTarget;

	if (!RenderTarget)
	{
		return {};
	}

	const FIntPoint RenderTargetSize = {static_cast<int32>(RenderTarget->Source.GetSizeX()), static_cast<int32>(RenderTarget->Source.GetSizeY())};

	if (InPixelCoords.X >= RenderTargetSize.X || InPixelCoords.Y >= RenderTargetSize.Y)
	{
		return {};
	}

	TArray64<uint8> MipData;

	if (!RenderTarget->Source.GetMipData(MipData, InMipLevel))
	{
		return {};
	}

	return FMediaViewerUtils::GetPixelColor(MipData, RenderTarget->GetFormat(), RenderTargetSize, InPixelCoords, InMipLevel);
}

TSharedPtr<FStructOnScope> FMediaTextureImageViewer::GetCustomSettingsOnScope() const
{
	return MakeShared<FStructOnScope>(
		FMediaTextureImageViewerSettings::StaticStruct(),
		reinterpret_cast<uint8*>(&const_cast<FMediaTextureImageViewerSettings&>(MediaTextureSettings))
	);
}

void FMediaTextureImageViewer::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddPropertyReferencesWithStructARO(
		FMediaTextureImageViewerSettings::StaticStruct(),
		&MediaTextureSettings
	);
}

FString FMediaTextureImageViewer::GetReferencerName() const
{
	static const FString ReferencerName = TEXT("FMediaTextureImageViewer");
	return ReferencerName;
}

void FMediaTextureImageViewer::PaintImage(FMediaImagePaintParams& InPaintParams, const FMediaImagePaintGeometry& InPaintGeometry)
{
	if (MediaTextureSettings.bRealTime)
	{
		if (UMediaTexture* MediaTexture = MediaTextureSettings.MediaTexture)
		{
			const FIntPoint Size = {
				FMath::RoundToInt(MediaTexture->GetSurfaceWidth()),
				FMath::RoundToInt(MediaTexture->GetSurfaceHeight())
			};

			if (Size.X > 1 && Size.Y > 1)
			{
				FMediaViewerUtils::RenderMaterial(
					MediaTextureSettings.TextureRenderMaterial,
					MediaTextureSettings.RenderTarget
				);
			}
		}
	}

	FMediaImageViewer::PaintImage(InPaintParams, InPaintGeometry);
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
