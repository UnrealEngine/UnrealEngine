// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Interfaces/ITargetPlatformAudioFormats.h"
#include "Interfaces/ITargetPlatformSettings.h"
#include "UObject/NameTypes.h"

class FString;
class FConfigCacheIni;
class USoundWave;
class IAudioFormat;

namespace Audio
{
	class FAudioFormatSettings final : public ITargetPlatformAudioFormats
	{
	public:
		ENGINE_API FAudioFormatSettings(FConfigCacheIni* InConfigSystem, const FString& InConfigFilename, const FString& IniPlatformName);

		ENGINE_API virtual FName GetWaveFormat(const USoundWave* Wave) const override;
		ENGINE_API virtual void GetAllWaveFormats(TArray<FName>& OutFormats) const override;
		ENGINE_API virtual void GetWaveFormatModuleHints(TArray<FName>& OutHints) const override;

		virtual FName GetFallbackFormat() const override { return FallbackFormat; }

	private:
		ENGINE_API void ReadConfiguration(FConfigCacheIni*, const FString& InConfigFilename);

		struct FPlatformWaveState;
		friend struct FPlatformWaveState;
				
		bool IsFormatAllowed(const FPlatformWaveState& InWave) const;
		const IAudioFormat* FindFormat(const FName& InFormatName) const;

		FName IniPlatformName;
		TArray<FName> AllWaveFormats;
		TArray<FName> WaveFormatModuleHints;
		FName PlatformFormat;
		FName PlatformStreamingFormat;
		FName FallbackFormat;
		bool bRestrictToAllWaveFormats = false;
		mutable FCriticalSection AudioFormatCacheCs;
		mutable TMap<FName, IAudioFormat*> AudioFormatCache;
	};

	
}
