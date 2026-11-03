// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AudioDeviceManager.h"
#include "AudioMixerBlueprintLibrary.h"
#include "AudioMixerDevice.h"
#include "AudioMixerSubmix.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/AudioMixerSubmixEffectEQ.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(
	FAudioMixerBlueprintLibrarySpec,
	TEXT("Audio.Mixer.AudioMixerBlueprintLibrary"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	const UObject* WorldContext = nullptr;
	Audio::FMixerDevice* MixerDevice = nullptr;
	TStrongObjectPtr<USoundSubmix> Submix;
	TStrongObjectPtr<USubmixEffectSubmixEQPreset> Preset;
	TStrongObjectPtr<USubmixEffectSubmixEQPreset> OtherPreset;
	FTSTicker::FDelegateHandle WaitHandle;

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

	// The function logs the error for C++ callers and raises it for script, which logs it again.
	void ExpectRaise(const FString& Expected, TFunction<void()>&& Call)
	{
		AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
		const FString Raised = CaptureErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *Expected), Raised.Contains(Expected));
	}

	void ExpectNoRaise(const FString& What, TFunction<void()>&& Call)
	{
		TestEqual(What, CaptureErrors(MoveTemp(Call)), FString());
	}

	bool IsSubmixRunning() const
	{
		return MixerDevice && MixerDevice->GetSubmixInstance(Submix.Get()).IsValid();
	}

	int32 GetNumEffects() const
	{
		const Audio::FMixerSubmixPtr Instance = MixerDevice ? MixerDevice->GetSubmixInstance(Submix.Get()).Pin() : nullptr;
		return Instance.IsValid() ? Instance->GetNumEffects() : INDEX_NONE;
	}

	// Registration and effect edits run on the audio threads, so wait for their result rather than a number of frames.
	void WhenTrue(TFunction<bool()>&& Condition, TFunction<void(bool)>&& Then)
	{
		const double Deadline = FPlatformTime::Seconds() + 5.0;
		WaitHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Deadline, Condition = MoveTemp(Condition), Then = MoveTemp(Then)](float)
			{
				const bool bMet = Condition();
				if (!bMet && FPlatformTime::Seconds() < Deadline)
				{
					return true;
				}
				Then(bMet);
				return false;
			}));
	}

END_DEFINE_SPEC(FAudioMixerBlueprintLibrarySpec)

