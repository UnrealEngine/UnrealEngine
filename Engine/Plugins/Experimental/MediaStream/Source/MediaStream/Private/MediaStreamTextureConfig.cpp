// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamTextureConfig.h"

bool FMediaStreamTextureConfig::operator==(const FMediaStreamTextureConfig& InOther) const
{
	return bEnableMipGen == InOther.bEnableMipGen
		&& MipGenCount == InOther.MipGenCount;
}

void FMediaStreamTextureConfig::ApplyConfig(UMediaTexture& InMediaTexture) const
{
	if (InMediaTexture.EnableGenMips == bEnableMipGen && InMediaTexture.NumMips == MipGenCount)
	{
		return;
	}

	InMediaTexture.EnableGenMips = bEnableMipGen;
	InMediaTexture.NumMips = MipGenCount;
	InMediaTexture.UpdateResource();
}
