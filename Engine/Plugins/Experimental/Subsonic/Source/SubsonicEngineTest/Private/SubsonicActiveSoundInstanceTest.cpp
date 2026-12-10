// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"

#include "ActiveSound.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioThread.h"
#include "Components/AudioComponent.h"
#include "Misc/ScopeExit.h"
#include "Sound/SoundWaveProcedural.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

/**
 * Coverage of a named Subsonic sound driven straight on the audio device: when it counts as playing, how the
 * completions of its playbacks bring that back in line, and that playing creates no UAudioComponent. The tests report
 * completions by hand, as the data store's tick does, so they do not depend on when the device processes a sound.
 */
namespace UE::Subsonic::Test
{
	namespace ActiveSoundInstanceTestPrivate
	{
		// The main device, which these tests play on, or INDEX_NONE when audio is disabled.
		::Audio::FDeviceId FindMainDeviceId()
		{
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			return DeviceManager && DeviceManager->GetMainAudioDeviceHandle().IsValid() ? DeviceManager->GetMainAudioDeviceID() : INDEX_NONE;
		}

		// A sound that plays until it is stopped and needs no asset.
		USoundWaveProcedural* MakeSound()
		{
			USoundWaveProcedural* Sound = NewObject<USoundWaveProcedural>(GetTransientPackage());
			Sound->NumChannels = 1;
			Sound->SetSampleRate(48000);
			Sound->Duration = INDEFINITELY_LOOPING_DURATION;
			Sound->bLooping = true;
			return Sound;
		}

		TSharedRef<FSubsonicActiveSoundInstance> MakeInstance(const ::Audio::FDeviceId DeviceId)
		{
			return MakeShared<FSubsonicActiveSoundInstance>(DeviceId, "Sound", /*World*/ nullptr, /*TransformSource*/ nullptr, /*Owner*/ nullptr);
		}

		// Stops whatever still plays under the instance's id. A test that reports completions by hand leaves the instance
		// believing nothing plays, so its destruction would not.
		void StopOnDevice(const ::Audio::FDeviceId DeviceId, const FSubsonicActiveSoundInstance& ActiveSound)
		{
			FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (FAudioDevice* AudioDevice = DeviceManager ? DeviceManager->GetAudioDeviceRaw(DeviceId) : nullptr)
			{
				AudioDevice->StopActiveSound(ActiveSound.GetAudioComponentID());
			}
		}

		int32 CountAudioComponents()
		{
			int32 NumAudioComponents = 0;
			for (TObjectIterator<UAudioComponent> It; It; ++It)
			{
				++NumAudioComponents;
			}
			return NumAudioComponents;
		}
	} // namespace ActiveSoundInstanceTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicActiveSoundInstanceTest, "Audio.Subsonic.Engine",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(PlayWithoutASoundDoesNothing)
		{
			using namespace ActiveSoundInstanceTestPrivate;

			const TSharedRef<FSubsonicActiveSoundInstance> ActiveSound = MakeInstance(FindMainDeviceId());
			ActiveSound->Play(0.0f);
			ASSERT_THAT(IsFalse(ActiveSound->IsPlaying()));

			// Nothing started, so a report for it settles at once.
			ASSERT_THAT(IsTrue(ActiveSound->SettlePlaybackCompleted()));
		}

		TEST_METHOD(CompletionBringsTheAuthoredStateBackInLine)
		{
			using namespace ActiveSoundInstanceTestPrivate;

			const ::Audio::FDeviceId DeviceId = FindMainDeviceId();
			if (DeviceId == INDEX_NONE)
			{
				TestRunner->AddWarning(TEXT("There is no audio device for the sound to play on; skipping."));
				return;
			}

			const TSharedRef<FSubsonicActiveSoundInstance> ActiveSound = MakeInstance(DeviceId);
			ON_SCOPE_EXIT { StopOnDevice(DeviceId, *ActiveSound); };
			ActiveSound->SetSound(MakeSound());
			ActiveSound->Play(0.0f);
			ASSERT_THAT(IsTrue(ActiveSound->IsPlaying()));

			// The device ending the sound is what brings it back to stopped.
			ASSERT_THAT(IsTrue(ActiveSound->SettlePlaybackCompleted()));
			ASSERT_THAT(IsFalse(ActiveSound->IsPlaying()));
		}

		TEST_METHOD(CompletionOfAnOlderPlaybackLeavesANewerPlayStanding)
		{
			using namespace ActiveSoundInstanceTestPrivate;

			const ::Audio::FDeviceId DeviceId = FindMainDeviceId();
			if (DeviceId == INDEX_NONE)
			{
				TestRunner->AddWarning(TEXT("There is no audio device for the sound to play on; skipping."));
				return;
			}

			const TSharedRef<FSubsonicActiveSoundInstance> ActiveSound = MakeInstance(DeviceId);
			ON_SCOPE_EXIT { StopOnDevice(DeviceId, *ActiveSound); };
			ActiveSound->SetSound(MakeSound());
			ActiveSound->Play(0.0f);
			ActiveSound->Play(0.0f);

			// The restart stopped the first playback, whose completion leaves the second playing.
			ASSERT_THAT(IsFalse(ActiveSound->SettlePlaybackCompleted()));
			ASSERT_THAT(IsTrue(ActiveSound->IsPlaying()));

			ASSERT_THAT(IsTrue(ActiveSound->SettlePlaybackCompleted()));
			ASSERT_THAT(IsFalse(ActiveSound->IsPlaying()));
		}

