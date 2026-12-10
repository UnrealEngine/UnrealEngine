// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Features/IModularFeature.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class FConfigCacheIni;
class FString;
class USoundWave;

/** The formats a target platform cooks sound waves to. */
class ITargetPlatformAudioFormats
{
public:
	virtual ~ITargetPlatformAudioFormats() = default;

	virtual FName GetWaveFormat(const USoundWave* Wave) const = 0;
	virtual void GetAllWaveFormats(TArray<FName>& OutFormats) const = 0;
	virtual void GetWaveFormatModuleHints(TArray<FName>& OutHints) const = 0;
	virtual FName GetFallbackFormat() const = 0;
};

/** Registered as a modular feature by the module that owns audio. The target platforms create their formats through it. */
class ITargetPlatformAudioFormatsFactory : public IModularFeature
{
public:
	static FName GetModularFeatureName()
	{
		static const FName Name("TargetPlatformAudioFormats");
		return Name;
	}

	virtual TUniquePtr<ITargetPlatformAudioFormats> Create(FConfigCacheIni* ConfigSystem, const FString& ConfigFilename, const FString& IniPlatformName) = 0;
};
