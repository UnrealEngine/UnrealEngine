// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/TargetPlatformAudioFormats.h"

#include "CoreGlobals.h"
#include "Features/IModularFeatures.h"
#include "Misc/ConfigCacheIni.h"
#include "PlatformInfo.h"

namespace UE::TargetPlatform
{

struct FNoAudioFormats final : ITargetPlatformAudioFormats
{
	virtual FName GetWaveFormat(const USoundWave*) const override { return NAME_None; }
	virtual void GetAllWaveFormats(TArray<FName>&) const override {}
	virtual void GetWaveFormatModuleHints(TArray<FName>&) const override {}
	virtual FName GetFallbackFormat() const override { return NAME_None; }
};

}

FTargetPlatformAudioFormats::~FTargetPlatformAudioFormats()
{
	delete Formats.load(std::memory_order_relaxed);
}

const ITargetPlatformAudioFormats& FTargetPlatformAudioFormats::Get(const PlatformInfo::FTargetPlatformInfo& PlatformInfo) const
{
	if (const ITargetPlatformAudioFormats* Existing = Formats.load(std::memory_order_acquire))
	{
		return *Existing;
	}

	TUniquePtr<ITargetPlatformAudioFormats> Created;
	{
		IModularFeatures::FScopedLockModularFeatureList Lock;
		const FName FeatureName = ITargetPlatformAudioFormatsFactory::GetModularFeatureName();
		if (!IModularFeatures::Get().IsModularFeatureAvailable(FeatureName))
		{
			static const UE::TargetPlatform::FNoAudioFormats NoFormats;
			return NoFormats;
		}
		Created = IModularFeatures::Get().GetModularFeature<ITargetPlatformAudioFormatsFactory>(FeatureName).Create(
			FConfigCacheIni::ForPlatform(PlatformInfo.IniPlatformName), GEngineIni, PlatformInfo.IniPlatformName.ToString());
	}

	ITargetPlatformAudioFormats* Expected = nullptr;
	if (Formats.compare_exchange_strong(Expected, Created.Get()))
	{
		return *Created.Release();
	}
	return *Expected;
}
