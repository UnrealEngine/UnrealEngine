// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Runtime-correctness consequences of metaverse compliance for audio asset types.
//
// A metaverse compliant asset type must not force a dependent plugin to recook when it
// changes. Audio types satisfy that today only because nothing in the USoundCue chain
// declares a cook dependency on the waves it references. The cost of that is stale data:
// a value baked into the cue at cook time from a referenced wave is wrong the moment that
// wave is recooked independently, which is exactly what happens when the wave lives in
// another project.
//
// The invariant these tests hold the engine to:
//
//     For a compliant audio asset type, any value baked at cook time from a referenced
//     asset must either not be baked, or must refresh at runtime once that reference
//     resolves.
//
// USoundCue::Duration is the first instance. Siblings that bake graph-derived state the
// same way, and are candidates for this file as they are classified: USoundBase::MaxDistance
// (documented in SoundBase.h as "not reliable at runtime"), bHasDelayNode, and
// bHasConcatenatorNode.
//
// QUERYING: USoundCue::GetDuration() recalculates from the live graph whenever GIsEditor is set, so an
// editor-context test calling it directly measures that recalculation rather than the cached value these
// tests are about. They query through GetRuntimeDuration(), which clears GIsEditor for the call.
//
// SCOPE: this file does NOT test metaverse compliance itself. Of the three-part compliance
// definition, the "editor loads cooked or uncooked" rules are integration-level, and the
// "no recook of dependents" rule is structurally guaranteed by the absence of any cook
// dependency rather than by behaviour that can be asserted here. What is tested is the
// runtime correctness that compliance makes necessary.

// Editor only: the fixture bakes its baseline through CacheAggregateValues, which writes Duration
// just under GIsEditor, so every test fails in a cooked build. Lift once validated cooked.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeDialoguePlayer.h"
#include "Sound/SoundNodeMixer.h"
#include "Sound/SoundNodeRandom.h"
#include "Sound/SoundNodeWavePlayer.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

namespace SoundCueMetaverseComplianceTestsPrivate
{
	// The cue mixes a long and a short wave, so its duration is the longer of the two.
	constexpr float LongWaveDuration = 3.0f;
	constexpr float ShortWaveDuration = 2.0f;

	// What the long wave becomes after a trim transformation is applied and it is recooked
	// on its own. The cue's cooked Duration still says LongWaveDuration at this point, and
	// the correct answer becomes ShortWaveDuration.
	constexpr float TrimmedLongWaveDuration = 1.0f;

	// Second-round trim for the re-arm test, below TrimmedLongWaveDuration so the cue's length moves again.
	constexpr float RetrimmedShortWaveDuration = 0.5f;

	constexpr float Tolerance = UE_KINDA_SMALL_NUMBER;

	const TCHAR* RefreshCVarName = TEXT("au.SoundCue.RefreshWaveDependentAggregatesAtRuntime");
}

