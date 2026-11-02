// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "AudioDevice.h"
#include "AudioMixerBlueprintLibrary.h"
#include "AudioRuntimeStateSubsystem.h"
#include "AudioThread.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Factories/SoundClassFactory.h"
#include "Factories/SoundMixFactory.h"
#include "Factories/SoundSubmixEffectFactory.h"
#include "Factories/SoundSubmixFactory.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/AudioMixerSubmixEffectReverb.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(
	FAudioRuntimeStateSubsystemSpec,
	TEXT("Audio.Editor.AudioRuntimeStateSubsystem"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	static constexpr const TCHAR* AssetFolder = TEXT("/Game/AudioRuntimeStateSubsystemSpec");

	UAudioRuntimeStateSubsystem* Subsystem = nullptr;
	UWorld* World = nullptr;
	FAudioDevice* AudioDevice = nullptr;
	TArray<TStrongObjectPtr<USoundMix>> PushedMixes;
	TArray<TStrongObjectPtr<USoundClass>> TransientClasses;
	TArray<TStrongObjectPtr<USoundSubmix>> RegisteredSubmixes;
	// Effect instances only hold weak pointers to their presets, and GC can run while a latent test waits.
	TArray<TStrongObjectPtr<USoundEffectSubmixPreset>> TransientPresets;
	TArray<TWeakObjectPtr<UObject>> CreatedAssets;

	// Registers the class with the audio device, as any edit does.
	USoundClass* NewRegisteredSoundClass(float Volume)
	{
		USoundClass* SoundClass = NewObject<USoundClass>();
		TransientClasses.Emplace(SoundClass);
		SoundClass->Properties.Volume = Volume;
		FPropertyChangedEvent ChangedEvent(FindFProperty<FProperty>(USoundClass::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundClass, Properties)));
		static_cast<UObject*>(SoundClass)->PostEditChangeProperty(ChangedEvent);
		return SoundClass;
	}

	USoundMix* NewDuckingMix(USoundClass* SoundClass, float VolumeAdjuster)
	{
		USoundMix* SoundMix = NewObject<USoundMix>();
		SoundMix->FadeInTime = 0.0f;
		FSoundClassAdjuster& Adjuster = SoundMix->SoundClassEffects.AddDefaulted_GetRef();
		Adjuster.SoundClassObject = SoundClass;
		Adjuster.VolumeAdjuster = VolumeAdjuster;
		return SoundMix;
	}

	template<typename TAsset, typename TFactory>
	TAsset* NewAsset(const TCHAR* Prefix)
	{
		const FString Name = FString::Printf(TEXT("%s_Spec_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Short));
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		TAsset* Asset = Cast<TAsset>(AssetTools.CreateAsset(Name, AssetFolder, TAsset::StaticClass(), NewObject<TFactory>()));
		CreatedAssets.Add(Asset);
		return Asset;
	}

	// No fade out, so clearing the mix removes it straight away.
	void PushMix(USoundMix* SoundMix)
	{
		SoundMix->FadeOutTime = 0.0f;
		PushedMixes.AddUnique(TStrongObjectPtr<USoundMix>(SoundMix));
		UGameplayStatics::PushSoundMixModifier(World, SoundMix);
	}

	// Stands in for the editor tick, which is what applies mixes to class properties.
	void UpdateAudioDevice()
	{
		AudioDevice->Update(true /* bGameTicking */);
	}

	const FAudioActiveSoundMix* FindActiveMix(const TArray<FAudioActiveSoundMix>& ActiveSoundMixes, const USoundMix* SoundMix)
	{
		return ActiveSoundMixes.FindByPredicate([SoundMix](const FAudioActiveSoundMix& ActiveSoundMix)
		{
			return ActiveSoundMix.SoundMix == SoundMix;
		});
	}

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
	FString CaptureErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	TArray<FAudioActiveSoundMix> GetActiveSoundMixes()
	{
		TArray<FAudioActiveSoundMix> ActiveSoundMixes;
		const FString Raised = CaptureErrors([this, &ActiveSoundMixes]()
		{
			ActiveSoundMixes = Subsystem->GetActiveSoundMixes(World);
		});
		TestEqual(TEXT("Raised error"), Raised, FString());
		return ActiveSoundMixes;
	}

	float GetCurrentVolume(USoundClass* SoundClass)
	{
		float Volume = 0.0f;
		const FString Raised = CaptureErrors([this, SoundClass, &Volume]()
		{
			Volume = Subsystem->GetSoundClassCurrentProperties(World, SoundClass).Volume;
		});
		TestEqual(TEXT("Raised error"), Raised, FString());
		return Volume;
	}

	void ExpectRaise(TFunction<void()>&& Call, const FString& Expected)
	{
		AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FString Raised = CaptureErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *Expected), Raised.Contains(Expected));
	}

	USoundEffectSubmixPreset* NewSubmixPreset()
	{
		USoundEffectSubmixPreset* Preset = NewObject<USubmixEffectReverbPreset>();
		TransientPresets.Emplace(Preset);
		return Preset;
	}

	USoundSubmix* RegisterSubmix(USoundSubmix* Submix)
	{
		RegisteredSubmixes.Emplace(Submix);
		AudioDevice->RegisterSoundSubmix(Submix, true /* bInit */);
		return Submix;
	}

	USoundSubmix* NewRegisteredSubmix(const TArray<USoundEffectSubmixPreset*>& EffectChain)
	{
		USoundSubmix* Submix = NewObject<USoundSubmix>();
		Submix->SubmixEffectChain = EffectChain;
		return RegisterSubmix(Submix);
	}

	FAudioSubmixEffectChain GetSubmixEffectChain(USoundSubmix* Submix)
	{
		FAudioSubmixEffectChain SubmixEffectChain;
		const FString Raised = CaptureErrors([this, Submix, &SubmixEffectChain]()
		{
			SubmixEffectChain = Subsystem->GetSubmixEffectChain(World, Submix);
		});
		TestEqual(TEXT("Raised error"), Raised, FString());
		return SubmixEffectChain;
	}

	bool IsEffectChain(USoundSubmix* Submix, const TArray<TObjectPtr<USoundEffectSubmixPreset>>& Expected, bool bExpectOverride)
	{
		const FAudioSubmixEffectChain SubmixEffectChain = GetSubmixEffectChain(Submix);
		return SubmixEffectChain.EffectChain == Expected && SubmixEffectChain.bIsOverrideActive == bExpectOverride;
	}

	// Override changes are queued for the audio render thread, so poll until it has run them. Then, if given, runs instead of
	// Done once Condition holds; a timeout always finishes the test, so nothing is left ticking after it ends.
	void WaitUntil(const FString& What, TFunction<bool()>&& Condition, const FDoneDelegate& Done, TFunction<void()>&& Then = nullptr)
	{
		const double Deadline = FPlatformTime::Seconds() + 5.0;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, What, Condition = MoveTemp(Condition), Deadline, Done, Then = MoveTemp(Then)](float)
		{
			if (Condition())
			{
				if (Then)
				{
					Then();
				}
				else
				{
					Done.Execute();
				}
				return false;
			}
			if (FPlatformTime::Seconds() > Deadline)
			{
				AddError(FString::Printf(TEXT("Timed out waiting until %s"), *What));
				Done.Execute();
				return false;
			}
			return true;
		}));
	}

	void DenyAssetFolder(TFunction<void()>&& WhileDenied)
	{
		const FName Owner("AudioRuntimeStateSubsystemSpec");
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		AssetTools.GetFolderPermissionList()->AddDenyListItem(Owner, AssetFolder);
		ON_SCOPE_EXIT
		{
			AssetTools.GetFolderPermissionList()->UnregisterOwner(Owner);
		};
		WhileDenied();
	}

