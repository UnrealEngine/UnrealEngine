// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IMediaStreamSchemeHandler.h"

class UMediaSource;
struct EVisibility;

class FMediaStreamFileSchemeHandler : public IMediaStreamSchemeHandler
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
	FString ResolveFilePath(const FString& InPath);

	UMediaSource* CreateMediaSource(UObject* InOuter, const FString& InPath);

#if WITH_EDITOR
	void AddFileSelector(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InSourceGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils);

	EVisibility GetFileSelectorVisibility(TWeakPtr<IPropertyHandle> InPropertyHandleWeak) const;

	void OnFilePicked(const FString& InFilePath, TWeakPtr<IPropertyHandle> InPropertyHandleWeak);
#endif
};
