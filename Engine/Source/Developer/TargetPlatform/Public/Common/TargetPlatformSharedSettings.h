// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/NameTypes.h"

#if WITH_ENGINE

class FStaticMeshLODSettings;

namespace Audio
{
	class FAudioFormatSettings;
}

namespace UE::TargetPlatform
{
	/**
	 * Returns the shared FStaticMeshLODSettings for an ini platform, parsing it on first request.
	 *
	 * A TargetPlatform object exists for every discovered platform, but these settings are a pure
	 * function of the platform's ini hierarchy, so the Game/Editor/Server/Client and cook-flavor
	 * variants of one ini platform all produce identical results. Sharing one instance avoids
	 * re-parsing per variant - LinuxArm64 alone has fifteen.
	 *
	 * Thread safe. The returned reference is valid for the lifetime of the process.
	 */
	TARGETPLATFORM_API const FStaticMeshLODSettings& GetSharedStaticMeshLODSettings(FName IniPlatformName);

	/** As GetSharedStaticMeshLODSettings, for Audio::FAudioFormatSettings. */
	TARGETPLATFORM_API const Audio::FAudioFormatSettings& GetSharedAudioFormatSettings(FName IniPlatformName);
}

#endif // WITH_ENGINE
