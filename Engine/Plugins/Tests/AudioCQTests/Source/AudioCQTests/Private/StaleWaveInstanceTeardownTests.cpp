// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "ActiveSound.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "CQTest.h"
#include "CoreMinimal.h"

// ============================================================================
// Helpers
// ============================================================================

namespace StaleWaveInstanceTestHelpers
{
	// Records the teardown calls FAudioDevice makes on a source, and whether WaveInstance was still
	// set when each arrived. Every one of those calls reads WaveInstance in a real backend
	// (FMixerSource::Update dereferences WaveInstance->ActiveSound), so a source holding a freed
	// WaveInstance must be released before any of them run.
	class FRecordingSoundSource final : public FSoundSource
	{
	public:
		explicit FRecordingSoundSource(FAudioDevice* InAudioDevice)
			: FSoundSource(InAudioDevice)
		{
		}

		int32 NumStopNowCalls = 0;
		int32 NumUpdateCalls = 0;
		bool bWaveInstanceSetAtStopNow = false;

		void SetWaveInstance(FWaveInstance* InWaveInstance) { WaveInstance = InWaveInstance; }
		void SetInitialized(bool bInInitialized) { bInitialized = bInInitialized; }

		virtual void StopNow() override
		{
			++NumStopNowCalls;
			bWaveInstanceSetAtStopNow = WaveInstance != nullptr;
			FSoundSource::StopNow();
		}

		virtual void Update() override { ++NumUpdateCalls; }

		virtual bool Init(FWaveInstance* /*InWaveInstance*/) override { return true; }
		virtual void Play() override {}
		virtual bool IsFinished() override { return false; }

	protected:
		virtual void Pause() override {}
	};

	// Init() is deliberately not called: the teardown pass only walks Sources, FreeSources and
	// WaveInstanceSourceMap, all of which the test populates directly.
	class FTestAudioDevice final : public FAudioDevice
	{
	public:
		virtual FSoundSource* CreateSoundSource() override { return new FRecordingSoundSource(this); }

		void AddSource(FSoundSource* InSource) { Sources.Add(InSource); }
		bool IsFree(const FSoundSource* InSource) const { return FreeSources.Contains(InSource); }

		void RunStopSources()
		{
			TArray<FWaveInstance*> NoActiveWaveInstances;
			StopSources(NoActiveWaveInstances, 0);
		}
	};
}

// ============================================================================
// A source whose owning sound was torn down keeps a WaveInstance pointer into freed memory. The
// teardown pass detects that by pointer-keyed lookup in WaveInstanceSourceMap rather than by null
// check, and releases the voice without dereferencing the stale pointer.
// ============================================================================

TEST_CLASS(StaleWaveInstanceTeardown_Tests, "Audio.AudioDevice.StaleWaveInstanceTeardown")
{
	using FRecordingSoundSource = StaleWaveInstanceTestHelpers::FRecordingSoundSource;
	using FTestAudioDevice = StaleWaveInstanceTestHelpers::FTestAudioDevice;

	TUniquePtr<FTestAudioDevice> Device;
	TUniquePtr<FActiveSound> ActiveSound;
	TUniquePtr<FWaveInstance> UnmappedWaveInstance;
	TUniquePtr<FRecordingSoundSource> Source;

	BEFORE_EACH()
	{
		Device = MakeUnique<FTestAudioDevice>();
		ActiveSound = MakeUnique<FActiveSound>();

		// Never registered in WaveInstanceSourceMap, which is the state a wave instance is left in
		// once its owner has been torn down.
		UnmappedWaveInstance = MakeUnique<FWaveInstance>(UPTRINT(0), *ActiveSound);

		Source = MakeUnique<FRecordingSoundSource>(Device.Get());
		Device->AddSource(Source.Get());
	}

	AFTER_EACH()
	{
		Source.Reset();
		UnmappedWaveInstance.Reset();
		ActiveSound.Reset();
		Device.Reset();
	}

	TEST_METHOD(StaleSource_IsReleasedWithoutDereferencingWaveInstance)
	{
		Source->SetWaveInstance(UnmappedWaveInstance.Get());
		Source->SetInitialized(true);

		Device->RunStopSources();

		ASSERT_THAT(AreEqual(1, Source->NumStopNowCalls));
		// Nulled before the voice is torn down, so nothing downstream can read the freed instance.
		ASSERT_THAT(IsFalse(Source->bWaveInstanceSetAtStopNow));
		// Update() is the frame that faults on a freed WaveInstance; the stale source must skip it.
		ASSERT_THAT(AreEqual(0, Source->NumUpdateCalls));
	}

	TEST_METHOD(StaleSource_IsUnmappedAndReturnedToTheFreeList)
	{
		Source->SetWaveInstance(UnmappedWaveInstance.Get());
		Source->SetInitialized(true);

		Device->RunStopSources();

		ASSERT_THAT(IsNull(Source->GetWaveInstance()));
		ASSERT_THAT(IsFalse(Device->GetWaveInstanceSourceMap().Contains(UnmappedWaveInstance.Get())));
		ASSERT_THAT(IsTrue(Device->IsFree(Source.Get())));
	}

	// Initialization is what publishes a source into WaveInstanceSourceMap, so a source that has not
	// finished initializing is legitimately absent from it and its WaveInstance is still valid.
	TEST_METHOD(UninitializedSource_IsNotTreatedAsStale)
	{
		Source->SetWaveInstance(UnmappedWaveInstance.Get());
		Source->SetInitialized(false);

		Device->RunStopSources();

		ASSERT_THAT(AreEqual(0, Source->NumStopNowCalls));
		ASSERT_THAT(AreEqual(1, Source->NumUpdateCalls));
		ASSERT_THAT(AreEqual((const FWaveInstance*)UnmappedWaveInstance.Get(), Source->GetWaveInstance()));
		ASSERT_THAT(IsFalse(Device->IsFree(Source.Get())));
	}

	TEST_METHOD(SourceWithNoWaveInstance_IsLeftAlone)
	{
		Source->SetWaveInstance(nullptr);
		Source->SetInitialized(true);

		Device->RunStopSources();

		ASSERT_THAT(AreEqual(0, Source->NumStopNowCalls));
		ASSERT_THAT(AreEqual(0, Source->NumUpdateCalls));
		ASSERT_THAT(IsFalse(Device->IsFree(Source.Get())));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
