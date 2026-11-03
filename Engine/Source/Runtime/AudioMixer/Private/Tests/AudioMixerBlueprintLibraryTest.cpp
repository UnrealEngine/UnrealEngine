// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AudioMixerBlueprintLibrary.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/AudioMixerSubmixEffectEQ.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(
	FAudioMixerBlueprintLibrarySpec,
	TEXT("Audio.Mixer.AudioMixerBlueprintLibrary"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A world whose audio device the library resolves, so the calls reach the device as a script's would.
	static const UObject* FindWorldContext()
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.World())
			{
				return Context.World();
			}
		}
		return nullptr;
	}

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
	static FString CaptureErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void ExpectMissingPresetRaise(TFunction<void()>&& Call)
	{
		AddExpectedMessagePlain(TEXT("RemoveSubmixEffect was passed invalid submix effect preset"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessagePlain(TEXT("SubmixEffectPreset must not be None"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FString Raised = CaptureErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("'%s' names the function and argument"), *Raised),
			Raised.Contains(TEXT("RemoveSubmixEffect: SubmixEffectPreset must not be None")));
	}

END_DEFINE_SPEC(FAudioMixerBlueprintLibrarySpec)

void FAudioMixerBlueprintLibrarySpec::Define()
{
	Describe(TEXT("RemoveSubmixEffect"), [this]()
	{
		It(TEXT("raises instead of crashing when the preset is None"), [this]()
		{
			const UObject* WorldContext = FindWorldContext();
			TStrongObjectPtr<USoundSubmix> Submix(NewObject<USoundSubmix>());
			ExpectMissingPresetRaise([WorldContext, &Submix]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffect(WorldContext, Submix.Get(), nullptr);
			});
		});

		It(TEXT("raises through the deprecated RemoveSubmixEffectPreset too"), [this]()
		{
			const UObject* WorldContext = FindWorldContext();
			TStrongObjectPtr<USoundSubmix> Submix(NewObject<USoundSubmix>());
			ExpectMissingPresetRaise([WorldContext, &Submix]()
			{
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				UAudioMixerBlueprintLibrary::RemoveSubmixEffectPreset(WorldContext, Submix.Get(), nullptr);
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
			});
		});

		It(TEXT("raises nothing for a preset that isn't in the chain"), [this]()
		{
			const UObject* WorldContext = FindWorldContext();
			TestNotNull(TEXT("World context"), WorldContext);
			TStrongObjectPtr<USoundSubmix> Submix(NewObject<USoundSubmix>());
			TStrongObjectPtr<USubmixEffectSubmixEQPreset> Preset(NewObject<USubmixEffectSubmixEQPreset>());
			const FString Raised = CaptureErrors([WorldContext, &Submix, &Preset]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffect(WorldContext, Submix.Get(), Preset.Get());
			});
			TestEqual(TEXT("Raised error"), Raised, FString());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
