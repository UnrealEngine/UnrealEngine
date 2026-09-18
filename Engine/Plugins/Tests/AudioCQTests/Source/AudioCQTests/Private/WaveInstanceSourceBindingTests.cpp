// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "ActiveSound.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "CQTest.h"
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

// ============================================================================
// Helpers
// ============================================================================

namespace WaveInstanceSourceBindingTestHelpers
{
	// Lets each test pick how far through FAudioDevice::StartSources the source gets, so every
	// bind/unbind branch can be driven without a real backend. Deliberately never writes
	// WaveInstance itself: the device owns both halves of the binding now.
	class FScriptedSoundSource final : public FSoundSource
	{
	public:
		explicit FScriptedSoundSource(FAudioDevice* InAudioDevice)
			: FSoundSource(InAudioDevice)
		{
			bInitialized = false;
		}

		bool bPreparedToInit = false;
		bool bInitSucceeds = true;

		virtual bool IsPreparedToInit() override { return bPreparedToInit; }

		virtual bool Init(FWaveInstance* /*InWaveInstance*/) override
		{
			bInitialized = bInitSucceeds;
			return bInitSucceeds;
		}

		virtual void Update() override {}
		virtual void Play() override {}
		virtual bool IsFinished() override { return false; }

	protected:
		virtual void Pause() override {}
	};

	// Init() is deliberately not called: StartSources only walks FreeSources and
	// WaveInstanceSourceMap, both of which the test populates through the device.
	class FTestAudioDevice final : public FAudioDevice
	{
	public:
		virtual FSoundSource* CreateSoundSource() override { return new FScriptedSoundSource(this); }

		void AddFreeSource(FSoundSource* InSource)
		{
			Sources.AddUnique(InSource);
			FreeSources.AddUnique(InSource);
		}

		bool IsFree(const FSoundSource* InSource) const { return FreeSources.Contains(InSource); }

		void RunStartSources(FWaveInstance* InWaveInstance)
		{
			TArray<FWaveInstance*> WaveInstances({ InWaveInstance });
			StartSources(WaveInstances, 0, /*bGameTicking=*/true);
		}
	};
}

// ============================================================================
// A FWaveInstance and the FSoundSource rendering it are joined by two pointers: forward in
// FAudioDevice::WaveInstanceSourceMap and back in FSoundSource::WaveInstance. When those two
// disagree, a source can be left holding a WaveInstance that has since been freed, and the next
// FMixerSource::Update dereferences it (FWaveInstance::GetEffectiveModulationValue). These tests
// pin the two halves together across each path that starts, fails to start, or stops a source.
// ============================================================================

