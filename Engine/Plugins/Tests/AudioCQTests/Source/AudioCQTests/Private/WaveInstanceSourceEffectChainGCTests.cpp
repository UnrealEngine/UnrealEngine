// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ActiveSound.h"
#include "Audio.h"
#include "CQTest.h"
#include "CoreMinimal.h"
#include "Sound/SoundEffectSource.h"
#include "UObject/GCObject.h"
#include "UObject/StrongObjectPtr.h"

// ============================================================================
// Helpers
// ============================================================================

namespace WaveInstanceSourceEffectChainTestHelpers
{
	// Records every object a FWaveInstance reports, so the test can ask whether a given UObject is
	// reachable through the wave instance's reference collection pass.
	class FRecordingReferenceCollector final : public FReferenceCollector
	{
	public:
		bool WasCollected(const UObject* InObject) const { return Collected.Contains(InObject); }

		virtual bool IsIgnoringArchetypeRef() const override { return false; }
		virtual bool IsIgnoringTransient() const override { return false; }

	protected:
		virtual void HandleObjectReference(UObject*& Object, const UObject* /*ReferencingObject*/, const FProperty* /*ReferencingProperty*/) override
		{
			if (Object)
			{
				Collected.Add(Object);
			}
		}

	private:
		TSet<const UObject*> Collected;
	};

	// Roots a wave instance's references the way the audio device does: by forwarding to
	// FWaveInstance::AddReferencedObjects during reachability analysis.
	class FWaveInstanceReferencer final : public FGCObject
	{
	public:
		explicit FWaveInstanceReferencer(FWaveInstance& InWaveInstance)
			: WaveInstance(&InWaveInstance)
		{
		}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override { WaveInstance->AddReferencedObjects(Collector); }
		virtual FString GetReferencerName() const override { return TEXT("FWaveInstanceReferencer"); }

	private:
		FWaveInstance* WaveInstance;
	};

	// Roots an active sound the way the audio device does, which reaches wave instance references
	// only by forwarding to FWaveInstance::AddReferencedObjects. This is the in-game path.
	class FActiveSoundReferencer final : public FGCObject
	{
	public:
		explicit FActiveSoundReferencer(FActiveSound& InActiveSound)
			: ActiveSound(&InActiveSound)
		{
		}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override { ActiveSound->AddReferencedObjects(Collector); }
		virtual FString GetReferencerName() const override { return TEXT("FActiveSoundReferencer"); }

	private:
		FActiveSound* ActiveSound;
	};
}

// ============================================================================
// A FWaveInstance outlives the GC pass that can reclaim its source effect chain. Unless the chain
// is reported as a referenced object, a GC cycle mid-playback frees it and the next
// FMixerSource::Init dereferences the dangling pointer via GetSupportedChannelCount().
// ============================================================================

TEST_CLASS(WaveInstanceSourceEffectChainGC_Tests, "Audio.WaveInstance.SourceEffectChainGC")
{
	using FRecordingReferenceCollector = WaveInstanceSourceEffectChainTestHelpers::FRecordingReferenceCollector;
	using FWaveInstanceReferencer = WaveInstanceSourceEffectChainTestHelpers::FWaveInstanceReferencer;
	using FActiveSoundReferencer = WaveInstanceSourceEffectChainTestHelpers::FActiveSoundReferencer;

	static constexpr UPTRINT OwnedWaveInstanceHash = 1;

	TUniquePtr<FActiveSound> ActiveSound;
	TUniquePtr<FWaveInstance> WaveInstance;
	TUniquePtr<FWaveInstanceReferencer> Referencer;
	TUniquePtr<FActiveSoundReferencer> ActiveSoundReferencer;
	FWaveInstance* OwnedWaveInstance = nullptr;

	BEFORE_EACH()
	{
		ActiveSound = MakeUnique<FActiveSound>();
		WaveInstance = MakeUnique<FWaveInstance>(UPTRINT(0), *ActiveSound);
	}

	AFTER_EACH()
	{
		Referencer.Reset();
		ActiveSoundReferencer.Reset();

		if (WaveInstance)
		{
			WaveInstance->SourceEffectChain = nullptr;
		}

		if (OwnedWaveInstance)
		{
			OwnedWaveInstance->SourceEffectChain = nullptr;
			ActiveSound->RemoveWaveInstance(OwnedWaveInstanceHash);
			OwnedWaveInstance = nullptr;
		}

		WaveInstance.Reset();
		ActiveSound.Reset();

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	}

	TEST_METHOD(SourceEffectChain_IsReportedToTheReferenceCollector)
	{
		TStrongObjectPtr<USoundEffectSourcePresetChain> Chain(NewObject<USoundEffectSourcePresetChain>());
		WaveInstance->SourceEffectChain = Chain.Get();

		FRecordingReferenceCollector Collector;
		WaveInstance->AddReferencedObjects(Collector);

		ASSERT_THAT(IsTrue(Collector.WasCollected(Chain.Get())));
	}

	TEST_METHOD(SourceEffectChain_SurvivesGarbageCollection_WhileWaveInstanceIsReferenced)
	{
		USoundEffectSourcePresetChain* Chain = NewObject<USoundEffectSourcePresetChain>();
		TWeakObjectPtr<USoundEffectSourcePresetChain> WeakChain(Chain);

		WaveInstance->SourceEffectChain = Chain;
		Referencer = MakeUnique<FWaveInstanceReferencer>(*WaveInstance);

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

		ASSERT_THAT(IsTrue(WeakChain.IsValid()));
		ASSERT_THAT(IsNotNull(WaveInstance->SourceEffectChain.Get()));
		// The exact call that faulted on the freed chain in the reported crash.
		ASSERT_THAT(AreEqual(USoundEffectSourcePreset::DefaultSupportedChannels, WaveInstance->SourceEffectChain->GetSupportedChannelCount()));
	}

	// The in-game path: the audio device roots the active sound, which forwards to each of its wave
	// instances. Covers FActiveSound::AddReferencedObjects propagating the chain reference.
	TEST_METHOD(SourceEffectChain_SurvivesGarbageCollection_WhenForwardedByActiveSound)
	{
		USoundEffectSourcePresetChain* Chain = NewObject<USoundEffectSourcePresetChain>();
		TWeakObjectPtr<USoundEffectSourcePresetChain> WeakChain(Chain);

		OwnedWaveInstance = &ActiveSound->AddWaveInstance(OwnedWaveInstanceHash);
		OwnedWaveInstance->SourceEffectChain = Chain;
		ActiveSoundReferencer = MakeUnique<FActiveSoundReferencer>(*ActiveSound);

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

		ASSERT_THAT(IsTrue(WeakChain.IsValid()));
		ASSERT_THAT(IsNotNull(OwnedWaveInstance->SourceEffectChain.Get()));
		ASSERT_THAT(AreEqual(USoundEffectSourcePreset::DefaultSupportedChannels, OwnedWaveInstance->SourceEffectChain->GetSupportedChannelCount()));
	}

	// Control: proves the collection above is the wave instance's doing and not the chain surviving
	// GC on its own.
	TEST_METHOD(SourceEffectChain_IsCollected_WhenWaveInstanceIsNotReferenced)
	{
		USoundEffectSourcePresetChain* Chain = NewObject<USoundEffectSourcePresetChain>();
		TWeakObjectPtr<USoundEffectSourcePresetChain> WeakChain(Chain);

		WaveInstance->SourceEffectChain = Chain;

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

		ASSERT_THAT(IsFalse(WeakChain.IsValid()));

		// Dangling now; clear before AFTER_EACH touches it.
		WaveInstance->SourceEffectChain = nullptr;
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
