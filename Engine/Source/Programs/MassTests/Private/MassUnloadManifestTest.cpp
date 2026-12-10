// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ModuleElementLedger.h"
#include "ModuleElementLedgerImpl.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "TestHarness.h"
#include "Tests/EnsureScope.h"
#include "UObject/UObjectIterator.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

namespace MassLedger = UE::Mass::ModuleElementLedger;

namespace ManifestTest
{
	// The module under sweep is this test program itself: it owns the recorded element, system-wrapper and
	// processor types the manifest assertions look for. Both identities are derived from a type rather than
	// spelled out, so renaming the module cannot leave a stale literal that silently takes the conservative path.
	static const UPackage* GetSuitePackage()
	{
		return UMassLLTProcessorBase::StaticClass()->GetOutermost();
	}

	static FName GetSuiteModuleName()
	{
		return FPackageName::GetShortFName(GetSuitePackage()->GetFName());
	}

	// No return value to check: the package is derived from a registered class, so it cannot be null. The
	// automation twin resolves it by name, which genuinely can fail, which is why its callers assert.
	static void BroadcastSuiteUnload(UE::Mass::FModuleElementLedger& Ledger)
	{
		UPackage* Packages[] = { const_cast<UPackage*>(GetSuitePackage()) };
		Ledger.OnModulePackagesUnloaded(Packages);
	}

	// The sweep drops the package's record, and a seen record-less package is skipped as Mass-free, so a second
	// unload event of the same package needs the record put back first.
	static void ReRegisterSuite(UE::Mass::FModuleElementLedger& Ledger)
	{
		Ledger.OnCompiledInUObjectsRegistered(GetSuiteModuleName(), ECompiledInUObjectsRegisteredStatus::PostCDO);
	}

	/**
	 * A package for the nested event to name, subject to three constraints that between them rule out most of the
	 * obvious choices. It has to be Mass-relevant, or the nested broadcast takes the Mass-free skip and never
	 * latches. It has to differ from the package under sweep, or its record dies with that sweep before the flush.
	 * And it must not be MassCore: the ledger lives there, so an unload naming it sets bSelfUnloading, and the
	 * outer sweep's scope exit then retires the ledger and discards the very latch this test flushes.
	 * Searched rather than named so the test does not depend on which optional Mass modules the host loaded.
	 */
	static const UPackage* FindNestedFodderPackage(const UE::Mass::FModuleElementLedger& Ledger, const UPackage* SweptPackage)
	{
		const FName MassCorePackageName = FPackageName::GetModuleScriptPackageName(FName(TEXT("MassCore")));
		for (TObjectIterator<UPackage> PackageIt; PackageIt; ++PackageIt)
		{
			const UPackage* Package = *PackageIt;
			if (Package == SweptPackage || Package->GetFName() == MassCorePackageName)
			{
				continue;
			}
			if (Ledger.IsPackageMassRelevant(Package->GetFName()))
			{
				return Package;
			}
		}
		return nullptr;
	}
}

