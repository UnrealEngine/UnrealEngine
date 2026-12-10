// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/Element.h"
#include "Mass/ModuleElementLedger.h"
#include "Mass/TestableEnsures.h"
#include "MassEntityTestTypes.h"
#include "MassLedgerSweepTestBase.h"
#include "MassLogging.h"
#include "MassUnloadingTestUtils.h"
#include "Misc/ScopeExit.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassLedgerElementTrackerSweepTest
{

namespace UnloadingModule = UE::Mass::Test::UnloadingModule;

/**
 * The MassElementTypeTracker unload participant end to end, against element types the fodder module hosts: unloading
 * the package dead-marks the element-bitset index of a fragment and of a tag, both tracked by the one shared element
 * tracker, while an element type of a surviving package stays available.
 * Re-requesting a dead-marked type's index hands back the quarantined index rather than minting a new one - on a
 * simulated unload the struct object survives, so the primary lookup answers.
 * Genuine revival needs a real remount, which no in-process test can produce.
 * The fodder module is not a link dependency, so its types are reached by name.
 */
struct FLedger_ElementTrackerSweepDeadMarksElementTypes : UE::Mass::Test::FFodderSweepTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;

		// explicit rather than relying on FElementBitSet::OnModuleInitialized having run in this process: the
		// participant is the subject here, not the registration path
		UE::Mass::RegisterElementTypeUnloadParticipant();

		AITEST_NOT_NULL("The sacrificial module is expected to load", UnloadingModule::LoadTestTypesModule());

		UPackage* FodderPackage = FindPackage(nullptr, UnloadingModule::ScriptPackagePath);
		AITEST_NOT_NULL("The sacrificial module's script package is expected to resolve", FodderPackage);
		const UScriptStruct* FodderFragment = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestFragment_Int"));
		const UScriptStruct* FodderTag = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestTag"));
		AITEST_NOT_NULL("The sacrificial fragment type is expected to exist", FodderFragment);
		AITEST_NOT_NULL("The sacrificial tag type is expected to exist", FodderTag);

		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant", RestoreFodderPackageLedgerRecord(FodderPackage->GetFName()));

		FStructTracker& ElementTracker = UE::Mass::FElementBitSetBaseStructTrackerWrapper::StructTracker;
		const int32 FragmentIndex = FMassFragmentBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(FodderFragment));
		const int32 TagIndex = FMassTagBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(FodderTag));
		const int32 SurvivorIndex = FMassFragmentBitSet::GetTypeIndex<FTestFragment_Int>();
		AITEST_TRUE("The fragment is expected to receive a valid element index", FragmentIndex != INDEX_NONE);
		AITEST_TRUE("The tag is expected to receive a valid element index", TagIndex != INDEX_NONE);
		AITEST_TRUE("The surviving type is expected to receive a valid element index", SurvivorIndex != INDEX_NONE);

		// availability up front is not asserted: the dead-marking below is process-wide and irreversible, so a repeat
		// run of this test in the same process starts from already quarantined indices
		const bool bIndicesStartedAvailable = ElementTracker.IsStructTypeAvailable(FragmentIndex)
			&& ElementTracker.IsStructTypeAvailable(TagIndex);
		const uint32 VersionBeforeUnload = ElementTracker.GetAvailabilityVersion();

		AITEST_TRUE("The unload broadcast is expected to run", UnloadingModule::BroadcastUnloadFor(FName(UnloadingModule::ScriptPackagePath)));

		AITEST_FALSE("The fragment's index is expected to be unavailable once the unload has run", ElementTracker.IsStructTypeAvailable(FragmentIndex));
		AITEST_FALSE("The tag's index is expected to be unavailable once the unload has run", ElementTracker.IsStructTypeAvailable(TagIndex));
		AITEST_TRUE("An element type of a surviving package is expected to stay available", ElementTracker.IsStructTypeAvailable(SurvivorIndex));
		// on a first run in the process this is the positive signal that this broadcast quarantined something
		// on a repeat run it short-circuits, and the repeat-sweep test below carries the order-independent coverage
		AITEST_TRUE("A first run's unload is expected to bump the availability version"
			, bIndicesStartedAvailable == false || ElementTracker.GetAvailabilityVersion() != VersionBeforeUnload);
		// the quarantine leaves classification untouched: the bits route composition splitting and chunk-vs-sparse
		// storage for compositions that still carry the index
		AITEST_TRUE("The quarantined fragment index is expected to stay classified as a fragment"
			, UE::Mass::FElementBitSet::GetTypeBitArray(UE::Mass::EElementType::Fragment).IsBitSet(FragmentIndex));
		AITEST_FALSE("The quarantined fragment index is expected to stay out of the tag classification"
			, UE::Mass::FElementBitSet::GetTypeBitArray(UE::Mass::EElementType::Tag).IsBitSet(FragmentIndex));
		if (bIndicesStartedAvailable == false)
		{
			UE_LOGF(LogMass, Log, "%hs: the fodder indices were already quarantined by an earlier run of this test in"
				" this process; this run verified only that the quarantine stands.", __FUNCTION__);
		}

		// Restore the ledger record for later tests, then re-request the indices.
		// On a simulated unload the struct objects survive, so the primary lookups hand back the same indices while
		// the quarantine stands.
		UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);
		AITEST_EQUAL("Re-requesting the fragment's index is expected to hand back the quarantined index, not mint a new one"
			, FMassFragmentBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(FodderFragment)), FragmentIndex);
		AITEST_EQUAL("Re-requesting the tag's index is expected to hand back the quarantined index, not mint a new one"
			, FMassTagBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(FodderTag)), TagIndex);
		AITEST_FALSE("The quarantine is expected to stand until a real remount re-registers the struct"
			, ElementTracker.IsStructTypeAvailable(FragmentIndex));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FLedger_ElementTrackerSweepDeadMarksElementTypes
	, "System.Mass.ModuleElementLedger.ElementTrackerSweepDeadMarksElementTypes");

