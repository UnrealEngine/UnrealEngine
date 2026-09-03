// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "Mass/ModuleElementLedger.h"
#include "MassLogging.h"
#include "MassSystem.h"
#include "MassUnloadingTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassLedgerSystemTrackerSweepTest
{

namespace MassLedger = UE::Mass::ModuleElementLedger;
namespace UnloadingModule = UE::Mass::Test::UnloadingModule;

/** Shared surface for the tests that simulate unloads of the fodder package on the live ledger. */
struct FFodderSweepTestBase : FAITestBase
{
	/** @return whether the static subsystem wrapper registry still holds a resolved entry for the given class. */
	static bool RegistryHasEntryFor(const UClass* SubsystemClass)
	{
		for (const UE::Mass::FStaticSubsystemWrapperEntry& Entry : UE::Mass::GetStaticSubsystemWrappers())
		{
			if (Entry.SubsystemClassKey.ResolveObjectPtr() == SubsystemClass)
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Restores the fodder package's ledger record, which every sweep drops for the packages it swept.
	 * @return whether the package is Mass-relevant afterwards. A seen package with no record is skipped as Mass-free
	 * without running a single participant or emitting any diagnostic, so callers assert on this instead of trusting
	 * the sweep call that follows.
	 */
	[[nodiscard]] static bool EnsureFodderPackageIsMassRelevant(const FName FodderPackageName)
	{
		if (MassLedger::IsPackageMassRelevant(FodderPackageName) == false)
		{
			UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);
		}
		return MassLedger::IsPackageMassRelevant(FodderPackageName);
	}

	/**
	 * Suppresses the sparse-element gap report an InstanceData-stage purge will make once a participant of that stage
	 * exists - EModuleUnloadStage::InstanceData documents that none does yet. Suppressed rather than counted: how many
	 * live entity managers report depends on the host.
	 */
	void SuppressSparseElementGapReport()
	{
		GetTestRunner().AddExpectedMessagePlain(TEXT("entities holding the dying types purely as sparse elements are not purged")
			, EAutomationExpectedMessageFlags::Contains, -1);
	}
};

/**
 * The MassSystemTypeTracker unload participant end to end, against the sacrificial wrapper the fodder module
 * hosts: unloading the package dead-marks the wrapper's FMassSystemBitSet index and drops its resolved
 * static-registry entry, and re-registering the package hands the quarantined index back rather than minting a new
 * one - the quarantine contract the dead-marking exists to honor. The fodder module is not a link dependency, so
 * its types are reached by name.
 */
struct FLedger_SystemTrackerSweepDeadMarksWrapper : FFodderSweepTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;

		SuppressSparseElementGapReport();

		AITEST_NOT_NULL("The sacrificial module is expected to load", UnloadingModule::LoadTestTypesModule());

		UPackage* FodderPackage = FindPackage(nullptr, UnloadingModule::ScriptPackagePath);
		AITEST_NOT_NULL("The sacrificial module's script package is expected to resolve", FodderPackage);
		const UClass* SubsystemClass = FindObject<UClass>(FodderPackage, TEXT("MassUnloadingTestSubsystem"));
		const UScriptStruct* WrapperStruct = FindObject<UScriptStruct>(FodderPackage, TEXT("MassSystem_MassUnloadingTestSubsystem"));
		AITEST_NOT_NULL("The sacrificial subsystem class is expected to exist", SubsystemClass);
		AITEST_NOT_NULL("The sacrificial wrapper struct is expected to exist", WrapperStruct);

		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant", EnsureFodderPackageIsMassRelevant(FodderPackage->GetFName()));

		FStructTracker& SystemTracker = FMassSystemBitSetStructTrackerWrapper::StructTracker;
		const int32 WrapperIndex = FMassSystemBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(WrapperStruct));
		AITEST_TRUE("The wrapper struct is expected to receive a valid FMassSystemBitSet index", WrapperIndex != INDEX_NONE);

		// availability up front is not asserted: the dead-marking below is process-wide and irreversible, so a repeat
		// run of this test in the same process starts from an already quarantined index - the state
		// FLedger_SystemTrackerSweepRepeatKeepsQuarantine drives deliberately
		const bool bIndexStartedAvailable = SystemTracker.IsStructTypeAvailable(WrapperIndex);

		// A prior unload-simulating test may already have swept the resolved registry entry; only a real remount
		// re-runs the macro's static initializer, so the entry cannot come back within this process. The tracker
		// legs below are unconditional either way.
		const bool bHadRegistryEntry = RegistryHasEntryFor(SubsystemClass);

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FName(UnloadingModule::ScriptPackagePath)));

		AITEST_FALSE("The wrapper's index is expected to be unavailable once the unload has run", SystemTracker.IsStructTypeAvailable(WrapperIndex));
		AITEST_FALSE("The unload is expected to drop the wrapper's resolved registry entry", RegistryHasEntryFor(SubsystemClass));
		if (bIndexStartedAvailable == false)
		{
			UE_LOGF(LogMass, Log, "%hs: the wrapper's index was already quarantined by an earlier run of this test in"
				" this process; this run verified only that the quarantine stands.", __FUNCTION__);
		}
		if (bHadRegistryEntry == false)
		{
			UE_LOGF(LogMass, Log, "%hs: the registry entry was already swept by an earlier simulated unload; this run"
				" verified only that it stays gone.", __FUNCTION__);
		}

		// Restore the ledger record for later tests, then re-request the index. On a simulated unload the struct
		// object survives, so the primary lookup hands back the same index while the quarantine stands - actual
		// revival (index restored to available) happens only when a real remount re-registers the struct under a
		// new pointer with the same path, which no in-process test can produce.
		UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);
		const int32 RequeriedIndex = FMassSystemBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(WrapperStruct));
		AITEST_EQUAL("Re-requesting the wrapper's index is expected to hand back the quarantined index, not mint a new one"
			, RequeriedIndex, WrapperIndex);
		AITEST_FALSE("The quarantine is expected to stand until a real remount re-registers the struct"
			, SystemTracker.IsStructTypeAvailable(WrapperIndex));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FLedger_SystemTrackerSweepDeadMarksWrapper, "System.Mass.ModuleElementLedger.SystemTrackerSweepDeadMarksWrapper");

