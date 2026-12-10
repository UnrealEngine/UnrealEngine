// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ActiveSound.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundGeneratorHandle.h"
#include "MetasoundSource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace MetasoundGeneratorHandleTests
{
	struct FState
	{
		TStrongObjectPtr<UMetaSoundSource> Source;
		TStrongObjectPtr<UAudioComponent> Component;
		TStrongObjectPtr<UMetasoundGeneratorHandle> Handle;
		uint64 AudioComponentID = 0;
		int32 NumAttached = 0;
		int32 NumDetached = 0;
		double PhaseStartSeconds = 0.0;
		bool bStopped = false;

		// Stops the sound the handle follows.
		TFunction<void()> Stop;

		// A test stopped before its latent command stops the sound discards the command and this state with it, so the
		// sound is stopped here rather than left playing.
		~FState()
		{
			if (!bStopped && Stop)
			{
				Stop();
			}
		}
	};

	// A mono MetaSound Source with nothing connected to its output, which still gets a generator when it plays.
	UMetaSoundSource* CreateSilentSource(FAutomationTestBase& Test, FName Name)
	{
		FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
		FMetaSoundBuilderNodeInputHandle OnFinishedInput;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOutNodeInputs;
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		constexpr bool bIsOneShot = false;

		// Named apart from the source it builds: both are made in the transient package, and the built source must not
		// take the name the builder already holds.
		UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
			FName(*FString::Printf(TEXT("%s Builder"), *Name.ToString())),
			OnPlayOutput,
			OnFinishedInput,
			AudioOutNodeInputs,
			Result,
			EMetaSoundOutputAudioFormat::Mono,
			bIsOneShot);
		Test.TestTrue(TEXT("Created a MetaSound source builder"), Builder && Result == EMetaSoundBuilderResult::Succeeded);
		if (!Builder || Result != EMetaSoundBuilderResult::Succeeded)
		{
			return nullptr;
		}

		return Cast<UMetaSoundSource>(Builder->BuildNewMetaSound(Name).GetObject());
	}

	// A component on the given device, set up the way the engine's MetaSound tests set theirs up.
	UAudioComponent* CreateComponent(const FAudioDevice& AudioDevice, USoundBase* Sound)
	{
		UAudioComponent* Component = NewObject<UAudioComponent>(GetTransientPackage());
		Component->bAutoActivate = false;
		Component->bIsUISound = true;
		Component->AudioDeviceID = AudioDevice.DeviceID;
		Component->bAllowSpatialization = false;
		Component->SetSound(Sound);
		return Component;
	}

	// Counts the handle's attaches and detaches.
	void CountAttachments(const TSharedRef<FState>& State)
	{
		const TWeakPtr<FState> WeakState = State;
		State->Handle->OnGeneratorHandleAttached.AddLambda([WeakState]()
		{
			if (const TSharedPtr<FState> PinnedState = WeakState.Pin())
			{
				++PinnedState->NumAttached;
			}
		});
		State->Handle->OnGeneratorHandleDetached.AddLambda([WeakState]()
		{
			if (const TSharedPtr<FState> PinnedState = WeakState.Pin())
			{
				++PinnedState->NumDetached;
			}
		});
	}

	// Waits for the handle to attach to the playing sound's generator, stops the sound, then waits for it to detach.
	void CheckAttachThenDetach(FAutomationTestBase& Test, const TSharedRef<FState>& State)
	{
		State->PhaseStartSeconds = FPlatformTime::Seconds();
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, State]()
		{
			constexpr double TimeoutSeconds = 5.0;
			const bool bTimedOut = FPlatformTime::Seconds() - State->PhaseStartSeconds > TimeoutSeconds;

			if (!State->bStopped)
			{
				if (State->NumAttached == 0 && !bTimedOut)
				{
					return false;
				}

				Test.TestEqual(TEXT("The handle attached to the generator of the sound it follows"), State->NumAttached, 1);
				Test.TestEqual(TEXT("The handle is still attached when the sound is stopped"), State->NumDetached, 0);
				State->Stop();
				State->bStopped = true;
				State->PhaseStartSeconds = FPlatformTime::Seconds();
				return false;
			}

			if (State->NumDetached == 0 && !bTimedOut)
			{
				return false;
			}

			Test.TestEqual(TEXT("The handle detached once the sound stopped"), State->NumDetached, 1);
			return true;
		}));
	}
} // namespace MetasoundGeneratorHandleTests

