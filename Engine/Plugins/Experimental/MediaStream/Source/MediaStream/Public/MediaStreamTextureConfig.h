// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MediaTexture.h"

#include "MediaStreamTextureConfig.generated.h"

class UMediaTexture;

USTRUCT(BlueprintType)
struct FMediaStreamTextureConfig
{
	GENERATED_BODY()

	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Media Stream|Texture")
	bool bEnableMipGen = false;

	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Media Stream|Texture")
	uint8 MipGenCount = 1;

	MEDIASTREAM_API bool operator==(const FMediaStreamTextureConfig& InOther) const;

	void ApplyConfig(UMediaTexture& InMediaTexture) const;
};