/**
 * The sweep against state a previous sweep already dead-marked: the wrapper's quarantine and its dropped registry
 * entry both survive a second unload of the same package. Both sweeps are this test's own, so the repeat is driven
 * regardless of which tests ran before it - unlike the transition legs of
 * FLedger_SystemTrackerSweepDeadMarksWrapper, which only a first sweep in the process can observe. The name orders
 * this after that test so it keeps meeting a live index, but neither test depends on the ordering.
 */
struct FLedger_SystemTrackerSweepRepeatKeepsQuarantine : FFodderSweepTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;

		SuppressSparseElementGapReport();

		AITEST_NOT_NULL("The sacrificial module is expected to load", UnloadingModule::LoadTestTypesModule());

		UPackage* FodderPackage = FindPackage(nullptr, UnloadingModule::ScriptPackagePath);
		AITEST_NOT_NULL("The sacrificial module's script package is expected to resolve", FodderPackage);
		const UClass* SubsystemClass = FindObject<UClass>(FodderPackage, TEXT("MassUnloadingTestSubsystem"));
		const UScriptStruct* WrapperStruct = FindObject<UScriptStruct>(FodderPackage, TEXT("MassSystem_MassUnloadingTestSubsystem"));
		AITEST_NOT_NULL("The sacrificial subsystem class is expected to exist", SubsystemClass);
		AITEST_NOT_NULL("The sacrificial wrapper struct is expected to exist", WrapperStruct);

		FStructTracker& SystemTracker = FMassSystemBitSetStructTrackerWrapper::StructTracker;
		const int32 WrapperIndex = FMassSystemBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(WrapperStruct));
		AITEST_TRUE("The wrapper struct is expected to receive a valid FMassSystemBitSet index", WrapperIndex != INDEX_NONE);

		// the establishing sweep: whatever this process did before, the state the repeat below runs against is
		// dead-marked once this returns
		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant for the establishing sweep"
			, EnsureFodderPackageIsMassRelevant(FodderPackage->GetFName()));
		AITEST_TRUE("The establishing unload broadcast is expected to run"
			, UnloadingModule::BroadcastUnloadFor(FName(UnloadingModule::ScriptPackagePath)));
		AITEST_FALSE("The establishing sweep is expected to leave the wrapper's index quarantined"
			, SystemTracker.IsStructTypeAvailable(WrapperIndex));
		AITEST_FALSE("The establishing sweep is expected to leave no resolved registry entry", RegistryHasEntryFor(SubsystemClass));

		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant for the repeat sweep"
			, EnsureFodderPackageIsMassRelevant(FodderPackage->GetFName()));
		AITEST_TRUE("The repeat unload broadcast is expected to run"
			, UnloadingModule::BroadcastUnloadFor(FName(UnloadingModule::ScriptPackagePath)));

		AITEST_FALSE("The repeat sweep is expected to leave the quarantine standing", SystemTracker.IsStructTypeAvailable(WrapperIndex));
		AITEST_FALSE("The repeat sweep is expected to leave the registry entry gone", RegistryHasEntryFor(SubsystemClass));

		// the record the repeat sweep dropped, restored for later tests
		UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FLedger_SystemTrackerSweepRepeatKeepsQuarantine
	, "System.Mass.ModuleElementLedger.SystemTrackerSweepRepeatKeepsQuarantine");

