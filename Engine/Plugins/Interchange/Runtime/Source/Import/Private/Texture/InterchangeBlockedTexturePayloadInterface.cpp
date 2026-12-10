// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