TEST_CLASS(WaveInstanceSourceBinding_Tests, "Audio.AudioDevice.WaveInstanceSourceBinding")
{
	using FScriptedSoundSource = WaveInstanceSourceBindingTestHelpers::FScriptedSoundSource;
	using FTestAudioDevice = WaveInstanceSourceBindingTestHelpers::FTestAudioDevice;

	// StartSources and GetSoundSource assert IsInAudioThread(), which only holds on the game thread
	// while the audio thread is suspended.
	TUniquePtr<FAudioThreadSuspendContext> AudioThreadSuspension;
	TUniquePtr<FTestAudioDevice> Device;
	TUniquePtr<FActiveSound> ActiveSound;
	TUniquePtr<FWaveInstance> WaveInstance;
	TUniquePtr<FScriptedSoundSource> Source;
	TStrongObjectPtr<USoundWave> SoundWave;
	int32 PreviousEnforceBinding = 1;

	static IConsoleVariable* GetEnforceBindingCVar()
	{
		return IConsoleManager::Get().FindConsoleVariable(TEXT("au.EnforceWaveInstanceSourceBinding"));
	}

	TUniquePtr<FWaveInstance> MakeWaveInstance(UPTRINT WaveInstanceHash) const
	{
		TUniquePtr<FWaveInstance> NewWaveInstance = MakeUnique<FWaveInstance>(WaveInstanceHash, *ActiveSound);
		NewWaveInstance->WaveData = SoundWave.Get();
		return NewWaveInstance;
	}

	BEFORE_EACH()
	{
		if (IConsoleVariable* CVar = GetEnforceBindingCVar())
		{
			PreviousEnforceBinding = CVar->GetInt();
			CVar->Set(1);
		}

		AudioThreadSuspension = MakeUnique<FAudioThreadSuspendContext>();

		Device = MakeUnique<FTestAudioDevice>();
		ActiveSound = MakeUnique<FActiveSound>();
		ActiveSound->SetAudioDevice(Device.Get());

		// StartSources skips any wave instance whose wave data is still precaching.
		SoundWave.Reset(NewObject<USoundWave>());
		SoundWave->SetPrecacheState(ESoundWavePrecacheState::Done);

		WaveInstance = MakeWaveInstance(UPTRINT(1));

		Source = MakeUnique<FScriptedSoundSource>(Device.Get());
		Device->AddFreeSource(Source.Get());
	}

	AFTER_EACH()
	{
		Source.Reset();
		WaveInstance.Reset();
		ActiveSound.Reset();
		Device.Reset();
		SoundWave.Reset();
		AudioThreadSuspension.Reset();

		if (IConsoleVariable* CVar = GetEnforceBindingCVar())
		{
			CVar->Set(PreviousEnforceBinding);
		}
	}

	// The binding is committed up front, for the whole preparation window, so a source awaiting an
	// async header load is already reachable from its wave instance and vice versa.
	TEST_METHOD(PendingInitialization_BindsBothHalves)
	{
		Source->bPreparedToInit = false;

		Device->RunStartSources(WaveInstance.Get());

		ASSERT_THAT(AreEqual((const FWaveInstance*)WaveInstance.Get(), Source->GetWaveInstance()));
		ASSERT_THAT(AreEqual((FSoundSource*)Source.Get(), Device->GetSoundSource(WaveInstance.Get())));
		ASSERT_THAT(IsFalse(Device->IsFree(Source.Get())));
	}

	TEST_METHOD(SuccessfulInitialization_KeepsBothHalvesBound)
	{
		Source->bPreparedToInit = false;
		Device->RunStartSources(WaveInstance.Get());

		// Second pass: the async load completed, so this is the one that initializes the source.
		Source->bPreparedToInit = true;
		Source->bInitSucceeds = true;
		Device->RunStartSources(WaveInstance.Get());

		ASSERT_THAT(IsTrue(Source->IsInitialized()));
		ASSERT_THAT(AreEqual((const FWaveInstance*)WaveInstance.Get(), Source->GetWaveInstance()));
		ASSERT_THAT(AreEqual((FSoundSource*)Source.Get(), Device->GetSoundSource(WaveInstance.Get())));
	}

	// The crash-shaped case: a source that fails to init is returned to the free list. If the
	// forward half of the binding survives that, the wave instance still resolves to a source that
	// has been handed back, and the next update pass renders through a stale pointer.
	TEST_METHOD(FailedInitialization_UnbindsBothHalves)
	{
		Source->bPreparedToInit = false;
		Device->RunStartSources(WaveInstance.Get());

		Source->bPreparedToInit = true;
		Source->bInitSucceeds = false;
		Device->RunStartSources(WaveInstance.Get());

		ASSERT_THAT(IsNull(Source->GetWaveInstance()));
		ASSERT_THAT(IsNull(Device->GetSoundSource(WaveInstance.Get())));
		ASSERT_THAT(IsTrue(Device->IsFree(Source.Get())));
	}

	TEST_METHOD(Stop_UnbindsBothHalves)
	{
		Source->bPreparedToInit = false;
		Device->RunStartSources(WaveInstance.Get());

		Source->Stop();

		ASSERT_THAT(IsNull(Source->GetWaveInstance()));
		ASSERT_THAT(IsNull(Device->GetSoundSource(WaveInstance.Get())));
		ASSERT_THAT(IsTrue(Device->IsFree(Source.Get())));
	}

	// A recycled source must not leave the wave instance it used to render pointing at it.
	TEST_METHOD(RecycledSource_IsBoundOnlyToItsNewWaveInstance)
	{
		Source->bPreparedToInit = false;
		Device->RunStartSources(WaveInstance.Get());
		Source->Stop();

		TUniquePtr<FWaveInstance> SecondWaveInstance = MakeWaveInstance(UPTRINT(2));
		Device->RunStartSources(SecondWaveInstance.Get());

		ASSERT_THAT(AreEqual((const FWaveInstance*)SecondWaveInstance.Get(), Source->GetWaveInstance()));
		ASSERT_THAT(AreEqual((FSoundSource*)Source.Get(), Device->GetSoundSource(SecondWaveInstance.Get())));
		ASSERT_THAT(IsNull(Device->GetSoundSource(WaveInstance.Get())));

		Source->Stop();
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