/**
 * End-of-sweep participant compaction after a misbehaving callback: one participant unregisters another,
 * registers a new participant, and unregisters itself, all from inside its own stage callback. The contract says
 * mid-sweep removals stop running from the next stage on, a mid-sweep registration sits the in-flight sweep out,
 * and the completed sweep compacts both parked lists so the next sweep sees only the survivors.
 */
struct FLedger_MisbehavingParticipantCompaction : FFodderSweepTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;

		SuppressSparseElementGapReport();

		AITEST_NOT_NULL("The sacrificial module is expected to load", UnloadingModule::LoadTestTypesModule());
		const FName FodderPackageName(UnloadingModule::ScriptPackagePath);
		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant", EnsureFodderPackageIsMassRelevant(FodderPackageName));

		int32 VictimStagesSeen = 0;
		bool bVictimSawOnlySafePoint = true;
		int32 MisbehaverStagesSeen = 0;
		int32 JoinerStagesSeen = 0;

		UE::Mass::FModuleUnloadParticipantHandle VictimHandle;
		UE::Mass::FModuleUnloadParticipantHandle MisbehaverHandle;
		UE::Mass::FModuleUnloadParticipantHandle JoinerHandle;
		// the callbacks capture this frame's locals; an assertion failure below must not leave them registered
		ON_SCOPE_EXIT
		{
			MassLedger::UnregisterUnloadParticipant(VictimHandle);
			MassLedger::UnregisterUnloadParticipant(MisbehaverHandle);
			MassLedger::UnregisterUnloadParticipant(JoinerHandle);
		};

		VictimHandle = MassLedger::RegisterUnloadParticipant(
			[&VictimStagesSeen, &bVictimSawOnlySafePoint](UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
			{
				++VictimStagesSeen;
				bVictimSawOnlySafePoint &= (Stage == UE::Mass::EModuleUnloadStage::SafePoint);
			}
			, TEXT("LedgerTestCompactionVictim"));

		MisbehaverHandle = MassLedger::RegisterUnloadParticipant(
			[&MisbehaverStagesSeen, &VictimHandle, &MisbehaverHandle, &JoinerHandle, &JoinerStagesSeen]
				(UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
			{
				++MisbehaverStagesSeen;
				// runs once (the self-unregistration below skips it from the next stage on): every mid-sweep
				// participant-list mutation the contract allows, all from inside a callback
				MassLedger::UnregisterUnloadParticipant(VictimHandle);
				JoinerHandle = MassLedger::RegisterUnloadParticipant(
					[&JoinerStagesSeen](UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
					{
						++JoinerStagesSeen;
					}
					, TEXT("LedgerTestCompactionMidSweepJoiner"));
				MassLedger::UnregisterUnloadParticipant(MisbehaverHandle);
			}
			, TEXT("LedgerTestCompactionMisbehaver"));

		AITEST_TRUE("Both up-front registrations are expected to succeed", VictimHandle.IsValid() && MisbehaverHandle.IsValid());

		AITEST_TRUE("The first unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackageName));

		AITEST_EQUAL("The misbehaver is expected to run exactly once - it unregistered itself in its first stage"
			, MisbehaverStagesSeen, 1);
		// within-stage order is unspecified by contract, so the victim sees SafePoint either once (it ran before
		// the misbehaver) or not at all - never a later stage
		AITEST_TRUE("The victim is expected to see at most one stage", VictimStagesSeen <= 1);
		AITEST_TRUE("Any stage the victim saw is expected to be SafePoint", bVictimSawOnlySafePoint);
		AITEST_EQUAL("A participant registered mid-sweep is expected to sit that sweep out", JoinerStagesSeen, 0);
		AITEST_FALSE("The victim's handle is expected to be reset by the mid-sweep unregistration", VictimHandle.IsValid());
		AITEST_FALSE("The misbehaver's handle is expected to be reset by its self-unregistration", MisbehaverHandle.IsValid());
		AITEST_TRUE("The mid-sweep registration is expected to hand back a valid handle", JoinerHandle.IsValid());

		const int32 VictimStagesAfterFirstSweep = VictimStagesSeen;

		// the sweep dropped the fodder package's ledger record; restore it so the second sweep runs the stages
		// instead of hitting the provenance-hole diagnostic
		UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);
		AITEST_TRUE("The second unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FodderPackageName));

		AITEST_EQUAL("The compacted-away victim is expected to be skipped by the second sweep", VictimStagesSeen, VictimStagesAfterFirstSweep);
		AITEST_EQUAL("The compacted-away misbehaver is expected to be skipped by the second sweep", MisbehaverStagesSeen, 1);
		AITEST_EQUAL("The mid-sweep joiner is expected to run every stage of the second sweep"
			, JoinerStagesSeen, static_cast<int32>(UE::Mass::EModuleUnloadStage::MAX));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FLedger_MisbehavingParticipantCompaction, "System.Mass.ModuleElementLedger.MisbehavingParticipantCompaction");

} // namespace FMassLedgerSystemTrackerSweepTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
