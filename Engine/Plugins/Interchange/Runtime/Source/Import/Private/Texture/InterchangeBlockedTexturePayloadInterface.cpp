// Copyright Epic Games, Inc. All Rights Reserved.

#include "Texture/InterchangeBlockedTexturePayloadInterface.h"
#include "Engine/Texture.h"

TOptional<UE::Interchange::FImportBlockedImage> IInterchangeBlockedTexturePayloadInterface::GetBlockedTexturePayloadData(const UInterchangeSourceData* PayloadSourceData, const FString& PayloadKey)
{
	TOptional<FString> AlternateTexturePath;
	return GetBlockedTexturePayloadData(PayloadKey, AlternateTexturePath);
}

TOptional<UE::Interchange::FImportBlockedImage> IInterchangeBlockedTexturePayloadInterface::GetBlockedTexturePayloadData(const FString& PayloadKey, TOptional<FString>& AlternateTexturePath) const
{
	return {};
}