/**
 * The manifest a broadcast builds: the unloading package's recorded types land in the dead-key sets as
 * TObjectKeys, the names and the completeness flag match the context's, both IsAffected overloads answer for
 * still-live inputs, and the event serial is monotonic across events.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::BroadcastBuildsManifest", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	TSharedPtr<const UE::Mass::FModuleUnloadManifest> SeenManifest;
	bool bContextCarriedSameManifest = false;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterManifestUnloadParticipant(
		[&SeenManifest, &bContextCarriedSameManifest]
			(const UE::Mass::FModuleUnloadContext& Context, const TSharedRef<const UE::Mass::FModuleUnloadManifest>& Manifest)
		{
			SeenManifest = Manifest;
			bContextCarriedSameManifest = (Context.Manifest == Manifest.ToSharedPtr());
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestCapture"));
	INFO("The manifest registration is expected to succeed");
	REQUIRE(Handle.IsValid());
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(Handle);
	};

	ManifestTest::BroadcastSuiteUnload(Ledger);
	INFO("The participant is expected to have received the manifest");
	REQUIRE(SeenManifest.Get() != nullptr);
	INFO("The context is expected to carry the same manifest it hands the participant");
	CHECK(bContextCarriedSameManifest);

	INFO("The recorded element struct is expected to land in DeadElementStructs");
	CHECK(SeenManifest->DeadElementStructs.Contains(TObjectKey<const UScriptStruct>(FTestFragment_Int::StaticStruct())));
	INFO("The recorded system wrapper struct is expected to land in DeadSystemStructs");
	CHECK(SeenManifest->DeadSystemStructs.Contains(TObjectKey<const UScriptStruct>(FMassSystem_LLTWorldSubsystem::StaticStruct())));
	INFO("The recorded processor class is expected to land in DeadProcessorClasses");
	CHECK(SeenManifest->DeadProcessorClasses.Contains(TObjectKey<const UClass>(UMassLLTProcessorBase::StaticClass())));
	INFO("The package name is expected to land in the manifest");
	CHECK(SeenManifest->UnloadedPackageNames.Contains(ManifestTest::GetSuitePackage()->GetFName()));
	INFO("The manifest is expected to be complete for a fully recorded package");
	CHECK(SeenManifest->bAffectedSetsComplete);
	INFO("IsAffected is expected to answer for a dead-set struct");
	CHECK(SeenManifest->IsAffected(FTestFragment_Int::StaticStruct()));
	INFO("IsAffected is expected to answer for a dead-set class");
	CHECK(SeenManifest->IsAffected(UMassLLTProcessorBase::StaticClass()));
	INFO("IsAffected is expected to reject a surviving struct");
	CHECK_FALSE(SeenManifest->IsAffected(FMassFragment::StaticStruct()));

	const uint64 FirstSerial = SeenManifest->EventSerial;
	INFO("The event serial is expected to be assigned");
	CHECK(FirstSerial > 0);

	ManifestTest::ReRegisterSuite(Ledger);
	ManifestTest::BroadcastSuiteUnload(Ledger);
	INFO("The event serial is expected to be monotonic across events");
	CHECK(SeenManifest->EventSerial > FirstSerial);
}

/**
 * A nested re-entrant broadcast latches into the deferral before the manifest pass runs, so the deferred replay
 * is that event's only delivery to manifest participants - the replay must serve them. The nested event names a
 * different package than the outer sweep, so its record survives to the flush and the replay manifest is the
 * full recorded shape.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::NestedBroadcastServesManifestParticipants", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	const UPackage* FodderPackage = ManifestTest::FindNestedFodderPackage(Ledger, ManifestTest::GetSuitePackage());
	INFO("A second Mass-relevant package is expected to be loaded for the nested event to name");
	REQUIRE(FodderPackage != nullptr);
	const FName FodderPackageName = FodderPackage->GetFName();

	int32 ManifestInvocations = 0;
	bool bReplayManifestCarriedPackage = false;
	UE::Mass::FModuleUnloadParticipantHandle ManifestHandle = Ledger.RegisterManifestUnloadParticipant(
		[&ManifestInvocations, &bReplayManifestCarriedPackage, FodderPackageName]
			(const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>& Manifest)
		{
			++ManifestInvocations;
			if (ManifestInvocations == 2)
			{
				bReplayManifestCarriedPackage = Manifest->UnloadedPackageNames.Contains(FodderPackageName);
			}
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestNestedCapture"));
	INFO("The manifest registration is expected to succeed");
	REQUIRE(ManifestHandle.IsValid());

	bool bNestedDispatched = false;
	UE::Mass::FModuleUnloadParticipantHandle StagedHandle = Ledger.RegisterUnloadParticipant(
		[&Ledger, &bNestedDispatched, FodderPackage](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			if (Stage == UE::Mass::EModuleUnloadStage::SafePoint && !bNestedDispatched)
			{
				// the nested broadcast: a different package, latched into the deferral mid-sweep
				bNestedDispatched = true;
				UPackage* NestedPackages[] = { const_cast<UPackage*>(FodderPackage) };
				Ledger.OnModulePackagesUnloaded(NestedPackages);
			}
		}
		, TEXT("ManifestTestNestedTrigger"));
	INFO("The staged registration is expected to succeed");
	REQUIRE(StagedHandle.IsValid());
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(ManifestHandle);
		Ledger.UnregisterUnloadParticipant(StagedHandle);
	};

	{
		// the nested dispatch trips the re-entrancy ensure that performs the deferral
		FEnsureScope ExpectedReentrancyEnsure;
		ManifestTest::BroadcastSuiteUnload(Ledger);
	}
	INFO("The nested broadcast is expected to have been dispatched from inside the stage loop");
	CHECK(bNestedDispatched);
	INFO("The outer broadcast alone is expected to have served the manifest participant once");
	CHECK(ManifestInvocations == 1);

	Ledger.FlushDeferredSweep();
	INFO("The replay is expected to serve the manifest participant for the nested event");
	CHECK(ManifestInvocations == 2);
	INFO("The replay manifest is expected to carry the nested event's package");
	CHECK(bReplayManifestCarriedPackage);
}

/**
 * A SafePoint veto cannot starve a manifest participant: it is served by the original broadcast, before the
 * stage loop. The deferred replay serves it again - the replay cannot tell a vetoed event (already served) from
 * a nested one (never served), and application is idempotent by contract - while the staged participant replays
 * the full stage sequence.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::VetoDoesNotStarveManifestParticipants", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	int32 ManifestInvocations = 0;
	int32 LegacyStagesSeen = 0;
	bool bVetoNext = true;
	UE::Mass::FModuleUnloadParticipantHandle LegacyHandle = Ledger.RegisterUnloadParticipant(
		[&LegacyStagesSeen, &bVetoNext](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext& Context)
		{
			++LegacyStagesSeen;
			if (bVetoNext && Stage == UE::Mass::EModuleUnloadStage::SafePoint)
			{
				Context.RequestSweepDeferral();
			}
		}
		, TEXT("ManifestTestVetoingLegacy"));
	UE::Mass::FModuleUnloadParticipantHandle ManifestHandle = Ledger.RegisterManifestUnloadParticipant(
		[&ManifestInvocations](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			++ManifestInvocations;
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestCounting"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(LegacyHandle);
		Ledger.UnregisterUnloadParticipant(ManifestHandle);
		// a latched veto left on this detached instance would leak into nothing, but keep the teardown clean
		Ledger.FlushDeferredSweep();
	};

	ManifestTest::BroadcastSuiteUnload(Ledger);
	INFO("The vetoing staged participant is expected to stop after SafePoint");
	CHECK(LegacyStagesSeen == 1);
	INFO("The manifest participant is expected to be served despite the veto");
	CHECK(ManifestInvocations == 1);

	bVetoNext = false;
	Ledger.FlushDeferredSweep();
	constexpr int32 NumStages = static_cast<int32>(UE::Mass::EModuleUnloadStage::MAX);
	INFO("The replay is expected to run the full stage sequence for the staged participant");
	CHECK(LegacyStagesSeen == 1 + NumStages);
	INFO("The replay is expected to re-serve the manifest participant (idempotent by contract)");
	CHECK(ManifestInvocations == 2);
}

/**
 * A package re-registration while its unload sweep is latched invalidates the latch: the record is rebuilt from
 * the new image at registration, so a replay would scrub the reloaded module's live registrations. The flush
 * after the reload delivers nothing.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::ReloadInvalidatesDeferredSweep", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	int32 ManifestInvocations = 0;
	int32 LegacyStagesSeen = 0;
	UE::Mass::FModuleUnloadParticipantHandle LegacyHandle = Ledger.RegisterUnloadParticipant(
		[&LegacyStagesSeen](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext& Context)
		{
			++LegacyStagesSeen;
			if (Stage == UE::Mass::EModuleUnloadStage::SafePoint)
			{
				Context.RequestSweepDeferral();
			}
		}
		, TEXT("ManifestTestReloadVeto"));
	UE::Mass::FModuleUnloadParticipantHandle ManifestHandle = Ledger.RegisterManifestUnloadParticipant(
		[&ManifestInvocations](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			++ManifestInvocations;
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestReloadCounting"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(LegacyHandle);
		Ledger.UnregisterUnloadParticipant(ManifestHandle);
	};

	ManifestTest::BroadcastSuiteUnload(Ledger);
	INFO("The manifest participant is expected to be served by the vetoed broadcast");
	CHECK(ManifestInvocations == 1);
	INFO("The vetoing staged participant is expected to stop after SafePoint");
	CHECK(LegacyStagesSeen == 1);

	{
		// the reload: the same module registers again while its sweep is latched, which logs the lost-sweep warning
		FExpectMassWarnings ExpectedLostSweepWarning;
		ManifestTest::ReRegisterSuite(Ledger);
	}

	Ledger.FlushDeferredSweep();
	INFO("The flush after the reload is expected to replay nothing to the manifest participant");
	CHECK(ManifestInvocations == 1);
	INFO("The flush after the reload is expected to replay nothing to the staged participant");
	CHECK(LegacyStagesSeen == 1);
}

#if UE_WITH_MASS_TYPE_LEDGER_DEBUG
/**
 * The same invalidation inside the flush body: a re-registration landing after FlushDeferredSweep took the
 * latch (nothing left in it to remove) and before the replay must still cancel that package's replay, through
 * PackageNamesBeingFlushed.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::ReloadDuringFlushInvalidatesReplay", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	int32 ManifestInvocations = 0;
	bool bVetoNext = true;
	UE::Mass::FModuleUnloadParticipantHandle LegacyHandle = Ledger.RegisterUnloadParticipant(
		[&bVetoNext](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext& Context)
		{
			if (bVetoNext && Stage == UE::Mass::EModuleUnloadStage::SafePoint)
			{
				Context.RequestSweepDeferral();
			}
		}
		, TEXT("ManifestTestFlushWindowVeto"));
	UE::Mass::FModuleUnloadParticipantHandle ManifestHandle = Ledger.RegisterManifestUnloadParticipant(
		[&ManifestInvocations](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			++ManifestInvocations;
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestFlushWindowCounting"));
	ON_SCOPE_EXIT
	{
		Ledger.DebugFlushDeferredSweepPreResolveHook = nullptr;
		Ledger.UnregisterUnloadParticipant(LegacyHandle);
		Ledger.UnregisterUnloadParticipant(ManifestHandle);
	};

	ManifestTest::BroadcastSuiteUnload(Ledger);
	INFO("The manifest participant is expected to be served by the vetoed broadcast");
	CHECK(ManifestInvocations == 1);

	// the re-registration lands after the flush takes the latch and before it resolves the names
	bVetoNext = false;
	Ledger.DebugFlushDeferredSweepPreResolveHook = [&Ledger]()
	{
		ManifestTest::ReRegisterSuite(Ledger);
	};
	{
		FExpectMassWarnings ExpectedLostSweepWarning;
		Ledger.FlushDeferredSweep();
	}
	INFO("The replay is expected to be cancelled by the mid-flush re-registration");
	CHECK(ManifestInvocations == 1);
}
#endif // UE_WITH_MASS_TYPE_LEDGER_DEBUG

/**
 * The parked-work deadline: a participant that parked gets its deadline callback exactly once per deadline
 * broadcast (the record clears with the delivery), an Applied participant never gets one, and retirement
 * delivers the LedgerRetiring deadline before the registrations are dropped.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::ParkedWorkDeadlines", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	TArray<UE::Mass::EModuleUnloadDeadline> ParkedDeadlines;
	int32 AppliedDeadlines = 0;
	UE::Mass::FModuleUnloadParticipantHandle ParkedHandle = Ledger.RegisterManifestUnloadParticipant(
		[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			return UE::Mass::EModuleUnloadDisposition::Parked;
		}
		, [&ParkedDeadlines](const UE::Mass::EModuleUnloadDeadline Reason)
		{
			ParkedDeadlines.Add(Reason);
		}
		, TEXT("ManifestTestParking"));
	UE::Mass::FModuleUnloadParticipantHandle AppliedHandle = Ledger.RegisterManifestUnloadParticipant(
		[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [&AppliedDeadlines](UE::Mass::EModuleUnloadDeadline)
		{
			++AppliedDeadlines;
		}
		, TEXT("ManifestTestApplying"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(ParkedHandle);
		Ledger.UnregisterUnloadParticipant(AppliedHandle);
	};

	ManifestTest::BroadcastSuiteUnload(Ledger);

	Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
	INFO("The parked participant is expected to get the pre-GC deadline");
	REQUIRE(ParkedDeadlines.Num() == 1);
	INFO("The deadline reason is expected to be PreGarbageCollect");
	CHECK(ParkedDeadlines.Last() == UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);

	Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
	INFO("A second deadline with nothing newly parked is expected to deliver nothing");
	CHECK(ParkedDeadlines.Num() == 1);

	// a participant that applies at its own safe point and says so gets no deadline
	ManifestTest::ReRegisterSuite(Ledger);
	ManifestTest::BroadcastSuiteUnload(Ledger);
	Ledger.NotifyParkedWorkApplied(ParkedHandle);
	Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
	INFO("A parked record cleared by NotifyParkedWorkApplied is expected to deliver no deadline");
	CHECK(ParkedDeadlines.Num() == 1);

	// park again, then retire: the LedgerRetiring deadline must arrive before the registrations are dropped
	ManifestTest::ReRegisterSuite(Ledger);
	ManifestTest::BroadcastSuiteUnload(Ledger);
	Ledger.Retire();
	INFO("Retirement is expected to deliver the LedgerRetiring deadline");
	REQUIRE(ParkedDeadlines.Num() == 2);
	INFO("The retirement deadline reason is expected to be LedgerRetiring");
	CHECK(ParkedDeadlines.Last() == UE::Mass::EModuleUnloadDeadline::LedgerRetiring);

	INFO("The Applied participant is expected to never see a deadline");
	CHECK(AppliedDeadlines == 0);
}

/**
 * The union a parked participant performs when a second event arrives: the manifest fields append cleanly, the
 * key sets deduplicate, and each event is served exactly once. Key survival past the objects' destruction is
 * TObjectKey's own guarantee and is not reproducible in-process, so it is deliberately not asserted here.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::RetainedManifestUnions", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	UE::Mass::FModuleUnloadManifest Accumulated;
	int32 Parkings = 0;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterManifestUnloadParticipant(
		[&Accumulated, &Parkings](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>& Manifest)
		{
			// the union a participant holding parked work performs when a second event arrives
			Accumulated.UnloadedPackageNames.Append(Manifest->UnloadedPackageNames);
			Accumulated.DeadElementStructs.Append(Manifest->DeadElementStructs);
			++Parkings;
			return UE::Mass::EModuleUnloadDisposition::Parked;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestUnion"));
	ON_SCOPE_EXIT
	{
		// the callback parks on every event and this test never applies, so the record is cleared here rather
		// than forfeited - unregistering with it outstanding logs the parked-work-lost warning
		Ledger.NotifyParkedWorkApplied(Handle);
		Ledger.UnregisterUnloadParticipant(Handle);
	};

	ManifestTest::BroadcastSuiteUnload(Ledger);
	ManifestTest::ReRegisterSuite(Ledger);
	ManifestTest::BroadcastSuiteUnload(Ledger);

	INFO("Both events are expected to have been served");
	CHECK(Parkings == 2);
	INFO("The union of two same-package events is expected to hold one package name");
	CHECK(Accumulated.UnloadedPackageNames.Num() == 1);
	INFO("The unioned dead-key set is expected to keep answering membership");
	CHECK(Accumulated.DeadElementStructs.Contains(TObjectKey<const UScriptStruct>(FTestFragment_Int::StaticStruct())));
}

/**
 * The live free-function surface: registration routes through Get() on the process-wide ledger, the handle is
 * current, the applied-notification and unregistration free functions accept it. No broadcast is driven - the
 * live ledger's sweeps belong to the ledger tests - so this pins the registration route, not the sweep.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::LiveSurfaceRegistration", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterManifestUnloadParticipant(
		[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestLiveSurface"));
	INFO("The live-surface registration is expected to succeed");
	REQUIRE(Handle.IsValid());
	INFO("The registration is expected to be current on the live ledger");
	CHECK(MassLedger::IsParticipantRegistrationCurrent(Handle));
	// safe with nothing parked, by contract
	MassLedger::NotifyParkedWorkApplied(Handle);
	MassLedger::UnregisterUnloadParticipant(Handle);
	INFO("Unregistration is expected to reset the handle");
	CHECK_FALSE(Handle.IsValid());
}

/**
 * Unregistering a parked participant forfeits its deadline: the loss is logged at unregistration, and a later
 * deadline broadcast delivers nothing to it - the liveness re-check's silence, pinned.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::UnregisteredParkedGetsNoDeadline", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	int32 Deadlines = 0;
	int32 Parkings = 0;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterManifestUnloadParticipant(
		[&Parkings](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			++Parkings;
			return UE::Mass::EModuleUnloadDisposition::Parked;
		}
		, [&Deadlines](UE::Mass::EModuleUnloadDeadline)
		{
			++Deadlines;
		}
		, TEXT("ManifestTestForfeit"));
	INFO("The registration is expected to succeed");
	REQUIRE(Handle.IsValid());

	ManifestTest::BroadcastSuiteUnload(Ledger);
	// Without this the test's only assertion is a negative: a sweep that stopped serving the manifest pass
	// would park nothing, forfeit nothing, and still satisfy the zero-deadline expectation below. The
	// automation twin gets this proof from the expected-message count, which has no Catch2 equivalent.
	INFO("The participant is expected to have parked, so that the unregistration below forfeits something");
	CHECK(Parkings == 1);

	{
		// unregistering with parked work outstanding logs the loss
		FExpectMassWarnings ExpectedParkedWorkLostWarning;
		Ledger.UnregisterUnloadParticipant(Handle);
	}

	Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
	INFO("An unregistered participant is expected to receive no deadline");
	CHECK(Deadlines == 0);
}

/**
 * A participant unregistered mid-sweep stays stored until the sweep tail compacts, so storage cannot stand in
 * for liveness: a deadline broadcast arriving inside the same sweep (GC reached from a sweep callback) must not
 * deliver to it - its unregistration already declared the parked work lost.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::MidSweepUnregistrationSuppressesDeadline", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	int32 ParkedDeadlines = 0;
	UE::Mass::FModuleUnloadParticipantHandle ParkedHandle = Ledger.RegisterManifestUnloadParticipant(
		[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			return UE::Mass::EModuleUnloadDisposition::Parked;
		}
		, [&ParkedDeadlines](UE::Mass::EModuleUnloadDeadline)
		{
			++ParkedDeadlines;
		}
		, TEXT("ManifestTestMidSweepParked"));
	INFO("The parked registration is expected to succeed");
	REQUIRE(ParkedHandle.IsValid());

	// served after the parked participant (registration order): unregisters it mid-sweep, then delivers the
	// deadline broadcast from inside the sweep the way a pre-GC delegate reached from a sweep callback does
	bool bUnregisteredMidSweep = false;
	UE::Mass::FModuleUnloadParticipantHandle TriggerHandle = Ledger.RegisterManifestUnloadParticipant(
		[&Ledger, &ParkedHandle, &bUnregisteredMidSweep]
			(const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			Ledger.UnregisterUnloadParticipant(ParkedHandle);
			bUnregisteredMidSweep = true;
			Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestMidSweepTrigger"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(TriggerHandle);
	};

	{
		// the mid-sweep unregistration logs the parked-work loss twice: once at the call, once at the sweep tail
		FExpectMassWarnings ExpectedParkedWorkLostWarnings;
		ManifestTest::BroadcastSuiteUnload(Ledger);
	}
	INFO("The trigger participant is expected to have unregistered the parked one mid-sweep");
	CHECK(bUnregisteredMidSweep);
	INFO("The mid-sweep deadline is expected to deliver nothing to the unregistered participant");
	CHECK(ParkedDeadlines == 0);

	// the sweep tail compacted the unregistered entry, so a later deadline delivers nothing either
	Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
	INFO("A post-sweep deadline is expected to deliver nothing to the unregistered participant");
	CHECK(ParkedDeadlines == 0);
}

/**
 * The conservative-path manifest: an unload naming a package the ledger never saw registering produces a
 * names-only manifest - empty dead-key sets, completeness false - and IsAffected answers through the name
 * backstop only. The fabricated package is renamed out of /Script and garbage-marked before the test ends.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::ConservativePathManifest", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	// created after the detached instance's backfill, so this ledger never saw it register
	static int32 UniqueSuffix = 0;
	const FString PackageName = FString::Printf(TEXT("/Script/MassManifestTestUnseen_%d"), UniqueSuffix++);
	UPackage* FakePackage = CreatePackage(*PackageName);
	INFO("The fabricated package is expected to be created");
	REQUIRE(FakePackage != nullptr);
	ON_SCOPE_EXIT
	{
		const FString RetiredName = FString::Printf(TEXT("/MassManifestRetired%s"), *PackageName.Replace(TEXT("/"), TEXT("_")));
		// The rename is what keeps this package out of every later ledger's BackfillLoadedPackages, which
		// filters on IsScriptPackage; a silent failure would leak it into their SeenPackages sets.
		INFO("The fabricated package is expected to be renamed out of /Script");
		CHECK(FakePackage->Rename(*RetiredName, nullptr, REN_NonTransactional | REN_DontCreateRedirectors));
		FakePackage->MarkAsGarbage();
	};

	TSharedPtr<const UE::Mass::FModuleUnloadManifest> SeenManifest;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterManifestUnloadParticipant(
		[&SeenManifest](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>& Manifest)
		{
			SeenManifest = Manifest;
			return UE::Mass::EModuleUnloadDisposition::Applied;
		}
		, [](UE::Mass::EModuleUnloadDeadline) {}
		, TEXT("ManifestTestConservative"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(Handle);
	};

	{
		// the unseen package trips the conservative-path ensure
		FEnsureScope ExpectedUnseenPackageEnsure;
		UPackage* Packages[] = { FakePackage };
		Ledger.OnModulePackagesUnloaded(Packages);
	}

	INFO("The participant is expected to have received the conservative manifest");
	REQUIRE(SeenManifest.Get() != nullptr);
	INFO("The manifest is expected to carry the unseen package's name");
	CHECK(SeenManifest->UnloadedPackageNames.Contains(FakePackage->GetFName()));
	INFO("The dead element set is expected to be empty on the conservative path");
	CHECK(SeenManifest->DeadElementStructs.Num() == 0);
	INFO("The dead system set is expected to be empty on the conservative path");
	CHECK(SeenManifest->DeadSystemStructs.Num() == 0);
	INFO("The dead processor set is expected to be empty on the conservative path");
	CHECK(SeenManifest->DeadProcessorClasses.Num() == 0);
	INFO("The dead extension set is expected to be empty on the conservative path");
	CHECK(SeenManifest->DeadExtensionClasses.Num() == 0);
	INFO("The conservative manifest is expected to report incomplete sets");
	CHECK_FALSE(SeenManifest->bAffectedSetsComplete);
}

/** The registration ensure's rejection path: an unbound deadline callback yields an invalid handle. */
TEST_CASE("Mass::ModuleElementLedger::Manifest::UnboundCallbackRejected", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	UE::Mass::FModuleUnloadParticipantHandle Handle;
	{
		FEnsureScope ExpectedUnboundCallbackEnsure;
		Handle = Ledger.RegisterManifestUnloadParticipant(
			[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
			{
				return UE::Mass::EModuleUnloadDisposition::Applied;
			}
			, UE::Mass::FManifestUnloadDeadlineFunction()
			, TEXT("ManifestTestUnbound"));
	}
	INFO("A registration with an unbound deadline callback is expected to be rejected");
	CHECK_FALSE(Handle.IsValid());
}

#if UE_WITH_MASS_TYPE_LEDGER_DEBUG
/**
 * A registration attempted from inside a LedgerRetiring deadline callback is rejected, not revived-then-wiped:
 * Get()'s revival branch refuses while the retirement is in flight, and the husk's retired gate rejects the
 * registration. Needs the process-wide instance (the revival branch is Get()'s), so the swap isolates it.
 *
 * Deliberately a bare TEST_CASE rather than a fixture, and the same goes for LiveSurfaceRegistration: a
 * fixture would construct an FMassEntityManager, whose RegisterBuiltInTypes registers production unload
 * participants (MassSystem, TypeManager, the observer registries) on whichever ledger Get() resolves to.
 * Inside the swap window that is the swapped-in instance, so those registrations would be stranded on an
 * instance this test then retires and discards.
 */
TEST_CASE("Mass::ModuleElementLedger::Manifest::RetiringLedgerRejectsRegistration", "[Mass][ModuleElementLedger][Manifest]")
{
	UE::Mass::FScopedLedgerSwap LedgerSwap;

	// the swap-created live instance, driven through its members; the global delegates stay untouched
	UE::Mass::FModuleElementLedger& Ledger = UE::Mass::FModuleElementLedger::Get();

	bool bInnerRegistrationRejected = false;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterManifestUnloadParticipant(
		[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
		{
			return UE::Mass::EModuleUnloadDisposition::Parked;
		}
		, [&bInnerRegistrationRejected](UE::Mass::EModuleUnloadDeadline)
		{
			UE::Mass::FModuleUnloadParticipantHandle InnerHandle = MassLedger::RegisterManifestUnloadParticipant(
				[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
				{
					return UE::Mass::EModuleUnloadDisposition::Applied;
				}
				, [](UE::Mass::EModuleUnloadDeadline) {}
				, TEXT("ManifestTestRetiringInner"));
			bInnerRegistrationRejected = (InnerHandle.IsValid() == false);
		}
		, TEXT("ManifestTestRetiringOuter"));
	INFO("The outer registration is expected to succeed");
	REQUIRE(Handle.IsValid());

	ManifestTest::BroadcastSuiteUnload(Ledger);

	{
		// the refused revival and the retired-ledger rejection are two ensures on this thread
		FEnsureScope ExpectedRetirementEnsures;
		UE::Mass::FModuleElementLedger::RetireInstance();
	}

	INFO("The registration from inside the retiring deadline callback is expected to be rejected");
	CHECK(bInnerRegistrationRejected);
}
#endif // UE_WITH_MASS_TYPE_LEDGER_DEBUG

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
