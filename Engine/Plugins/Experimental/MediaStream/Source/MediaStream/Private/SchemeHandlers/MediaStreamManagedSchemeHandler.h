// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IMediaStreamSchemeHandler.h"

class FMediaStreamManagedSchemeHandler : public IMediaStreamSchemeHandler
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
};
