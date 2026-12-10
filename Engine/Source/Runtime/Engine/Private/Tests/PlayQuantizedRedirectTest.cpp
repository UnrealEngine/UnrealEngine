// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "UObject/CoreRedirects.h"

// UAudioComponent::PlayQuantized (member) was relocated to UAudioMixerBlueprintLibrary::PlayQuantized (static).
// Backward compat for existing Blueprint graphs relies on two Engine/Config/BaseCoreRedirects.ini entries:
//   FunctionRedirects: Engine.AudioComponent.PlayQuantized -> AudioMixer.AudioMixerBlueprintLibrary.PlayQuantized
//   PropertyRedirects: AudioMixerBlueprintLibrary.PlayQuantized.self -> Component  (old implicit target pin)
// This locks both down so a future edit to those entries fails loudly instead of silently orphaning BP pins.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayQuantizedRedirectTest,
	"System.Engine.Audio.Quartz.PlayQuantizedRedirect",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayQuantizedRedirectTest::RunTest(const FString& Parameters)
{
	// Function: member call redirects to the static library function in the AudioMixer module.
	const FCoreRedirectObjectName OldFunction(TEXT("PlayQuantized"), TEXT("AudioComponent"), TEXT("/Script/Engine"));
	const FCoreRedirectObjectName NewFunction = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Function, OldFunction);

	TestEqual(TEXT("PlayQuantized function redirects to AudioMixerBlueprintLibrary"),
		NewFunction.OuterName.ToString(), TEXT("AudioMixerBlueprintLibrary"));
	TestEqual(TEXT("PlayQuantized function redirects into the AudioMixer module"),
		NewFunction.PackageName.ToString(), TEXT("/Script/AudioMixer"));
	TestEqual(TEXT("PlayQuantized function name preserved"),
		NewFunction.ObjectName.ToString(), TEXT("PlayQuantized"));

	// Pin: old implicit self/target pin maps onto the new explicit Component parameter.
	const FCoreRedirectObjectName OldSelfPin(TEXT("AudioMixerBlueprintLibrary.PlayQuantized.self"));
	const FCoreRedirectObjectName NewSelfPin = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Property, OldSelfPin);

	TestEqual(TEXT("PlayQuantized self pin redirects to the Component parameter"),
		NewSelfPin.ObjectName.ToString(), TEXT("Component"));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