void FAudioMixerBlueprintLibrarySpec::Define()
{
	BeforeEach([this]()
	{
		WorldContext = FindWorldContext();
		TestNotNull(TEXT("World context"), WorldContext);
		MixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(WorldContext);
		Submix.Reset(NewObject<USoundSubmix>());
		Preset.Reset(NewObject<USubmixEffectSubmixEQPreset>());
		OtherPreset.Reset(NewObject<USubmixEffectSubmixEQPreset>());
	});

	AfterEach([this]()
	{
		FTSTicker::RemoveTicker(WaitHandle);
		if (MixerDevice)
		{
			MixerDevice->UnregisterSoundSubmix(Submix.Get(), false /* bReparentChildren */);
		}
		Submix.Reset();
		Preset.Reset();
		OtherPreset.Reset();
	});

	Describe(TEXT("Arguments"), [this]()
	{
		It(TEXT("raise for a None submix"), [this]()
		{
			ExpectRaise(TEXT("AddSubmixEffect: SoundSubmix must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::AddSubmixEffect(WorldContext, nullptr, Preset.Get());
			});
			ExpectRaise(TEXT("RemoveSubmixEffect: SoundSubmix must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffect(WorldContext, nullptr, Preset.Get());
			});
			ExpectRaise(TEXT("RemoveSubmixEffectAtIndex: SoundSubmix must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffectAtIndex(WorldContext, nullptr, 0);
			});
			ExpectRaise(TEXT("ReplaceSubmixEffect: SoundSubmix must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::ReplaceSubmixEffect(WorldContext, nullptr, 0, Preset.Get());
			});
			ExpectRaise(TEXT("ClearSubmixEffects: SoundSubmix must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffects(WorldContext, nullptr);
			});
			ExpectRaise(TEXT("SetSubmixEffectChainOverride: SoundSubmix must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(WorldContext, nullptr, { Preset.Get() }, 0.0f);
			});
			ExpectRaise(TEXT("ClearSubmixEffectChainOverride: SoundSubmix must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffectChainOverride(WorldContext, nullptr, 0.0f);
			});
		});

		It(TEXT("raise for a None preset"), [this]()
		{
			ExpectRaise(TEXT("AddSubmixEffect: SubmixEffectPreset must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::AddSubmixEffect(WorldContext, Submix.Get(), nullptr);
			});
			ExpectRaise(TEXT("RemoveSubmixEffect: SubmixEffectPreset must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffect(WorldContext, Submix.Get(), nullptr);
			});
			ExpectRaise(TEXT("ReplaceSubmixEffect: SubmixEffectPreset must not be None"), [this]()
			{
				UAudioMixerBlueprintLibrary::ReplaceSubmixEffect(WorldContext, Submix.Get(), 0, nullptr);
			});
		});

		It(TEXT("raise for a None preset through the deprecated RemoveSubmixEffectPreset too"), [this]()
		{
			ExpectRaise(TEXT("RemoveSubmixEffect: SubmixEffectPreset must not be None"), [this]()
			{
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				UAudioMixerBlueprintLibrary::RemoveSubmixEffectPreset(WorldContext, Submix.Get(), nullptr);
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
			});
		});

		It(TEXT("raise for a negative chain index"), [this]()
		{
			ExpectRaise(TEXT("RemoveSubmixEffectAtIndex: SubmixChainIndex -1 must not be negative"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffectAtIndex(WorldContext, Submix.Get(), -1);
			});
			ExpectRaise(TEXT("ReplaceSubmixEffect: SubmixChainIndex -1 must not be negative"), [this]()
			{
				UAudioMixerBlueprintLibrary::ReplaceSubmixEffect(WorldContext, Submix.Get(), -1, Preset.Get());
			});
		});

		It(TEXT("raise for an override with no presets"), [this]()
		{
			// Expected messages are matched by text, so both calls share one expectation.
			const FString Expected = TEXT("SetSubmixEffectChainOverride: SubmixEffectPresetChain must contain at least one preset");
			AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 4);
			TestTrue(TEXT("Only None presets raise"), CaptureErrors([this]()
			{
				UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(WorldContext, Submix.Get(), { nullptr, nullptr }, 0.0f);
			}).Contains(Expected));
			TestTrue(TEXT("No presets raise"), CaptureErrors([this]()
			{
				UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(WorldContext, Submix.Get(), {}, 0.0f);
			}).Contains(Expected));
		});

		It(TEXT("raise when applying to a submix that isn't running, but not when clearing or removing"), [this]()
		{
			if (!MixerDevice)
			{
				AddInfo(TEXT("No audio device, so nothing is running to check against."));
				return;
			}
			const FString Running = TEXT("isn't running on this audio device");
			ExpectRaise(TEXT("AddSubmixEffect: '") + Submix->GetPathName() + TEXT("' ") + Running, [this]()
			{
				UAudioMixerBlueprintLibrary::AddSubmixEffect(WorldContext, Submix.Get(), Preset.Get());
			});
			ExpectRaise(TEXT("ReplaceSubmixEffect: '") + Submix->GetPathName() + TEXT("' ") + Running, [this]()
			{
				UAudioMixerBlueprintLibrary::ReplaceSubmixEffect(WorldContext, Submix.Get(), 0, Preset.Get());
			});
			ExpectRaise(TEXT("SetSubmixEffectChainOverride: '") + Submix->GetPathName() + TEXT("' ") + Running, [this]()
			{
				UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(WorldContext, Submix.Get(), { Preset.Get() }, 0.0f);
			});

			ExpectNoRaise(TEXT("RemoveSubmixEffect raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffect(WorldContext, Submix.Get(), Preset.Get());
			});
			ExpectNoRaise(TEXT("RemoveSubmixEffectAtIndex raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffectAtIndex(WorldContext, Submix.Get(), 0);
			});
			ExpectNoRaise(TEXT("ClearSubmixEffects raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffects(WorldContext, Submix.Get());
			});
			ExpectNoRaise(TEXT("ClearSubmixEffectChainOverride raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffectChainOverride(WorldContext, Submix.Get(), 0.0f);
			});
		});

		It(TEXT("stay silent when no audio device can be resolved"), [this]()
		{
			// A null world context is the one way to get no device here, and the engine warns about it.
			AddExpectedMessagePlain(TEXT("A null object was passed as a world context object"), ELogVerbosity::Warning,
				EAutomationExpectedMessageFlags::Contains, 2);
			ExpectNoRaise(TEXT("AddSubmixEffect raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::AddSubmixEffect(nullptr, Submix.Get(), Preset.Get());
			});
			ExpectNoRaise(TEXT("ClearSubmixEffects raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffects(nullptr, Submix.Get());
			});
		});
	});

	Describe(TEXT("Running submix"), [this]()
	{
		LatentBeforeEach([this](const FDoneDelegate& Done)
		{
			if (!MixerDevice)
			{
				Done.Execute();
				return;
			}
			MixerDevice->RegisterSoundSubmix(Submix.Get(), true /* bInit */);
			WhenTrue([this]() { return IsSubmixRunning(); }, [this, Done](bool bRunning)
			{
				TestTrue(TEXT("Submix registered"), bRunning);
				Done.Execute();
			});
		});

		It(TEXT("raises nothing for valid calls"), [this]()
		{
			if (!MixerDevice)
			{
				AddInfo(TEXT("No audio device; skipping."));
				return;
			}
			ExpectNoRaise(TEXT("AddSubmixEffect raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::AddSubmixEffect(WorldContext, Submix.Get(), Preset.Get());
			});
			ExpectNoRaise(TEXT("ReplaceSubmixEffect raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::ReplaceSubmixEffect(WorldContext, Submix.Get(), 0, OtherPreset.Get());
			});
			// Beyond the chain is a no-op on the audio render thread, which owns the chain.
			ExpectNoRaise(TEXT("RemoveSubmixEffectAtIndex raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffectAtIndex(WorldContext, Submix.Get(), 5);
			});
			ExpectNoRaise(TEXT("RemoveSubmixEffect raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::RemoveSubmixEffect(WorldContext, Submix.Get(), Preset.Get());
			});
			ExpectNoRaise(TEXT("SetSubmixEffectChainOverride raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(WorldContext, Submix.Get(), { nullptr, Preset.Get() }, 0.0f);
			});
			ExpectNoRaise(TEXT("ClearSubmixEffectChainOverride raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffectChainOverride(WorldContext, Submix.Get(), 0.0f);
			});
			ExpectNoRaise(TEXT("ClearSubmixEffects raised"), [this]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffects(WorldContext, Submix.Get());
			});
		});

		LatentIt(TEXT("removes a replaced effect by its new preset"), [this](const FDoneDelegate& Done)
		{
			if (!MixerDevice)
			{
				AddInfo(TEXT("No audio device; skipping."));
				Done.Execute();
				return;
			}
			UAudioMixerBlueprintLibrary::AddSubmixEffect(WorldContext, Submix.Get(), Preset.Get());
			WhenTrue([this]() { return GetNumEffects() == 1; }, [this, Done](bool bAdded)
			{
				if (!TestTrue(TEXT("Effect added"), bAdded))
				{
					Done.Execute();
					return;
				}
				UAudioMixerBlueprintLibrary::ReplaceSubmixEffect(WorldContext, Submix.Get(), 0, OtherPreset.Get());
				UAudioMixerBlueprintLibrary::RemoveSubmixEffect(WorldContext, Submix.Get(), OtherPreset.Get());
				WhenTrue([this]() { return GetNumEffects() == 0; }, [this, Done](bool bRemoved)
				{
					TestTrue(TEXT("Replaced effect removed"), bRemoved);
					Done.Execute();
				});
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
