// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMixerCVars.h"

#include "AudioMixerDevice.h"
#include "AudioRenderScheduler.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"

namespace AudioMixerCVars
{
	int32 UseRenderScheduler = 1;
	FAutoConsoleVariableRef CVarUseAudioRenderScheduler(
		TEXT("au.UseRenderScheduler"),
		UseRenderScheduler,
		TEXT("Use audio rendering scheduler to handle render dependencies.\n")
		TEXT("0: Disabled, 1: Enabled"),
		ECVF_SaveForNextBoot);

#if ENABLE_AUDIO_DEBUG
	FAutoConsoleCommand AudioRenderSchedulerDumpCmd(
		TEXT("au.RenderScheduler.dump"),
		TEXT("Dump the internal state of audio render scheduler to the log."),
		FConsoleCommandDelegate::CreateStatic(
			[]()
			{
				FAudioDevice* AudioDevice = GEngine != nullptr ? GEngine->GetMainAudioDeviceRaw() : nullptr;
				if (AudioDevice != nullptr)
				{
					static_cast<Audio::FMixerDevice*>(AudioDevice)->GetRenderScheduler().DumpSteps();
				}
			}
		)
	);
#endif
}