// Creates a generator handle from an audio component id alone, with no UAudioComponent behind it, then starts a sound
// under that id straight on the device: the handle attaches to the sound's generator, and detaches once it stops.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundGeneratorHandleByAudioComponentIdTest, "Audio.Metasound.GeneratorHandle.ByAudioComponentId", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundGeneratorHandleByAudioComponentIdTest::RunTest(const FString& Parameters)
{
	using namespace MetasoundGeneratorHandleTests;

	FAudioDevice* AudioDevice = GEngine ? GEngine->GetMainAudioDeviceRaw() : nullptr;
	if (!AudioDevice)
	{
		AddWarning(TEXT("There is no main audio device to play on; skipping."));
		return true;
	}

	const TSharedRef<FState> State = MakeShared<FState>();
	State->Source.Reset(CreateSilentSource(*this, "GeneratorHandleByIdTest"));
	if (!TestNotNull(TEXT("Built a MetaSound Source"), State->Source.Get()))
	{
		return false;
	}

	TestNull(TEXT("No handle without a source"), UMetasoundGeneratorHandle::CreateMetaSoundGeneratorHandle(nullptr, FActiveSound::CreateComponentlessAudioComponentID()));
	TestNull(TEXT("No handle for id 0, which every sound with no id plays under"), UMetasoundGeneratorHandle::CreateMetaSoundGeneratorHandle(State->Source.Get(), 0));

	// The native factory refuses them too, in every build, and says why.
	AddExpectedMessagePlain(TEXT("which no one sound has"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 3);
	TestFalse(TEXT("No native handle for audio component id 0"), Metasound::FMetasoundGeneratorHandle::Create(State->Source.Get(), 0, Metasound::EGeneratorHandleID::AudioComponent).IsValid());
	TestFalse(TEXT("No native handle for audio component id INDEX_NONE"), Metasound::FMetasoundGeneratorHandle::Create(State->Source.Get(), INDEX_NONE, Metasound::EGeneratorHandleID::AudioComponent).IsValid());
	TestFalse(TEXT("No native handle for instance id INDEX_NONE"), Metasound::FMetasoundGeneratorHandle::Create(State->Source.Get(), INDEX_NONE, Metasound::EGeneratorHandleID::Instance).IsValid());

	State->AudioComponentID = FActiveSound::CreateComponentlessAudioComponentID();
	State->Handle.Reset(UMetasoundGeneratorHandle::CreateMetaSoundGeneratorHandle(State->Source.Get(), State->AudioComponentID));
	if (!TestNotNull(TEXT("Created a handle with no UAudioComponent"), State->Handle.Get()))
	{
		return false;
	}

	TestTrue(TEXT("The handle is valid"), State->Handle->IsValid());
	TestEqual(TEXT("The handle reports the id it was created with"), State->Handle->GetAudioComponentId(), State->AudioComponentID);
	CountAttachments(State);

	// Started after the handle exists, so the handle finds the generator through the source's creation event.
	const TSharedRef<FActiveSound> ActiveSound = MakeShared<FActiveSound>();
	ActiveSound->SetComponentlessAudioComponentID(State->AudioComponentID, TEXT("GeneratorHandleTest"));
	ActiveSound->SetSound(State->Source.Get());
	ActiveSound->bIsUISound = true;
	AudioDevice->AddNewActiveSound(ActiveSound, TArray<FAudioParameter>());

	State->Stop = [AudioDevice, AudioComponentID = State->AudioComponentID]()
	{
		AudioDevice->StopActiveSound(AudioComponentID);
	};
	CheckAttachThenDetach(*this, State);

	return true;
}

// The handle a UAudioComponent creates follows its sound's generator as it always has.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundGeneratorHandleByAudioComponentTest, "Audio.Metasound.GeneratorHandle.ByAudioComponent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundGeneratorHandleByAudioComponentTest::RunTest(const FString& Parameters)
{
	using namespace MetasoundGeneratorHandleTests;

	FAudioDevice* AudioDevice = GEngine ? GEngine->GetMainAudioDeviceRaw() : nullptr;
	if (!AudioDevice)
	{
		AddWarning(TEXT("There is no main audio device to play on; skipping."));
		return true;
	}

	const TSharedRef<FState> State = MakeShared<FState>();
	State->Source.Reset(CreateSilentSource(*this, "GeneratorHandleByComponentTest"));
	if (!TestNotNull(TEXT("Built a MetaSound Source"), State->Source.Get()))
	{
		return false;
	}

	State->Component.Reset(CreateComponent(*AudioDevice, State->Source.Get()));
	State->Handle.Reset(UMetasoundGeneratorHandle::CreateMetaSoundGeneratorHandle(State->Component.Get()));
	if (!TestNotNull(TEXT("Created a handle on the component"), State->Handle.Get()))
	{
		return false;
	}

	TestEqual(TEXT("The handle reports the component's id"), State->Handle->GetAudioComponentId(), State->Component->GetAudioComponentID());
	CountAttachments(State);

	State->Component->Play();
	State->Stop = [Component = State->Component.Get()]()
	{
		Component->Stop();
	};
	CheckAttachThenDetach(*this, State);

	return true;
}

// A handle created from a UAudioComponent keeps the source it subscribed to, so changing the component's sound later
// doesn't leave the handle's subscriptions behind on the original source once the handle goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundGeneratorHandleKeepsItsSourceTest, "Audio.Metasound.GeneratorHandle.KeepsItsSource", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundGeneratorHandleKeepsItsSourceTest::RunTest(const FString& Parameters)
{
	using namespace MetasoundGeneratorHandleTests;

	FAudioDevice* AudioDevice = GEngine ? GEngine->GetMainAudioDeviceRaw() : nullptr;
	if (!AudioDevice)
	{
		AddWarning(TEXT("There is no main audio device to set the component up on; skipping."));
		return true;
	}

	const TStrongObjectPtr<UMetaSoundSource> FirstSource(CreateSilentSource(*this, "GeneratorHandleFirstSource"));
	const TStrongObjectPtr<UMetaSoundSource> SecondSource(CreateSilentSource(*this, "GeneratorHandleSecondSource"));
	if (!TestNotNull(TEXT("Built the first MetaSound Source"), FirstSource.Get()) || !TestNotNull(TEXT("Built the second MetaSound Source"), SecondSource.Get()))
	{
		return false;
	}

	if (!TestFalse(TEXT("Nothing follows the first source's generators yet"), FirstSource->OnGeneratorInstanceInfoCreated.IsBound()))
	{
		return false;
	}

	const TStrongObjectPtr<UAudioComponent> Component(CreateComponent(*AudioDevice, FirstSource.Get()));
	TSharedPtr<Metasound::FMetasoundGeneratorHandle> Handle = Metasound::FMetasoundGeneratorHandle::Create(Component.Get());
	if (!TestTrue(TEXT("Created a handle on the component"), Handle.IsValid()))
	{
		return false;
	}

	TestTrue(TEXT("The handle follows the first source's generators"), FirstSource->OnGeneratorInstanceInfoCreated.IsBound());

	Component->SetSound(SecondSource.Get());
	Handle.Reset();

	TestFalse(TEXT("The handle stopped following the first source when it went"), FirstSource->OnGeneratorInstanceInfoCreated.IsBound());
	TestFalse(TEXT("The handle stopped following the first source's generator destruction when it went"), FirstSource->OnGeneratorInstanceInfoDestroyed.IsBound());

	return true;
}

// A handle follows only the source it subscribed to, so it is no longer valid once that source is gone, even while the
// UAudioComponent it was created from lives on. Holders such as UMetaSoundOutputSubsystem then let it go, with the output
// watchers it can no longer resolve.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundGeneratorHandleInvalidOnceItsSourceIsGoneTest, "Audio.Metasound.GeneratorHandle.InvalidOnceItsSourceIsGone", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundGeneratorHandleInvalidOnceItsSourceIsGoneTest::RunTest(const FString& Parameters)
{
	using namespace MetasoundGeneratorHandleTests;

	FAudioDevice* AudioDevice = GEngine ? GEngine->GetMainAudioDeviceRaw() : nullptr;
	if (!AudioDevice)
	{
		AddWarning(TEXT("There is no main audio device to set the component up on; skipping."));
		return true;
	}

	TStrongObjectPtr<UMetaSoundSource> Source(CreateSilentSource(*this, "GeneratorHandleGoneSource"));
	if (!TestNotNull(TEXT("Built a MetaSound Source"), Source.Get()))
	{
		return false;
	}

	const TStrongObjectPtr<UAudioComponent> Component(CreateComponent(*AudioDevice, Source.Get()));
	const TSharedPtr<Metasound::FMetasoundGeneratorHandle> Handle = Metasound::FMetasoundGeneratorHandle::Create(Component.Get());
	if (!TestTrue(TEXT("Created a handle on the component"), Handle.IsValid()))
	{
		return false;
	}

	Component->SetSound(nullptr);
	TestTrue(TEXT("The handle stays valid while the source it follows is alive"), Handle->IsValid());

	Source->MarkAsGarbage();
	Source.Reset();
	TestFalse(TEXT("The handle is no longer valid once the source it follows is gone"), Handle->IsValid());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
