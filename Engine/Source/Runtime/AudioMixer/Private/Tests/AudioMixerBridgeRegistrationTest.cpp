// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Audio.h"
#include "Modules/ModuleManager.h"
#include "Sound/QuartzQuantizationUtilities.h"
#include "Sound/QuartzSubscription.h"

// Engine no longer link-depends on AudioMixer; the Engine-side audio code reaches AudioMixer only through
// function-pointer bridges that AudioMixer installs when its module loads (static-init registrars + StartupModule).
// If AudioMixer ever stops loading, those bridges stay null and Engine audio silently no-ops. This test asserts
// that loading the module wires every bridge, catching that whole class of regression.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMixerBridgeRegistrationTest,
	"System.Engine.Audio.AudioMixer.BridgeRegistration",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAudioMixerBridgeRegistrationTest::RunTest(const FString& Parameters)
{
	FModuleManager::Get().LoadModuleChecked(TEXT("AudioMixer"));

	TestNotNull(TEXT("FQuartzPlaybackBridge.Resolve registered"),
		(const void*)GetQuartzPlaybackBridge().Resolve);
	TestNotNull(TEXT("FQuartzTickableObjectManagerBridge.Resolve registered"),
		(const void*)GetQuartzTickableObjectManagerBridge().Resolve);
	TestNotNull(TEXT("FSoundFileCueBridge.CreateCueAndSampleChunks registered"),
		(const void*)GetSoundFileCueBridge().CreateCueAndSampleChunks);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
