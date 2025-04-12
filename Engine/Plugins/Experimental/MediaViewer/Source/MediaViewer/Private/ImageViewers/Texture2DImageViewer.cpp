// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImageViewers/Texture2DImageViewer.h"

#include "AssetRegistry/AssetData.h"
#include "Brushes/SlateImageBrush.h"
#include "Engine/Texture2D.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "MediaViewerUtils.h"
#include "Misc/Optional.h"
#include "Misc/TVariant.h"

#define LOCTEXT_NAMESPACE "Texture2DImageViewer"

namespace UE::MediaViewer::Private
{

const FLazyName FTexture2DImageViewer::ItemTypeName = TEXT("Texture2D");

bool FTexture2DImageViewer::FFactory::SupportsAsset(const FAssetData& InAssetData) const
{
	if (UClass* Class = InAssetData.GetClass(EResolveClass::Yes))
	{
		return Class->IsChildOf<UTexture2D>();
	}

	return false;
}

TSharedPtr<FMediaImageViewer> FTexture2DImageViewer::FFactory::CreateImageViewer(const FAssetData& InAssetData) const
{
	if (UObject* Object = InAssetData.GetAsset())
	{
		return CreateImageViewer(TNotNull<UObject*>(Object));
	}

	return nullptr;
}

TSharedPtr<FMediaViewerLibraryItem> FTexture2DImageViewer::FFactory::CreateLibraryItem(const FAssetData& InAssetData) const
{
	if (UObject* Object = InAssetData.GetAsset())
	{
		return CreateLibraryItem(TNotNull<UObject*>(Object));
	}

	return nullptr;
}

bool FTexture2DImageViewer::FFactory::SupportsObject(TNotNull<UObject*> InObject) const
{
	return InObject->IsA<UTexture2D>();
}

TSharedPtr<FMediaImageViewer> FTexture2DImageViewer::FFactory::CreateImageViewer(TNotNull<UObject*> InObject) const
{
	if (UTexture2D* Texture = Cast<UTexture2D>(InObject))
	{
		return MakeShared<FTexture2DImageViewer>(Texture);
	}

	return nullptr;
}

TSharedPtr<FMediaViewerLibraryItem> FTexture2DImageViewer::FFactory::CreateLibraryItem(TNotNull<UObject*> InObject) const
{
	if (UTexture2D* Texture = Cast<UTexture2D>(InObject))
	{
		return MakeShared<FTexture2DImageViewer::FItem>(
			FText::FromName(Texture->GetFName()),
			FText::Format(LOCTEXT("ToolTipFromat", "{0} [Texture 2D - {1}x{2}]"), FText::FromString(Texture->GetPathName()), FText::AsNumber(Texture->GetSurfaceWidth()), FText::AsNumber(Texture->GetSurfaceHeight())),
			Texture->HasAnyFlags(EObjectFlags::RF_Transient) || Texture->IsIn(GetTransientPackage()),
			Texture
		);
	}

	return nullptr;	
}

bool FTexture2DImageViewer::FFactory::SupportsItemType(FName InItemType) const
{
	return InItemType == FTexture2DImageViewer::ItemTypeName;
}

TSharedPtr<FMediaViewerLibraryItem> FTexture2DImageViewer::FFactory::CreateLibraryItem(const FMediaViewerLibraryItem& InSavedItem) const
{
	return MakeShared<FTexture2DImageViewer::FItem>(FPrivateToken(), InSavedItem);
}

FTexture2DImageViewer::FItem::FItem(const FText& InName, const FText& InToolTip, bool bInTransient, TNotNull<UTexture2D*> InTexture)
	: FItem(FGuid::NewGuid(), InName, InToolTip, bInTransient, InTexture)
{
}

FTexture2DImageViewer::FItem::FItem(const FGuid& InId, const FText& InName, const FText& InToolTip, bool bInTransient,
	TNotNull<UTexture2D*> InTexture)
	: FMediaViewerLibraryItem(InId, InName, InToolTip, bInTransient, InTexture->GetPathName())
{
}

FTexture2DImageViewer::FItem::FItem(FPrivateToken&& InPrivateToken, const FMediaViewerLibraryItem& InItem)
	: FMediaViewerLibraryItem(InItem.GetId(), InItem.Name, InItem.ToolTip, InItem.IsTransient(), InItem.GetStringValue())
{
}

FName FTexture2DImageViewer::FItem::GetItemType() const
{
	return FTexture2DImageViewer::ItemTypeName;
}

FText FTexture2DImageViewer::FItem::GetItemTypeDisplayName() const
{
	return LOCTEXT("Texture2D", "Texture 2D");
}

TSharedPtr<FSlateBrush> FTexture2DImageViewer::FItem::CreateThumbnail()
{
	if (StringValue.IsEmpty())
	{
		return nullptr;
	}

	if (!Texture)
	{
		Texture = LoadObject<UTexture2D>(GetTransientPackage(), *StringValue);

		if (!Texture)
		{
			return nullptr;
		}
	}

	TSharedRef<FSlateImageBrush> ThumbnailBrush = MakeShared<FSlateImageBrush>(Texture, FVector2D(Texture->GetSurfaceWidth(), Texture->GetSurfaceDepth()));

	return ThumbnailBrush;
}

TSharedPtr<FMediaImageViewer> FTexture2DImageViewer::FItem::CreateImageViewer() const
{
	if (StringValue.IsEmpty())
	{
		return nullptr;
	}

	if (!Texture)
	{
		Texture = LoadAssetFromString<UTexture2D>(StringValue);

		if (!Texture)
		{
			return nullptr;
		}
	}

	if (Id.IsValid())
	{
		return MakeShared<FTexture2DImageViewer>(Id, Texture);
	}

	return MakeShared<FTexture2DImageViewer>(Texture);
}

TSharedPtr<FMediaViewerLibraryItem> FTexture2DImageViewer::FItem::Clone() const
{
	if (StringValue.IsEmpty())
	{
		return nullptr;
	}

	return MakeShared<FTexture2DImageViewer::FItem>(FPrivateToken(), *this);
}

FString FTexture2DImageViewer::FItem::GetReferencerName() const
{
	static const FString ReferencerName = TEXT("FTexture2DImageViewer");
	return ReferencerName;
}

void FTexture2DImageViewer::FItem::AddReferencedObjects(FReferenceCollector& Collector)
{
	if (Texture)
	{
		Collector.AddReferencedObject(Texture);
	}
}

FTexture2DImageViewer::FTexture2DImageViewer(TNotNull<UTexture2D*> InTexture)
	: FTexture2DImageViewer(FGuid::NewGuid(), InTexture)
{
}

FTexture2DImageViewer::FTexture2DImageViewer(const FGuid& InId, TNotNull<UTexture2D*> InTexture)
	: FMediaImageViewer({
		InId,
		FIntPoint(InTexture->GetSurfaceWidth(), InTexture->GetSurfaceHeight()),
		InTexture->GetPlatformData()->Mips.Num(),
		FText::FromName(InTexture->GetFName())
	})
	, MipCache(InTexture)
{
	TextureSettings.Texture = InTexture;

	Brush = MakeShared<FSlateImageBrush>(
		InTexture,
		FVector2D(InTexture->GetSurfaceWidth(), InTexture->GetSurfaceHeight())
	);
}

TSharedPtr<FMediaViewerLibraryItem> FTexture2DImageViewer::CreateLibraryItem() const
{
	UTexture2D* Texture = TextureSettings.Texture;

	if (!Texture)
	{
		return nullptr;
	}

	return MakeShared<FItem>(
		ImageInfo.Id,
		FText::FromName(Texture->GetFName()),
		FText::Format(LOCTEXT("ToolTipFromat", "{0} [Texture 2D - {1}x{2}]"), FText::FromString(Texture->GetPathName()), FText::AsNumber(Texture->GetSurfaceWidth()), FText::AsNumber(Texture->GetSurfaceHeight())),
		Texture->HasAnyFlags(EObjectFlags::RF_Transient) || Texture->IsIn(GetTransientPackage()),
		Texture
	);
}

TOptional<TVariant<FColor, FLinearColor>> FTexture2DImageViewer::GetPixelColor(const FIntPoint& InPixelCoords, int32 InMipLevel) const
{
	if (InPixelCoords.X < 0 || InPixelCoords.Y < 0)
	{
		return {};
	}

	UTexture2D* Texture = TextureSettings.Texture;

	if (!Texture)
	{
		return {};
	}

	const FIntPoint TextureSize = {static_cast<int32>(Texture->Source.GetSizeX()), static_cast<int32>(Texture->Source.GetSizeY())};

	if (InPixelCoords.X >= TextureSize.X || InPixelCoords.Y >= TextureSize.Y)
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

TSharedPtr<FStructOnScope> FTexture2DImageViewer::GetCustomSettingsOnScope() const
{
	return MakeShared<FStructOnScope>(
		FTexture2DImageViewerSettings::StaticStruct(),
		reinterpret_cast<uint8*>(&const_cast<FTexture2DImageViewerSettings&>(TextureSettings))
	);
}

void FTexture2DImageViewer::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddPropertyReferencesWithStructARO(
		FTexture2DImageViewerSettings::StaticStruct(),
		&TextureSettings
	);
}

FString FTexture2DImageViewer::GetReferencerName() const
{
	static const FString ReferencerName = TEXT("FTexture2DImageViewer");
	return ReferencerName;
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
