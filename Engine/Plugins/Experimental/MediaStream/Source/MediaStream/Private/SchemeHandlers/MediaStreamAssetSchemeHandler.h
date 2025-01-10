// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IMediaStreamSchemeHandler.h"

class UMediaSource;

#if WITH_EDITOR
struct EVisibility;
struct FAssetData;
#endif

class FMediaStreamAssetSchemeHandler : public IMediaStreamSchemeHandler
{
public:
	static const FLazyName Scheme;

	//~ Begin IMediaStreamSchemeHandler
	virtual FMediaStreamSource CreateSource(UObject* InOuter, const FString& InPath) override;
	virtual UMediaPlayer* CreateOrUpdateMediaPlayer(UMediaStream* InMediaStream, UMediaPlayer* InCurrentPlayer) override;

#if WITH_EDITOR
	virtual void CreatePropertyCustomization(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InDetailsGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
#endif
	//~ End IMediaStreamSchemeHandler

protected:
	UObject* ResolveAsset(const FString& InPath);

#if WITH_EDITOR
	void AddAssetSelector(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InSourceGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils);

	EVisibility GetAssetSelectorVisibility(TWeakPtr<IPropertyHandle> InPropertyHandleWeak) const;

	void OnAssetSelected(const FAssetData& InAssetData, TWeakPtr<IPropertyHandle> InPropertyHandleWeak);
#endif
};