END_DEFINE_SPEC(FAudioRuntimeStateSubsystemSpec)

void FAudioRuntimeStateSubsystemSpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAudioRuntimeStateSubsystem>() : nullptr;
		World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		AudioDevice = World ? World->GetAudioDeviceRaw() : nullptr;
		TestNotNull(TEXT("Subsystem"), Subsystem);
		TestNotNull(TEXT("Audio device"), AudioDevice);
	});

	AfterEach([this]()
	{
		// The device holds on to applied mixes, so clear them before anything is deleted.
		if (AudioDevice)
		{
			for (const TStrongObjectPtr<USoundMix>& SoundMix : PushedMixes)
			{
				AudioDevice->ClearSoundMixModifier(SoundMix.Get());
			}
			for (const TStrongObjectPtr<USoundSubmix>& Submix : RegisteredSubmixes)
			{
				AudioDevice->UnregisterSoundSubmix(Submix.Get(), false /* bReparentChildren */);
			}
			FAudioCommandFence Fence;
			Fence.BeginFence();
			Fence.Wait();
		}
		PushedMixes.Reset();
		TransientClasses.Reset();
		RegisteredSubmixes.Reset();
		TransientPresets.Reset();

		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<UObject>& Asset : CreatedAssets)
		{
			if (Asset.IsValid())
			{
				ToDelete.Add(Asset.Get());
			}
		}
		ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		CreatedAssets.Reset();
	});

	Describe(TEXT("GetActiveSoundMixes"), [this]()
	{
		// Both functions read audio-thread state from the game thread, which is only safe while the editor has no audio thread.
		// The raise for a running audio thread isn't tested: starting one inside the editor would affect every other test.
		It(TEXT("runs where audio has no thread of its own"), [this]()
		{
			TestFalse(TEXT("Audio thread running"), IsAudioThreadRunning());
		});

		It(TEXT("counts each push of a mix"), [this]()
		{
			USoundMix* SoundMix = NewDuckingMix(NewRegisteredSoundClass(1.0f), 0.5f);
			PushMix(SoundMix);
			PushMix(SoundMix);

			const TArray<FAudioActiveSoundMix> ActiveSoundMixes = GetActiveSoundMixes();
			const FAudioActiveSoundMix* ActiveSoundMix = FindActiveMix(ActiveSoundMixes, SoundMix);
			if (!TestNotNull(TEXT("Pushed mix is listed"), ActiveSoundMix))
			{
				return;
			}
			TestEqual(TEXT("Push count"), ActiveSoundMix->PushCount, 2);
			TestEqual(TEXT("Passive push count"), ActiveSoundMix->PassivePushCount, 0);
			TestFalse(TEXT("Is base mix"), ActiveSoundMix->bIsBaseSoundMix);
		});

		It(TEXT("reports the mix fully faded in once the device updates"), [this]()
		{
			USoundMix* SoundMix = NewDuckingMix(NewRegisteredSoundClass(1.0f), 0.5f);
			PushMix(SoundMix);
			UpdateAudioDevice();

			const TArray<FAudioActiveSoundMix> ActiveSoundMixes = GetActiveSoundMixes();
			const FAudioActiveSoundMix* ActiveSoundMix = FindActiveMix(ActiveSoundMixes, SoundMix);
			if (TestNotNull(TEXT("Pushed mix is listed"), ActiveSoundMix))
			{
				TestEqual(TEXT("Fade amount"), ActiveSoundMix->FadeAmount, 1.0f);
			}
		});

		It(TEXT("drops a mix once it is cleared"), [this]()
		{
			USoundMix* SoundMix = NewDuckingMix(NewRegisteredSoundClass(1.0f), 0.5f);
			PushMix(SoundMix);
			AudioDevice->ClearSoundMixModifier(SoundMix);

			TestNull(TEXT("Cleared mix is listed"), FindActiveMix(GetActiveSoundMixes(), SoundMix));
		});

		It(TEXT("leaves out mixes the user cannot see"), [this]()
		{
			USoundMix* SoundMix = NewAsset<USoundMix, USoundMixFactory>(TEXT("Mix"));
			PushMix(SoundMix);

			DenyAssetFolder([this, SoundMix]()
			{
				TestNull(TEXT("Hidden mix is listed"), FindActiveMix(GetActiveSoundMixes(), SoundMix));
			});
		});

		It(TEXT("rejects a null world context"), [this]()
		{
			ExpectRaise([this]() { Subsystem->GetActiveSoundMixes(nullptr); }, TEXT("GetActiveSoundMixes: WorldContextObject must not be None"));
		});

		It(TEXT("rejects an object that is not in a world"), [this]()
		{
			USoundMix* SoundMix = NewObject<USoundMix>();
			ExpectRaise([this, SoundMix]() { Subsystem->GetActiveSoundMixes(SoundMix); }, TEXT("is not in a world"));
		});

		It(TEXT("rejects a world that does not play audio"), [this]()
		{
			const bool bAllowedAudioPlayback = World->bAllowAudioPlayback;
			World->bAllowAudioPlayback = false;
			ON_SCOPE_EXIT
			{
				World->bAllowAudioPlayback = bAllowedAudioPlayback;
			};

			ExpectRaise([this]() { Subsystem->GetActiveSoundMixes(World); }, FString::Printf(TEXT("world '%s' does not play audio"), *World->GetName()));
		});
	});

	Describe(TEXT("GetSoundClassCurrentProperties"), [this]()
	{
		It(TEXT("applies a pushed mix's adjuster once the device updates"), [this]()
		{
			USoundClass* SoundClass = NewRegisteredSoundClass(0.8f);
			PushMix(NewDuckingMix(SoundClass, 0.5f));
			UpdateAudioDevice();

			TestEqual(TEXT("Volume"), GetCurrentVolume(SoundClass), 0.4f, UE_KINDA_SMALL_NUMBER);
		});

		It(TEXT("returns the authored volume with no mix applied"), [this]()
		{
			USoundClass* SoundClass = NewRegisteredSoundClass(0.8f);
			UpdateAudioDevice();

			TestEqual(TEXT("Volume"), GetCurrentVolume(SoundClass), 0.8f, UE_KINDA_SMALL_NUMBER);
		});

		It(TEXT("rejects a null sound class"), [this]()
		{
			ExpectRaise([this]() { Subsystem->GetSoundClassCurrentProperties(World, nullptr); }, TEXT("GetSoundClassCurrentProperties: SoundClass must not be None"));
		});

		It(TEXT("rejects a sound class the audio device has not registered"), [this]()
		{
			USoundClass* SoundClass = NewObject<USoundClass>();
			ExpectRaise([this, SoundClass]() { Subsystem->GetSoundClassCurrentProperties(World, SoundClass); }, TEXT("the audio device doesn't know"));
		});

		It(TEXT("rejects a sound class the user cannot see"), [this]()
		{
			USoundClass* SoundClass = NewAsset<USoundClass, USoundClassFactory>(TEXT("SC"));

			DenyAssetFolder([this, SoundClass]()
			{
				ExpectRaise([this, SoundClass]() { Subsystem->GetSoundClassCurrentProperties(World, SoundClass); }, TEXT("is not accessible"));
			});
		});

		It(TEXT("rejects a world that does not play audio"), [this]()
		{
			USoundClass* SoundClass = NewRegisteredSoundClass(1.0f);
			const bool bAllowedAudioPlayback = World->bAllowAudioPlayback;
			World->bAllowAudioPlayback = false;
			ON_SCOPE_EXIT
			{
				World->bAllowAudioPlayback = bAllowedAudioPlayback;
			};

			ExpectRaise([this, SoundClass]() { Subsystem->GetSoundClassCurrentProperties(World, SoundClass); }, TEXT("does not play audio"));
		});
	});

	Describe(TEXT("GetSubmixEffectChain"), [this]()
	{
		It(TEXT("reports the submix's own chain with no override"), [this]()
		{
			USoundEffectSubmixPreset* Preset = NewSubmixPreset();
			USoundSubmix* Submix = NewRegisteredSubmix({ Preset });

			const FAudioSubmixEffectChain SubmixEffectChain = GetSubmixEffectChain(Submix);
			TestTrue(TEXT("Own chain"), SubmixEffectChain.EffectChain == TArray<TObjectPtr<USoundEffectSubmixPreset>>({ Preset }));
			TestFalse(TEXT("Override active"), SubmixEffectChain.bIsOverrideActive);
		});

		It(TEXT("reports an empty chain for a submix without effects"), [this]()
		{
			const FAudioSubmixEffectChain SubmixEffectChain = GetSubmixEffectChain(NewRegisteredSubmix({}));
			TestEqual(TEXT("Chain length"), SubmixEffectChain.EffectChain.Num(), 0);
			TestFalse(TEXT("Override active"), SubmixEffectChain.bIsOverrideActive);
		});

		LatentIt(TEXT("reports an override once audio has applied it"), FTimespan::FromSeconds(10.0), [this](const FDoneDelegate& Done)
		{
			USoundSubmix* Submix = NewRegisteredSubmix({ NewSubmixPreset() });
			USoundEffectSubmixPreset* OverridePreset = NewSubmixPreset();
			UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(World, Submix, { OverridePreset }, 0.0f);

			WaitUntil(TEXT("the override is reported"), [this, Submix, OverridePreset]()
			{
				return IsEffectChain(Submix, { OverridePreset }, true /* bExpectOverride */);
			}, Done);
		});

		// Two waits in a row, so the timeout covers both.
		LatentIt(TEXT("reports the submix's own chain again once the override is cleared"), FTimespan::FromSeconds(15.0), [this](const FDoneDelegate& Done)
		{
			USoundEffectSubmixPreset* OwnPreset = NewSubmixPreset();
			USoundSubmix* Submix = NewRegisteredSubmix({ OwnPreset });
			USoundEffectSubmixPreset* OverridePreset = NewSubmixPreset();
			UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(World, Submix, { OverridePreset }, 0.0f);

			// The submix reports its own chain before the override applies too, so wait for the override first.
			WaitUntil(TEXT("the override is reported"), [this, Submix, OverridePreset]()
			{
				return IsEffectChain(Submix, { OverridePreset }, true /* bExpectOverride */);
			}, Done, [this, Submix, OwnPreset, Done]()
			{
				UAudioMixerBlueprintLibrary::ClearSubmixEffectChainOverride(World, Submix, 0.0f);
				WaitUntil(TEXT("the submix's own chain is reported"), [this, Submix, OwnPreset]()
				{
					return IsEffectChain(Submix, { OwnPreset }, false /* bExpectOverride */);
				}, Done);
			});
		});

		// Adding an effect to a submix with no chain starts a chain that is neither the submix's own nor an override.
		LatentIt(TEXT("doesn't count an effect added at runtime as an override"), FTimespan::FromSeconds(10.0), [this](const FDoneDelegate& Done)
		{
			USoundSubmix* Submix = NewRegisteredSubmix({});
			USoundEffectSubmixPreset* AddedPreset = NewSubmixPreset();
			UAudioMixerBlueprintLibrary::AddSubmixEffect(World, Submix, AddedPreset);

			WaitUntil(TEXT("the added effect is reported"), [this, Submix, AddedPreset]()
			{
				return IsEffectChain(Submix, { AddedPreset }, false /* bExpectOverride */);
			}, Done);
		});

		It(TEXT("leaves out presets the user cannot see"), [this]()
		{
			USoundSubmixEffectFactory* Factory = NewObject<USoundSubmixEffectFactory>();
			Factory->SoundEffectSubmixPresetClass = USubmixEffectReverbPreset::StaticClass();
			const FString Name = FString::Printf(TEXT("SubmixPreset_Spec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			USoundEffectSubmixPreset* HiddenPreset = Cast<USoundEffectSubmixPreset>(AssetTools.CreateAsset(Name, AssetFolder, USubmixEffectReverbPreset::StaticClass(), Factory));
			CreatedAssets.Add(HiddenPreset);
			if (!TestNotNull(TEXT("Preset asset"), HiddenPreset))
			{
				return;
			}

			USoundEffectSubmixPreset* VisiblePreset = NewSubmixPreset();
			USoundSubmix* Submix = NewRegisteredSubmix({ HiddenPreset, VisiblePreset });

			DenyAssetFolder([this, Submix, VisiblePreset]()
			{
				const FAudioSubmixEffectChain SubmixEffectChain = GetSubmixEffectChain(Submix);
				TestTrue(TEXT("Only the visible preset"), SubmixEffectChain.EffectChain == TArray<TObjectPtr<USoundEffectSubmixPreset>>({ VisiblePreset }));
			});
		});

		It(TEXT("rejects a null submix"), [this]()
		{
			ExpectRaise([this]() { Subsystem->GetSubmixEffectChain(World, nullptr); }, TEXT("GetSubmixEffectChain: Submix must not be None"));
		});

		It(TEXT("rejects a submix the audio device has not registered"), [this]()
		{
			USoundSubmix* Submix = NewObject<USoundSubmix>();
			ExpectRaise([this, Submix]() { Subsystem->GetSubmixEffectChain(World, Submix); }, TEXT("the audio device doesn't know"));
		});

		It(TEXT("rejects a submix the user cannot see"), [this]()
		{
			USoundSubmix* Submix = RegisterSubmix(NewAsset<USoundSubmix, USoundSubmixFactory>(TEXT("Submix")));

			DenyAssetFolder([this, Submix]()
			{
				ExpectRaise([this, Submix]() { Subsystem->GetSubmixEffectChain(World, Submix); }, TEXT("is not accessible"));
			});
		});

		It(TEXT("rejects a null world context"), [this]()
		{
			USoundSubmix* Submix = NewRegisteredSubmix({});
			ExpectRaise([this, Submix]() { Subsystem->GetSubmixEffectChain(nullptr, Submix); }, TEXT("GetSubmixEffectChain: WorldContextObject must not be None"));
		});

		It(TEXT("rejects a world that does not play audio"), [this]()
		{
			USoundSubmix* Submix = NewRegisteredSubmix({});
			const bool bAllowedAudioPlayback = World->bAllowAudioPlayback;
			World->bAllowAudioPlayback = false;
			ON_SCOPE_EXIT
			{
				World->bAllowAudioPlayback = bAllowedAudioPlayback;
			};

			ExpectRaise([this, Submix]() { Subsystem->GetSubmixEffectChain(World, Submix); }, TEXT("does not play audio"));
		});
	});

	// Global overrides outlive the test on the editor's audio device, so each test puts back what it changes.
	Describe(TEXT("GetGlobalPitchModulation"), [this]()
	{
		It(TEXT("reports a pitch set without a fade straight away"), [this]()
		{
			const float PreviousPitch = AudioDevice->GetGlobalPitchScale().GetTargetValue();
			ON_SCOPE_EXIT
			{
				UGameplayStatics::SetGlobalPitchModulation(World, PreviousPitch, 0.0f);
			};
			UGameplayStatics::SetGlobalPitchModulation(World, 0.5f, 0.0f);

			FAudioFadingScale PitchModulation;
			const FString Raised = CaptureErrors([this, &PitchModulation]() { PitchModulation = Subsystem->GetGlobalPitchModulation(World); });
			TestEqual(TEXT("Raised error"), Raised, FString());
			TestEqual(TEXT("Value"), PitchModulation.Value, 0.5f);
			TestEqual(TEXT("Target value"), PitchModulation.TargetValue, 0.5f);
		});

		It(TEXT("reports where a fade ends before the device updates"), [this]()
		{
			const float PreviousPitch = AudioDevice->GetGlobalPitchScale().GetTargetValue();
			ON_SCOPE_EXIT
			{
				UGameplayStatics::SetGlobalPitchModulation(World, PreviousPitch, 0.0f);
			};
			UGameplayStatics::SetGlobalPitchModulation(World, 1.0f, 0.0f);
			UGameplayStatics::SetGlobalPitchModulation(World, 0.5f, 10.0f);

			FAudioFadingScale PitchModulation;
			const FString Raised = CaptureErrors([this, &PitchModulation]() { PitchModulation = Subsystem->GetGlobalPitchModulation(World); });
			TestEqual(TEXT("Raised error"), Raised, FString());
			TestEqual(TEXT("Value"), PitchModulation.Value, 1.0f);
			TestEqual(TEXT("Target value"), PitchModulation.TargetValue, 0.5f);
		});

		It(TEXT("rejects a null world context"), [this]()
		{
			ExpectRaise([this]() { Subsystem->GetGlobalPitchModulation(nullptr); }, TEXT("GetGlobalPitchModulation: WorldContextObject must not be None"));
		});

		It(TEXT("rejects a world that does not play audio"), [this]()
		{
			const bool bAllowedAudioPlayback = World->bAllowAudioPlayback;
			World->bAllowAudioPlayback = false;
			ON_SCOPE_EXIT
			{
				World->bAllowAudioPlayback = bAllowedAudioPlayback;
			};

			ExpectRaise([this]() { Subsystem->GetGlobalPitchModulation(World); }, TEXT("does not play audio"));
		});
	});

	Describe(TEXT("GetSoundClassDistanceScale"), [this]()
	{
		It(TEXT("reports the authored distance scale until one is set"), [this]()
		{
			USoundClass* SoundClass = NewRegisteredSoundClass(1.0f);
			SoundClass->Properties.AttenuationDistanceScale = 2.0f;
			AudioDevice->RegisterSoundClass(SoundClass);

			FAudioFadingScale DistanceScale;
			const FString Raised = CaptureErrors([this, SoundClass, &DistanceScale]() { DistanceScale = Subsystem->GetSoundClassDistanceScale(World, SoundClass); });
			TestEqual(TEXT("Raised error"), Raised, FString());
			TestEqual(TEXT("Value"), DistanceScale.Value, 2.0f);
			TestEqual(TEXT("Target value"), DistanceScale.TargetValue, 2.0f);
		});

		It(TEXT("reports a scale set through GameplayStatics"), [this]()
		{
			USoundClass* SoundClass = NewRegisteredSoundClass(1.0f);
			UGameplayStatics::SetSoundClassDistanceScale(World, SoundClass, 3.0f, 0.0f);

			FAudioFadingScale DistanceScale;
			const FString Raised = CaptureErrors([this, SoundClass, &DistanceScale]() { DistanceScale = Subsystem->GetSoundClassDistanceScale(World, SoundClass); });
			TestEqual(TEXT("Raised error"), Raised, FString());
			TestEqual(TEXT("Value"), DistanceScale.Value, 3.0f);
			TestEqual(TEXT("Target value"), DistanceScale.TargetValue, 3.0f);
		});

		It(TEXT("reports where a fade ends before the device updates"), [this]()
		{
			USoundClass* SoundClass = NewRegisteredSoundClass(1.0f);
			UGameplayStatics::SetSoundClassDistanceScale(World, SoundClass, 3.0f, 10.0f);

			FAudioFadingScale DistanceScale;
			const FString Raised = CaptureErrors([this, SoundClass, &DistanceScale]() { DistanceScale = Subsystem->GetSoundClassDistanceScale(World, SoundClass); });
			TestEqual(TEXT("Raised error"), Raised, FString());
			TestEqual(TEXT("Value"), DistanceScale.Value, 1.0f);
			TestEqual(TEXT("Target value"), DistanceScale.TargetValue, 3.0f);
		});

		It(TEXT("rejects a null sound class"), [this]()
		{
			ExpectRaise([this]() { Subsystem->GetSoundClassDistanceScale(World, nullptr); }, TEXT("GetSoundClassDistanceScale: SoundClass must not be None"));
		});

		It(TEXT("rejects a sound class the audio device has not registered"), [this]()
		{
			USoundClass* SoundClass = NewObject<USoundClass>();
			ExpectRaise([this, SoundClass]() { Subsystem->GetSoundClassDistanceScale(World, SoundClass); }, TEXT("the audio device doesn't know"));
		});

		It(TEXT("rejects a sound class the user cannot see"), [this]()
		{
			USoundClass* SoundClass = NewAsset<USoundClass, USoundClassFactory>(TEXT("SC"));

			DenyAssetFolder([this, SoundClass]()
			{
				ExpectRaise([this, SoundClass]() { Subsystem->GetSoundClassDistanceScale(World, SoundClass); }, TEXT("is not accessible"));
			});
		});

		It(TEXT("rejects a null world context"), [this]()
		{
			USoundClass* SoundClass = NewRegisteredSoundClass(1.0f);
			ExpectRaise([this, SoundClass]() { Subsystem->GetSoundClassDistanceScale(nullptr, SoundClass); }, TEXT("GetSoundClassDistanceScale: WorldContextObject must not be None"));
		});
	});

	Describe(TEXT("GetGlobalListenerFocusParameters"), [this]()
	{
		It(TEXT("reports the scales GameplayStatics set, clamped to zero or more"), [this]()
		{
			const FGlobalFocusSettings PreviousFocusSettings = AudioDevice->GetGlobalFocusSettings();
			ON_SCOPE_EXIT
			{
				AudioDevice->SetGlobalFocusSettings(PreviousFocusSettings);
			};
			UGameplayStatics::SetGlobalListenerFocusParameters(World, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, -1.0f);

			FAudioListenerFocusScales FocusScales;
			const FString Raised = CaptureErrors([this, &FocusScales]() { FocusScales = Subsystem->GetGlobalListenerFocusParameters(World); });
			TestEqual(TEXT("Raised error"), Raised, FString());
			TestEqual(TEXT("Focus azimuth scale"), FocusScales.FocusAzimuthScale, 0.1f);
			TestEqual(TEXT("Non-focus azimuth scale"), FocusScales.NonFocusAzimuthScale, 0.2f);
			TestEqual(TEXT("Focus distance scale"), FocusScales.FocusDistanceScale, 0.3f);
			TestEqual(TEXT("Non-focus distance scale"), FocusScales.NonFocusDistanceScale, 0.4f);
			TestEqual(TEXT("Focus volume scale"), FocusScales.FocusVolumeScale, 0.5f);
			TestEqual(TEXT("Non-focus volume scale"), FocusScales.NonFocusVolumeScale, 0.6f);
			TestEqual(TEXT("Focus priority scale"), FocusScales.FocusPriorityScale, 0.7f);
			TestEqual(TEXT("Non-focus priority scale"), FocusScales.NonFocusPriorityScale, 0.0f);
		});

		It(TEXT("rejects a null world context"), [this]()
		{
			ExpectRaise([this]() { Subsystem->GetGlobalListenerFocusParameters(nullptr); }, TEXT("GetGlobalListenerFocusParameters: WorldContextObject must not be None"));
		});

		It(TEXT("rejects a world that does not play audio"), [this]()
		{
			const bool bAllowedAudioPlayback = World->bAllowAudioPlayback;
			World->bAllowAudioPlayback = false;
			ON_SCOPE_EXIT
			{
				World->bAllowAudioPlayback = bAllowedAudioPlayback;
			};

			ExpectRaise([this]() { Subsystem->GetGlobalListenerFocusParameters(World); }, TEXT("does not play audio"));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
