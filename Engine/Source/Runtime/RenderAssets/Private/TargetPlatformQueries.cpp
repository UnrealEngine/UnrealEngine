// Copyright Epic Games, Inc. All Rights Reserved.

#include "TargetPlatformQueries.h"

#include "Engine/TextureLODSettings.h"
#include "Interfaces/ITargetPlatform.h"

namespace UE::TargetPlatformQueries
{

const UTextureLODSettings& GetLODSettings(const ITargetPlatformSettings& Settings)
{
#if WITH_ENGINE
	return Settings.GetTextureLODSettings();
#else
	return *GetDefault<UTextureLODSettings>();
#endif
}

void GetTextureFormats(const ITargetPlatformControls& Controls, const UTexture* Texture, TArray<TArray<FName>>& OutFormats)
{
#if WITH_ENGINE
	Controls.GetTextureFormats(Texture, OutFormats);
#endif
}

bool SupportsLQCompressionTextureFormat(const ITargetPlatformControls& Controls)
{
#if WITH_ENGINE
	return Controls.SupportsLQCompressionTextureFormat();
#else
	return false;
#endif
}

void GetTextureSizeLimits(const ITargetPlatformControls& Controls, uint64& OutMaxSurfaceBytes, uint64& OutMaxPackageBytes)
{
#if WITH_ENGINE
	Controls.GetTextureSizeLimits(OutMaxSurfaceBytes, OutMaxPackageBytes);
#else
	OutMaxSurfaceBytes = OutMaxPackageBytes = MAX_uint64;
#endif
}

FName FinalizeVirtualTextureLayerFormat(const ITargetPlatformControls& Controls, FName Format)
{
#if WITH_ENGINE
	return Controls.FinalizeVirtualTextureLayerFormat(Format);
#else
	return Format;
#endif
}

bool AllowAudioVisualData(const ITargetPlatformControls& Controls)
{
#if WITH_ENGINE
	return Controls.AllowAudioVisualData();
#else
	return true;
#endif
}

} // UE::TargetPlatformQueries