TEST_CLASS_WITH_TAGS(SoundCueMetaverseComplianceTests, "Audio.MetaverseCompliance.SoundCue", "[MustPass]")
{
	TStrongObjectPtr<USoundCue> Cue;
	TStrongObjectPtr<USoundNodeMixer> Mixer;
	TStrongObjectPtr<USoundWave> LongWave;
	TStrongObjectPtr<USoundWave> ShortWave;
	TStrongObjectPtr<USoundNodeWavePlayer> LongWavePlayer;
	TStrongObjectPtr<USoundNodeWavePlayer> ShortWavePlayer;

	IConsoleVariable* RefreshCVar = nullptr;
	bool bRefreshCVarOriginalValue = true;

	USoundWave* MakeWave(float InDuration)
	{
		USoundWave* Wave = NewObject<USoundWave>();
		Wave->Duration = InDuration;
		return Wave;
	}

	USoundNodeWavePlayer* AttachWavePlayer(USoundWave* InWave)
	{
		USoundNodeWavePlayer* Player = NewObject<USoundNodeWavePlayer>();
		Player->SetSoundWave(InWave);
		Mixer->ChildNodes.Add(Player);
		return Player;
	}

	// Stands in for the cook: USoundCue bakes Duration from the live graph, which is the
	// value a cooked cue carries at load time.
	void BakeCookedAggregates()
	{
		Cue->CacheAggregateValues();
	}

	// Stands in for the wave arriving from its own, independently cooked project with a new
	// length. Only the wave changes; the cue is untouched, as it would be in the real flow.
	void RecookLongWaveTo(float InNewDuration)
	{
		LongWave->Duration = InNewDuration;
	}

	// What USoundNodeWavePlayer does once its SoundWave resolves.
	void SignalWaveResolved()
	{
		Cue->RecacheAggregatesFromResolvedWaves();
	}

	// The refresh is a runtime-only path. USoundCue::GetDuration() recalculates from the live
	// graph unconditionally when GIsEditor is set, so in an editor test the cached value under
	// test is never consulted and the CVar has no effect. Query as the runtime would.
	float GetRuntimeDuration() const
	{
#if WITH_EDITORONLY_DATA || USING_CODE_ANALYSIS
		// GIsEditor is a real variable in these configurations and is set in an editor test run, so
		// clear it for the call. Elsewhere CoreGlobals.h defines it as a literal false, which cannot
		// bind to TGuardValue's non-const reference, and the runtime path already runs unguarded.
		TGuardValue<bool> NotEditor(GIsEditor, false);
#endif
		return Cue->GetDuration();
	}

	// Random branch culling only runs outside the editor, so drive PostLoad the way the runtime loader
	// would. Guarded for the same reason as GetRuntimeDuration above.
	void PostLoadAsRuntime(USoundNode* InNode)
	{
#if WITH_EDITORONLY_DATA || USING_CODE_ANALYSIS
		TGuardValue<bool> NotEditor(GIsEditor, false);
#endif
		InNode->PostLoad();
	}

	// Set at the variable's current priority rather than ECVF_SetByCode. Once anyone has typed this
	// CVar into the console it is owned at ECVF_SetByConsole, which outranks SetByCode, and a plain
	// Set() is then silently ignored: the test would ask for the refresh to be off, not get it, and
	// fail against a value it never actually configured.
	void SetRefreshEnabled(bool bEnabled)
	{
		if (RefreshCVar)
		{
			RefreshCVar->SetWithCurrentPriority(bEnabled ? TEXT("1") : TEXT("0"));
		}
	}

	BEFORE_EACH()
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		RefreshCVar = IConsoleManager::Get().FindConsoleVariable(RefreshCVarName);
		ASSERT_THAT(IsNotNull(RefreshCVar));
		bRefreshCVarOriginalValue = RefreshCVar->GetBool();

		// Enable explicitly rather than trusting the shipped default. A config or console override would
		// otherwise make every refresh-success test below fail for a reason that has nothing to do with it.
		SetRefreshEnabled(true);
		ASSERT_THAT(IsTrue(RefreshCVar->GetBool()));

		LongWave = TStrongObjectPtr<USoundWave>(MakeWave(LongWaveDuration));
		ShortWave = TStrongObjectPtr<USoundWave>(MakeWave(ShortWaveDuration));

		Cue = TStrongObjectPtr<USoundCue>(NewObject<USoundCue>());
		Mixer = TStrongObjectPtr<USoundNodeMixer>(NewObject<USoundNodeMixer>());
		Cue->FirstNode = Mixer.Get();

		LongWavePlayer = TStrongObjectPtr<USoundNodeWavePlayer>(AttachWavePlayer(LongWave.Get()));
		ShortWavePlayer = TStrongObjectPtr<USoundNodeWavePlayer>(AttachWavePlayer(ShortWave.Get()));
	}

	AFTER_EACH()
	{
		SetRefreshEnabled(bRefreshCVarOriginalValue);

		Cue.Reset();
		Mixer.Reset();
		LongWave.Reset();
		ShortWave.Reset();
		LongWavePlayer.Reset();
		ShortWavePlayer.Reset();
	}

	// Baseline: the bake produces the longer of the two referenced waves. Everything below
	// depends on this starting point being the stale value.
	TEST_METHOD(SoundCue_CookedDurationIsLongestReferencedWave)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();

		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The fix. A wave recooked shorter in its own project, with the cue never recooked,
	// still reports the correct duration once the wave resolves.
	TEST_METHOD(SoundCue_DurationRefreshesAfterReferencedWaveIsRecookedShorter)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();
		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();

		// The trimmed wave is now the shorter of the two, so the short wave sets the length.
		ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The discriminator. With the CVar off the legacy cook-time-only behaviour must return,
	// which also proves the test above is measuring the new code path and not just agreeing
	// with the expected number.
	TEST_METHOD(SoundCue_DurationHoldsCookedValueWhenRefreshDisabled)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();
		SetRefreshEnabled(false);
		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();

		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The refresh is driven by wave resolution, not by getter calls. Without a resolve signal the
	// cooked value stands, which is what keeps GetDuration() free of added work on the audio thread
	// where it is called once per active sound per tick.
	TEST_METHOD(SoundCue_DurationHoldsCookedValueWithoutAResolveSignal)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();
		RecookLongWaveTo(TrimmedLongWaveDuration);
		// Deliberately no SignalWaveResolved().

		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// A partially resolved graph must withhold the refresh rather than publish a duration
	// computed from waves that have not all arrived. USoundNodeDialoguePlayer reports itself
	// as never resolved, so it stands in for any child that cannot answer yet.
	TEST_METHOD(SoundCue_DurationHoldsCookedValueWhileAChildIsUnresolved)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();

		USoundNodeDialoguePlayer* UnresolvedChild = NewObject<USoundNodeDialoguePlayer>();
		Mixer->ChildNodes.Add(UnresolvedChild);

		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();

		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// A refresh withheld while the graph was incomplete must still happen later, once the graph can
	// answer. Withholding is not a terminal state: the next wave to resolve signals again and retries.
	TEST_METHOD(SoundCue_DurationRefreshesOnceTheGraphBecomesResolved)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();

		USoundNodeDialoguePlayer* UnresolvedChild = NewObject<USoundNodeDialoguePlayer>();
		Mixer->ChildNodes.Add(UnresolvedChild);

		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();
		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));

		// The straggler arrives; the graph can now answer accurately.
		Mixer->ChildNodes.Remove(UnresolvedChild);
		SignalWaveResolved();

		ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The refresh lands when the wave resolves, not when a getter asks. Disabling the CVar after the
	// signal cannot undo a refresh that has already happened, which a query-time design could not satisfy.
	TEST_METHOD(SoundCue_RefreshLandsAtSignalTimeNotAtQueryTime)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();
		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();
		SetRefreshEnabled(false);

		ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The resolution defaults the fix relies on. An assigned wave and an empty slot are both
	// resolved states; only a reference still in flight may block, and a dialogue player
	// never claims to be resolved.
	TEST_METHOD(WavePlayer_ReportsResolvedWhenWaveAssignedOrAbsent)
	{
		USoundNodeWavePlayer* WithWave = NewObject<USoundNodeWavePlayer>();
		WithWave->SetSoundWave(ShortWave.Get());
		ASSERT_THAT(IsTrue(WithWave->HasResolvedWaveReferences()));

		USoundNodeWavePlayer* WithoutWave = NewObject<USoundNodeWavePlayer>();
		ASSERT_THAT(IsTrue(WithoutWave->HasResolvedWaveReferences()));

		USoundNodeDialoguePlayer* DialoguePlayer = NewObject<USoundNodeDialoguePlayer>();
		ASSERT_THAT(IsFalse(DialoguePlayer->HasResolvedWaveReferences()));
	}

	// Hard-referenced waves are already non-null on the player when the owning cue's PostLoad runs, while
	// the wave itself is still unserialized. Reading a duration out of one would be reading half an object.
	TEST_METHOD(WavePlayer_ReportsUnresolvedWhileWaveIsStillUnserialized)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();
		ASSERT_THAT(IsTrue(LongWavePlayer->HasResolvedWaveReferences()));

		LongWave->SetFlags(RF_NeedLoad);
		ASSERT_THAT(IsFalse(LongWavePlayer->HasResolvedWaveReferences()));

		// The cue must withhold for as long as that is true, even though the pointer is non-null.
		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();
		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));

		LongWave->ClearFlags(RF_NeedLoad);
		SignalWaveResolved();
		ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// Branch culling drops children at load, so a refresh computed from the survivors would report a
	// shorter cue than the cook did. Keeping the cooked length preserves long-established playback.
	TEST_METHOD(SoundCue_CulledRandomBranchesHoldCookedDuration)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		USoundNodeRandom* Random = NewObject<USoundNodeRandom>();
		Cue->FirstNode = Random;

		// Culling drops branches from the end, so order the short wave first. Only then is the survivor
		// shorter than the cooked duration, which is what makes the veto observable at all.
		Random->ChildNodes.Add(ShortWavePlayer.Get());
		Random->ChildNodes.Add(LongWavePlayer.Get());

		BakeCookedAggregates();
		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));

		// One branch survives, as the mobile MaxNumRandomBranches setting leaves it.
		Random->PreselectAtLevelLoad = 1;
		PostLoadAsRuntime(Random);
		ASSERT_THAT(AreEqual(1, Random->ChildNodes.Num()));
		ASSERT_THAT(IsFalse(Random->HasResolvedWaveReferences()));

		// Only the short wave is left, so an unvetoed refresh would publish ShortWaveDuration here.
		SignalWaveResolved();
		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The veto is specific to culling, not to random nodes. An unculled random node still refreshes,
	// otherwise the fix would exclude every randomizing cue on desktop and console.
	TEST_METHOD(SoundCue_UnculledRandomNodeStillRefreshes)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		USoundNodeRandom* Random = NewObject<USoundNodeRandom>();
		Random->ChildNodes = Mixer->ChildNodes;
		Cue->FirstNode = Random;

		BakeCookedAggregates();

		// PreselectAtLevelLoad must be set for a cull to be on the table at all. Without it the amount
		// resolves to zero, the cull is skipped regardless, and the exclusion flag proves nothing.
		Random->PreselectAtLevelLoad = 1;
		Random->bShouldExcludeFromBranchCulling = true;
		PostLoadAsRuntime(Random);
		ASSERT_THAT(AreEqual(2, Random->ChildNodes.Num()));
		ASSERT_THAT(IsTrue(Random->HasResolvedWaveReferences()));

		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();

		ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The cue-driven exclusion is a second, independent flag. If only the node's own flag suppressed the
	// veto, a cue that opted its graph out of culling would be held on cooked values forever.
	TEST_METHOD(SoundCue_CueExcludedRandomNodeStillRefreshes)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		USoundNodeRandom* Random = NewObject<USoundNodeRandom>();
		Random->ChildNodes = Mixer->ChildNodes;
		Cue->FirstNode = Random;

		BakeCookedAggregates();

		Random->PreselectAtLevelLoad = 1;
		Random->bSoundCueExcludedFromBranchCulling = true;
		PostLoadAsRuntime(Random);
		ASSERT_THAT(AreEqual(2, Random->ChildNodes.Num()));
		ASSERT_THAT(IsTrue(Random->HasResolvedWaveReferences()));

		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();

		ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The cull block runs whenever an amount is set, even when it spares every branch. The veto keys on
	// branches actually removed, so sparing them all must leave the cue free to refresh.
	TEST_METHOD(SoundCue_RandomNodeSparingEveryBranchStillRefreshes)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		USoundNodeRandom* Random = NewObject<USoundNodeRandom>();
		Random->ChildNodes = Mixer->ChildNodes;
		Cue->FirstNode = Random;

		BakeCookedAggregates();

		// Equal to the child count, so the cull loop runs zero times. The count assertion below also
		// catches a platform override sneaking in below this and culling after all.
		Random->PreselectAtLevelLoad = Random->ChildNodes.Num();
		PostLoadAsRuntime(Random);
		ASSERT_THAT(AreEqual(2, Random->ChildNodes.Num()));
		ASSERT_THAT(IsTrue(Random->HasResolvedWaveReferences()));

		RecookLongWaveTo(TrimmedLongWaveDuration);
		SignalWaveResolved();

		ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// The veto has to travel up the graph, not merely answer for the node holding the flag. A random node
	// buried under a mixer must still hold the whole cue on its cooked duration.
	TEST_METHOD(SoundCue_NestedCulledRandomNodeVetoesWholeCue)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		// Short first again, so the surviving branch is the one that would shorten the reported duration.
		USoundNodeRandom* Random = NewObject<USoundNodeRandom>();
		Random->ChildNodes.Add(ShortWavePlayer.Get());
		Random->ChildNodes.Add(LongWavePlayer.Get());
		Mixer->ChildNodes.Reset();
		Mixer->ChildNodes.Add(Random);

		BakeCookedAggregates();
		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));

		Random->PreselectAtLevelLoad = 1;
		PostLoadAsRuntime(Random);
		ASSERT_THAT(AreEqual(1, Random->ChildNodes.Num()));

		// The mixer answers for its subtree, so it must report unresolved on the random node's behalf.
		ASSERT_THAT(IsFalse(Mixer->HasResolvedWaveReferences()));

		SignalWaveResolved();
		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));
	}

	// NotifyWaveReferenceResolved defers the refresh instead of running it inline, so a loading cue walks its
	// graph once rather than once per resolving wave. The deferral is the behaviour under test here.
	TEST_METHOD(SoundCue_NotificationRefreshesOnceTheDeferredPassRuns)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();
		RecookLongWaveTo(TrimmedLongWaveDuration);

		Cue->NotifyWaveReferenceResolved();

		// This thread is still inside the test method, so the queued game thread task cannot have run yet.
		ASSERT_THAT(IsNear(LongWaveDuration, GetRuntimeDuration(), Tolerance));

		// Wait only for the cooked value to move, then assert the exact length. Waiting on the expected
		// number instead would report a refresh that published the wrong one as an indistinguishable timeout.
		TestCommandBuilder
			.Until(TEXT("deferred refresh lands"), [this]()
				{
					return !FMath::IsNearlyEqual(GetRuntimeDuration(), LongWaveDuration, Tolerance);
				})
			.Then([this]()
				{
					ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));
				});
	}

	// The queued flag has to clear once the deferred pass runs. If it ever stuck, every later notification
	// would return early and the cue would silently stop refreshing for the rest of its life.
	TEST_METHOD(SoundCue_NotificationRearmsAfterTheDeferredPassRuns)
	{
		using namespace SoundCueMetaverseComplianceTestsPrivate;

		BakeCookedAggregates();
		RecookLongWaveTo(TrimmedLongWaveDuration);
		Cue->NotifyWaveReferenceResolved();

		TestCommandBuilder
			.Until(TEXT("first deferred refresh lands"), [this]()
				{
					return !FMath::IsNearlyEqual(GetRuntimeDuration(), LongWaveDuration, Tolerance);
				})
			.Then([this]()
				{
					ASSERT_THAT(IsNear(ShortWaveDuration, GetRuntimeDuration(), Tolerance));

					// Second round: the short wave is trimmed below the long one, so the length moves again.
					ShortWave->Duration = RetrimmedShortWaveDuration;
					Cue->NotifyWaveReferenceResolved();
				})
			.Until(TEXT("second deferred refresh lands"), [this]()
				{
					return !FMath::IsNearlyEqual(GetRuntimeDuration(), ShortWaveDuration, Tolerance);
				})
			.Then([this]()
				{
					ASSERT_THAT(IsNear(TrimmedLongWaveDuration, GetRuntimeDuration(), Tolerance));
				});
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