		TEST_METHOD(SetSoundRestartsAPlayingSoundFromTheTop)
		{
			using namespace ActiveSoundInstanceTestPrivate;

			const ::Audio::FDeviceId DeviceId = FindMainDeviceId();
			if (DeviceId == INDEX_NONE)
			{
				TestRunner->AddWarning(TEXT("There is no audio device for the sound to play on; skipping."));
				return;
			}

			const TSharedRef<FSubsonicActiveSoundInstance> ActiveSound = MakeInstance(DeviceId);
			ON_SCOPE_EXIT { StopOnDevice(DeviceId, *ActiveSound); };
			ActiveSound->SetSound(MakeSound());
			ActiveSound->Play(0.0f);

			USoundWaveProcedural* NewSound = MakeSound();
			ActiveSound->SetSound(NewSound);
			ASSERT_THAT(IsTrue(ActiveSound->GetSound() == NewSound));
			ASSERT_THAT(IsTrue(ActiveSound->IsPlaying()));

			// The new sound is a second playback under the same id.
			ASSERT_THAT(IsFalse(ActiveSound->SettlePlaybackCompleted()));
			ASSERT_THAT(IsTrue(ActiveSound->SettlePlaybackCompleted()));
		}

		TEST_METHOD(StopEndsThePlayAtOnce)
		{
			using namespace ActiveSoundInstanceTestPrivate;

			const ::Audio::FDeviceId DeviceId = FindMainDeviceId();
			if (DeviceId == INDEX_NONE)
			{
				TestRunner->AddWarning(TEXT("There is no audio device for the sound to play on; skipping."));
				return;
			}

			const TSharedRef<FSubsonicActiveSoundInstance> ActiveSound = MakeInstance(DeviceId);
			ON_SCOPE_EXIT { StopOnDevice(DeviceId, *ActiveSound); };
			ActiveSound->SetSound(MakeSound());
			ActiveSound->Play(0.0f);
			ActiveSound->Stop();
			ASSERT_THAT(IsFalse(ActiveSound->IsPlaying()));

			// The stop's own completion still arrives, and finishes the sound.
			ASSERT_THAT(IsTrue(ActiveSound->SettlePlaybackCompleted()));
		}

		TEST_METHOD(AFinishedListenerIsHeardOncePerOwner)
		{
			using namespace ActiveSoundInstanceTestPrivate;

			const TSharedRef<FSubsonicActiveSoundInstance> ActiveSound = MakeInstance(FindMainDeviceId());

			int32 NumHeard = 0;
			auto Listen = [&NumHeard]()
			{
				return FSubsonicActiveSoundInstance::FOnActiveSoundFinished::FDelegate::CreateLambda([&NumHeard](FSubsonicActiveSoundInstance&, bool)
				{
					++NumHeard;
				});
			};

			// An owner binding again, as an action executed again on the same sound does, replaces its listener.
			const int32 FirstOwner = 0;
			const int32 SecondOwner = 0;
			ActiveSound->SetFinishedListener(&FirstOwner, Listen());
			ActiveSound->SetFinishedListener(&FirstOwner, Listen());
			ActiveSound->SetFinishedListener(&SecondOwner, Listen());

			ActiveSound->BroadcastFinished(false);
			ASSERT_THAT(AreEqual(2, NumHeard));
		}

		TEST_METHOD(PlayingCreatesNoAudioComponent)
		{
			using namespace ActiveSoundInstanceTestPrivate;

			const ::Audio::FDeviceId DeviceId = FindMainDeviceId();
			if (DeviceId == INDEX_NONE)
			{
				TestRunner->AddWarning(TEXT("There is no audio device for the sound to play on; skipping."));
				return;
			}

			// Runs the commands the device sends to the audio thread inline, so a sound it took is found under the id at once.
			FAudioThreadSuspendContext AudioThreadSuspend;

			const int32 NumAudioComponentsBefore = CountAudioComponents();

			const TSharedRef<FSubsonicActiveSoundInstance> ActiveSound = MakeInstance(DeviceId);
			ON_SCOPE_EXIT { StopOnDevice(DeviceId, *ActiveSound); };
			ActiveSound->SetSound(MakeSound());
			ActiveSound->Play(0.0f);

			// The device holds the sound under the instance's id, so it did play, and no UAudioComponent came of it.
			const TSharedRef<int32> NumSoundsUnderId = MakeShared<int32>(0);
			FAudioDeviceManager::Get()->GetAudioDeviceRaw(DeviceId)->SendCommandToActiveSounds(ActiveSound->GetAudioComponentID(), [NumSoundsUnderId](FActiveSound&)
			{
				++*NumSoundsUnderId;
			});
			ASSERT_THAT(AreEqual(1, *NumSoundsUnderId));
			ASSERT_THAT(AreEqual(NumAudioComponentsBefore, CountAudioComponents()));
		}
	};
} // namespace UE::Subsonic::Test
