// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioMixerXAudio2.h"
#include "AudioMixerPlatformXAudio2.h"
#include "AudioMixer.h"
#include "AudioMixerLog.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

void FAudioMixerModuleXAudio2::StartupModule() 
{
	IAudioDeviceModule::StartupModule();

	FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixer"));
	FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixerCore"));

#if PLATFORM_WINDOWS
	// Preload the staged redist before the first delay-loaded XAudio2 call.
	// Leave it loaded for process lifetime so cached imports remain valid.
#if PLATFORM_CPU_ARM_FAMILY && !PLATFORM_WINDOWS_ARM64EC
	const FString RedistPath = FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries/ThirdParty/Windows/XAudio2_9/arm64/xaudio2_9redist.dll"));
#else
	const FString RedistPath = FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries/ThirdParty/Windows/XAudio2_9/x64/xaudio2_9redist.dll"));
#endif
	if (FPlatformProcess::GetDllHandle(*RedistPath) == nullptr)
	{
		UE_LOGF(LogAudioMixer, Warning, "Failed to load %ls", *RedistPath);
	}
#endif
}

bool FAudioMixerModuleXAudio2::IsAudioMixerModule() const
{
	return true;
}

Audio::IAudioMixerPlatformInterface* FAudioMixerModuleXAudio2::CreateAudioMixerPlatformInterface() 
{
	return new Audio::FMixerPlatformXAudio2();
}

#if PLATFORM_WINDOWS
IMPLEMENT_MODULE(FAudioMixerModuleXAudio2, AudioMixerXAudio2);
#endif //PLATFORM_WINDOWS
