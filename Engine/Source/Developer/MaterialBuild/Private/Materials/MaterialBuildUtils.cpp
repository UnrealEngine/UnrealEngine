// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialBuildUtils.h"
#include "Engine/Texture.h"
#include "HAL/IConsoleManager.h"

namespace UE::MaterialBuild
{

int32 GetLWCTruncateMode()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.MaterialEditor.LWCTruncateMode"));
	const int32 LWCTruncateValue = CVar ? CVar->GetValueOnAnyThread() : 0;
	return LWCTruncateValue;
}

void GetTextureAddressForSamplerSource(const UTexture* InTexture, ESamplerSourceMode InSamplerSource, TextureAddress& OutStaticAddressX, TextureAddress& OutStaticAddressY, TextureAddress& OutStaticAddressZ)
{
	// StaticAddress mode at time of compile
	// This may not be 100% correct, if SamplerSource is set to 'SSM_FromTextureAsset', as texture parameter may change the address mode in a derived instance
	OutStaticAddressX = TA_Wrap;
	OutStaticAddressY = TA_Wrap;
	OutStaticAddressZ = TA_Wrap;

#if WITH_EDITOR
	if (InTexture && InTexture->IsUDIM())
	{
		// UDIM (multi-block) texture are forced to use wrap address mode
		// This is important for supporting VT stacks made from UDIMs with differing number of blocks, as this requires wrapping vAddress for certain layers
		OutStaticAddressX = TA_Wrap;
		OutStaticAddressY = TA_Wrap;
		OutStaticAddressZ = TA_Wrap;
		return;
	}
#endif

	switch (InSamplerSource)
	{
		case SSM_FromTextureAsset:
			if (InTexture)
			{
				OutStaticAddressX = InTexture->GetTextureAddressX();
				OutStaticAddressY = InTexture->GetTextureAddressY();
				OutStaticAddressZ = InTexture->GetTextureAddressZ();
			}
			break;
		case SSM_Wrap_WorldGroupSettings:
			OutStaticAddressX = TA_Wrap;
			OutStaticAddressY = TA_Wrap;
			OutStaticAddressZ = TA_Wrap;
			break;
		case SSM_Clamp_WorldGroupSettings:
		case SSM_TerrainWeightmapGroupSettings:
			OutStaticAddressX = TA_Clamp;
			OutStaticAddressY = TA_Clamp;
			OutStaticAddressZ = TA_Clamp;
			break;
		default:
			checkNoEntry();
			break;
	}
}

} // namespace UE::MaterialBuild
