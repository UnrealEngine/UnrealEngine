// Copyright Epic Games, Inc. All Rights Reserved.

#include "SchemeHandlers/MediaStreamAssetSchemeHandler.h"

#include "IMediaStreamObjectHandler.h"
#include "MediaSource.h"
#include "MediaStream.h"
#include "MediaStreamModule.h"
#include "MediaStreamObjectHandlerManager.h"
#include "MediaStreamSource.h"
#include "MediaStreamSourceBlueprintLibrary.h"

#if WITH_EDITOR
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Text/STextBlock.h"
#endif

#define LOCTEXT_NAMESPACE "MediaStreamAssetSchemeHandler"

const FLazyName FMediaStreamAssetSchemeHandler::Scheme = TEXT("Asset");

FMediaStreamSource FMediaStreamAssetSchemeHandler::CreateSource(UObject* InOuter, const FString& InPath)
{
	FMediaStreamSource Source;

	if (!IsValid(InOuter))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream in FMediaStreamAssetSchemeHandler::CreateSource"));
		return Source;
	}

	Source.Scheme = Scheme;

	UObject* Asset = ResolveAsset(InPath);

	if (!IsValid(Asset))
	{
		return Source;
	}

	UMediaSource* MediaSource = Cast<UMediaSource>(Asset);

	if (!MediaSource)
	{
		return Source;
	}

	Source.Path = InPath;
	Source.Object = MediaSource;

	return Source;
}

UMediaPlayer* FMediaStreamAssetSchemeHandler::CreateOrUpdatePlayer(const FMediaStreamSchemeHandlerCreatePlayerParams& InParams)
{
	if (!IsValid(InParams.MediaStream))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream in FMediaStreamAssetSchemeHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	const FMediaStreamSource& Source = InParams.MediaStream->GetSource();

	if (!IsValid(Source.Object))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Asset in FMediaStreamAssetSchemeHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	return FMediaStreamObjectHandlerManager::Get().CreateOrUpdatePlayer(InParams << Source.Object);
}

UObject* FMediaStreamAssetSchemeHandler::ResolveAsset(const FString& InPath)
{
	FSoftObjectPath SoftPath = InPath;

	if (!UMediaStreamSourceBlueprintLibrary::IsAssetSoftPathValid(SoftPath))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Asset Path in FMediaStreamAssetSchemeHandler::ResolveAsset [%s]"), *InPath);
		return nullptr;
	}

	TSoftObjectPtr<UObject> SoftObjectPtr(SoftPath);
	UObject* Asset = SoftObjectPtr.LoadSynchronous();

	if (!IsValid(Asset))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Asset in FMediaStreamAssetSchemeHandler::ResolveAsset [%s]"), *InPath);
		return nullptr;
	}

	if (!FMediaStreamObjectHandlerManager::Get().CanHandleObject(Asset))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Asset Class in FMediaStreamAssetSchemeHandler::CreateSource [%s]"), *InPath);
		return nullptr;
	}

	return Asset;
}

#if WITH_EDITOR
void FMediaStreamAssetSchemeHandler::CreatePropertyCustomization(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InDetailsGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	AddAssetSelector(InPropertyHandle, InDetailsGroup, InCustomizationUtils);
}

void FMediaStreamAssetSchemeHandler::AddAssetSelector(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InSourceGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	TWeakPtr<IPropertyHandle> PropertyHandleWeak = InPropertyHandle;

	FMediaStreamSource* StreamSource = FMediaStreamSchemeHandlerLibrary::GetStreamSourcePtr(InPropertyHandle);

	if (!StreamSource)
	{
		return;
	}

	TSharedPtr<IPropertyHandle> AssetProperty = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMediaStreamSource, Object), /* Recurse */ false);

	if (!AssetProperty.IsValid())
	{
		return;
	}

	FDetailWidgetRow& AssetSelectRow = InSourceGroup.AddWidgetRow();

	TAttribute<EVisibility> Visibility = TAttribute<EVisibility>::CreateSP(this, &FMediaStreamAssetSchemeHandler::GetAssetSelectorVisibility, PropertyHandleWeak);

	AssetSelectRow.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text(LOCTEXT("Asset", "Asset"))
		.Visibility(Visibility)
	];

	AssetSelectRow.ValueContent()
	[
		SNew(SObjectPropertyEntryBox)
		.ObjectPath_Static(&FMediaStreamSchemeHandlerLibrary::GetPath, PropertyHandleWeak)
		.OnObjectChanged(this, &FMediaStreamAssetSchemeHandler::OnAssetSelected, PropertyHandleWeak)
		.ThumbnailPool(InCustomizationUtils.GetThumbnailPool())
		.DisplayThumbnail(true)
		.AllowedClass(UMediaSource::StaticClass())
		.PropertyHandle(InPropertyHandle)
		.Visibility(Visibility)
	];
}

EVisibility FMediaStreamAssetSchemeHandler::GetAssetSelectorVisibility(TWeakPtr<IPropertyHandle> InPropertyHandleWeak) const
{
	if (FMediaStreamSchemeHandlerLibrary::GetScheme(InPropertyHandleWeak) == Scheme)
	{
		return EVisibility::Visible;
	}

	return EVisibility::Collapsed;
}

void FMediaStreamAssetSchemeHandler::OnAssetSelected(const FAssetData& InAssetData, TWeakPtr<IPropertyHandle> InPropertyHandleWeak)
{
	if (TSharedPtr<IPropertyHandle> PropertyHandle = InPropertyHandleWeak.Pin())
	{
		FMediaStreamSchemeHandlerLibrary::SetSource(PropertyHandle.ToSharedRef(), Scheme, InAssetData.GetSoftObjectPath().ToString());
	}
}
#endif

#undef LOCTEXT_NAMESPACE
