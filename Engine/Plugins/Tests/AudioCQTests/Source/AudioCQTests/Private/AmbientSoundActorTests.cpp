// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/ActorTestSpawner.h"
#include "Components/AudioComponent.h"
#include "CQTest.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundWave.h"

#if WITH_EDITOR
#include "ActorFactories/ActorFactoryAmbientSound.h"
#include "SubmixRmsListener.h"
#include "UObject/StrongObjectPtr.h"
#endif // WITH_EDITOR

// Covers the creation and sound assignment steps of QMetry UE-TC-14786
TEST_CLASS_WITH_FLAGS(AmbientSoundActor, "Audio.Actors.AmbientSound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	FActorTestSpawner Spawner;

#if WITH_EDITOR
	static constexpr float SilenceThresholdRMS = 0.0001f;
	static constexpr float SignalThresholdRMS = 0.001f;
	static constexpr int32 SettleDelayMs = 500;

	TUniquePtr<AudioCQTests::FScopedSubmixRmsListener> MainSubmixListener;
	TWeakObjectPtr<UAudioComponent> PlayingAudioComponent;

	AFTER_EACH()
	{
		if (PlayingAudioComponent.IsValid())
		{
			PlayingAudioComponent->Stop();
		}
		PlayingAudioComponent.Reset();
		MainSubmixListener.Reset();
	}
#endif // WITH_EDITOR

	TEST_METHOD(SpawnedActorHasAudioComponent)
	{
		AAmbientSound& AmbientSound = Spawner.SpawnActor<AAmbientSound>();

		ASSERT_THAT(IsNotNull(AmbientSound.GetAudioComponent()));
	}

	TEST_METHOD(SoundCanBeAssignedToAudioComponent)
	{
		AAmbientSound& AmbientSound = Spawner.SpawnActor<AAmbientSound>();
		UAudioComponent* AudioComponent = AmbientSound.GetAudioComponent();
		ASSERT_THAT(IsNotNull(AudioComponent));

		USoundWave* SoundWave = NewObject<USoundWave>();
		AudioComponent->SetSound(SoundWave);

		ASSERT_THAT(AreEqual(static_cast<USoundBase*>(SoundWave), AudioComponent->Sound.Get()));
	}

#if WITH_EDITOR
	// Covers step 2 of QMetry UE-TC-14787 (dragging a sound asset into the level uses UActorFactoryAmbientSound)
	TEST_METHOD(ActorFactoryCreatesAmbientSoundWithAsset)
	{
		UActorFactoryAmbientSound* Factory = NewObject<UActorFactoryAmbientSound>();
		USoundWave* SoundWave = NewObject<USoundWave>();

		AActor* NewActor = Factory->CreateActor(SoundWave, Spawner.GetWorld().PersistentLevel, FTransform::Identity);
		ASSERT_THAT(IsNotNull(NewActor));

		AAmbientSound* AmbientSound = Cast<AAmbientSound>(NewActor);
		ASSERT_THAT(IsNotNull(AmbientSound));

		UAudioComponent* AudioComponent = AmbientSound->GetAudioComponent();
		ASSERT_THAT(IsNotNull(AudioComponent));
		ASSERT_THAT(AreEqual(static_cast<USoundBase*>(SoundWave), AudioComponent->Sound.Get()));
	}

	// Covers step 3 of QMetry UE-TC-14787: an Ambient Sound created from a dragged asset plays its sound and renders audible output
	TEST_METHOD(ActorFactoryAmbientSoundRendersAudibleOutput)
	{
		FAudioDeviceHandle AudioDevice = GEngine ? GEngine->GetMainAudioDevice() : FAudioDeviceHandle();
		ASSERT_THAT(IsTrue(AudioDevice.IsValid()));

		TStrongObjectPtr<USoundWave> SoundWave(LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing")));
		ASSERT_THAT(IsNotNull(SoundWave.Get()));

		MainSubmixListener = MakeUnique<AudioCQTests::FScopedSubmixRmsListener>(AudioDevice, AudioDevice->GetMainSubmixObject());

		TestCommandBuilder
			.WaitDelay(FTimespan::FromMilliseconds(SettleDelayMs))

			.Then([this]()
				{
					ASSERT_THAT(IsTrue(MainSubmixListener->Get().GetBuffersReceived() > 0));
					ASSERT_THAT(IsTrue(MainSubmixListener->Get().GetPeakRMS() < SilenceThresholdRMS));
				})

			.Then([this, SoundWave]()
				{
					MainSubmixListener->Get().Reset();

					UActorFactoryAmbientSound* Factory = NewObject<UActorFactoryAmbientSound>();
					AAmbientSound* AmbientSound = Cast<AAmbientSound>(Factory->CreateActor(SoundWave.Get(), Spawner.GetWorld().PersistentLevel, FTransform::Identity));
					ASSERT_THAT(IsNotNull(AmbientSound));

					UAudioComponent* AudioComponent = AmbientSound->GetAudioComponent();
					ASSERT_THAT(IsNotNull(AudioComponent));
					ASSERT_THAT(AreEqual(static_cast<USoundBase*>(SoundWave.Get()), AudioComponent->Sound.Get()));
					PlayingAudioComponent = AudioComponent;
				})

			.Until(TEXT("Wait for the Ambient Sound to auto-play"),
				[this]()
				{
					return PlayingAudioComponent->IsPlaying() && MainSubmixListener->Get().GetPeakRMS() > SignalThresholdRMS;
				})

			.Until(TEXT("Wait for the auto-played sound to finish"),
				[this]()
				{
					return !PlayingAudioComponent->IsPlaying() && MainSubmixListener->Get().GetLatestRMS() < SilenceThresholdRMS;
				})

			.Then([this]()
				{
					MainSubmixListener->Get().Reset();
					PlayingAudioComponent->Play();
				})

			.Until(TEXT("Wait for non-silent output from explicit Play"),
				[this]()
				{
					return PlayingAudioComponent->IsPlaying() && MainSubmixListener->Get().GetPeakRMS() > SignalThresholdRMS;
				})

			.Then([this]()
				{
					PlayingAudioComponent->Stop();
				})

			.WaitDelay(FTimespan::FromMilliseconds(SettleDelayMs))

			.Then([this]()
				{
					MainSubmixListener->Get().Reset();
				})

			.WaitDelay(FTimespan::FromMilliseconds(SettleDelayMs))

			.Then([this]()
				{
					ASSERT_THAT(IsTrue(MainSubmixListener->Get().GetPeakRMS() < SilenceThresholdRMS));
				});
	}
#endif // WITH_EDITOR

	TEST_METHOD(ActorCanBeRemovedFromLevel)
	{
		AAmbientSound& AmbientSound = Spawner.SpawnActor<AAmbientSound>();
		TWeakObjectPtr<AAmbientSound> WeakAmbientSound(&AmbientSound);

		AmbientSound.Destroy();

		ASSERT_THAT(IsTrue(!WeakAmbientSound.IsValid() || WeakAmbientSound->IsActorBeingDestroyed()));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