/**
 * The sweep against state a previous sweep already dead-marked: the fodder element types' quarantine survives a
 * second unload of the same package.
 * Both sweeps are this test's own, so the coverage holds regardless of which tests ran before it, unlike the
 * first-run legs of FLedger_ElementTrackerSweepDeadMarksElementTypes.
 */
struct FLedger_ElementTrackerSweepRepeatKeepsQuarantine : UE::Mass::Test::FFodderSweepTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;

		UE::Mass::RegisterElementTypeUnloadParticipant();

		AITEST_NOT_NULL("The sacrificial module is expected to load", UnloadingModule::LoadTestTypesModule());

		UPackage* FodderPackage = FindPackage(nullptr, UnloadingModule::ScriptPackagePath);
		AITEST_NOT_NULL("The sacrificial module's script package is expected to resolve", FodderPackage);
		const UScriptStruct* FodderFragment = FindObject<UScriptStruct>(FodderPackage, TEXT("MassUnloadingTestFragment_Int"));
		AITEST_NOT_NULL("The sacrificial fragment type is expected to exist", FodderFragment);

		FStructTracker& ElementTracker = UE::Mass::FElementBitSetBaseStructTrackerWrapper::StructTracker;
		const int32 FragmentIndex = FMassFragmentBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(FodderFragment));
		AITEST_TRUE("The fragment is expected to receive a valid element index", FragmentIndex != INDEX_NONE);

		// the establishing sweep: whatever this process did before, the state the repeat below runs against is
		// dead-marked once this returns
		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant for the establishing sweep"
			, RestoreFodderPackageLedgerRecord(FodderPackage->GetFName()));
		AITEST_TRUE("The establishing unload broadcast is expected to run"
			, UnloadingModule::BroadcastUnloadFor(FName(UnloadingModule::ScriptPackagePath)));
		AITEST_FALSE("The establishing sweep is expected to leave the fragment's index quarantined"
			, ElementTracker.IsStructTypeAvailable(FragmentIndex));

		AITEST_TRUE("The sacrificial package is expected to be Mass-relevant for the repeat sweep"
			, RestoreFodderPackageLedgerRecord(FodderPackage->GetFName()));
		AITEST_TRUE("The repeat unload broadcast is expected to run"
			, UnloadingModule::BroadcastUnloadFor(FName(UnloadingModule::ScriptPackagePath)));
		AITEST_FALSE("The repeat sweep is expected to leave the quarantine standing"
			, ElementTracker.IsStructTypeAvailable(FragmentIndex));

		// the record the repeat sweep dropped, restored for later tests
		UnloadingModule::BroadcastRegisteredFor(UnloadingModule::ModuleName);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FLedger_ElementTrackerSweepRepeatKeepsQuarantine
	, "System.Mass.ModuleElementLedger.ElementTrackerSweepRepeatKeepsQuarantine");

/**
 * FElementBitSet::OnTypeRegistered's classification repair, driven directly: rebinding an index to a differently
 * classified type clears the incumbent category and the aggregates before re-adding, so the tables stay
 * single-valued, with the testable ensures reporting each reclassification.
 * A scope-exit restore rebinds the index's real classification whichever way the test ends, leaving process-global
 * state as it was found.
 */
struct FElementClassificationRepairOnReclassifiedRevival : FAITestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;

		using UE::Mass::FElementBitSet;
		using UE::Mass::EElementType;

		const UScriptStruct* FragmentType = FTestFragment_Float::StaticStruct();
		const UScriptStruct* TagType = FTestTag_A::StaticStruct();
		const int32 Index = FMassFragmentBitSet::GetTypeIndex<FTestFragment_Float>();
		AITEST_TRUE("The fragment is expected to receive a valid element index", Index != INDEX_NONE);
		FElementBitSet::OnTypeRegistered(FragmentType, Index);
		AITEST_TRUE("The index starts classified as a fragment", FElementBitSet::GetTypeBitArray(EElementType::Fragment).IsBitSet(Index));

		// failure-safe: a failed assertion below must not leave a real fragment index reclassified process-wide
		ON_SCOPE_EXIT
		{
			FElementBitSet::OnTypeRegistered(FragmentType, Index);
		};

		// the revival gate's measure agrees before anything is mutated
		AITEST_TRUE("The gate accepts the index's own type", FElementBitSet::IsClassificationConsistent(FragmentType, Index));
		AITEST_FALSE("The gate refuses a reclassifying rebind", FElementBitSet::IsClassificationConsistent(TagType, Index));

		// under the test scope each reclassification logs the counted warning instead of firing the ensure
		// the scope-exit restore is the second
		GetTestRunner().AddExpectedMessagePlain(TEXT("changed the type's classification"), EAutomationExpectedMessageFlags::Contains, 2);

		FElementBitSet::OnTypeRegistered(TagType, Index);
		AITEST_TRUE("The rebind classifies the index as a tag", FElementBitSet::GetTypeBitArray(EElementType::Tag).IsBitSet(Index));
		AITEST_FALSE("The rebind clears the fragment classification", FElementBitSet::GetTypeBitArray(EElementType::Fragment).IsBitSet(Index));
		AITEST_TRUE("The index stays in the fragments-and-tags aggregate", FElementBitSet::GetAllFragmentsAndTags().IsBitSet(Index));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FElementClassificationRepairOnReclassifiedRevival
	, "System.Mass.ModuleElementLedger.ElementClassificationRepairOnReclassifiedRevival");

} // namespace FMassLedgerElementTrackerSweepTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
