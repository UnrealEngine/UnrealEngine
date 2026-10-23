// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "AudioDevice.h"
#include "AudioRuntimeStateSubsystem.h"
#include "AudioThread.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Factories/SoundClassFactory.h"
#include "Factories/SoundMixFactory.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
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
			FAudioCommandFence Fence;
			Fence.BeginFence();
			Fence.Wait();
		}
		PushedMixes.Reset();
		TransientClasses.Reset();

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

			const FName Owner(TEXT("AudioRuntimeStateSubsystemSpec"));
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			AssetTools.GetFolderPermissionList()->AddDenyListItem(Owner, AssetFolder);
			ON_SCOPE_EXIT
			{
				AssetTools.GetFolderPermissionList()->UnregisterOwner(Owner);
			};

			TestNull(TEXT("Hidden mix is listed"), FindActiveMix(GetActiveSoundMixes(), SoundMix));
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

			const FName Owner(TEXT("AudioRuntimeStateSubsystemSpec"));
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			AssetTools.GetFolderPermissionList()->AddDenyListItem(Owner, AssetFolder);
			ON_SCOPE_EXIT
			{
				AssetTools.GetFolderPermissionList()->UnregisterOwner(Owner);
			};

			ExpectRaise([this, SoundClass]() { Subsystem->GetSoundClassCurrentProperties(World, SoundClass); }, TEXT("is not accessible"));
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
}

#endif // WITH_DEV_AUTOMATION_TESTS
