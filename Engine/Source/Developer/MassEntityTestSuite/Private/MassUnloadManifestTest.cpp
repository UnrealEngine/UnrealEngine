// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/ModuleElementLedger.h"
#include "ModuleElementLedgerImpl.h"
#include "MassEntityTestTypes.h"
#include "MassSystem.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassUnloadManifestTest
{

namespace MassLedger = UE::Mass::ModuleElementLedger;

/**
 * Base for manifest-protocol tests: a detached ledger driven directly, so the process-wide ledger and its
 * production participants are untouched, plus the re-registration helper a second unload event of the same
 * package needs (the first sweep drops the package's record, and a seen record-less package is skipped as
 * Mass-free).
 */
struct FManifestTestBase : FAITestBase
{
	static constexpr const TCHAR* SuitePackagePath = TEXT("/Script/MassEntityTestSuite");
	static constexpr const TCHAR* SuiteModuleName = TEXT("MassEntityTestSuite");
	static constexpr const TCHAR* FodderPackagePath = TEXT("/Script/MassUnloadingTestModule");

	static UPackage* FindSuitePackage()
	{
		return FindPackage(nullptr, SuitePackagePath);
	}

	static bool BroadcastSuiteUnload(UE::Mass::FModuleElementLedger& Ledger)
	{
		UPackage* Package = FindSuitePackage();
		if (Package == nullptr)
		{
			return false;
		}
		UPackage* Packages[] = { Package };
		Ledger.OnModulePackagesUnloaded(Packages);
		return true;
	}
};

/**
 * The manifest a broadcast builds: the unloading package's recorded types land in the dead-key sets as
 * TObjectKeys, the names and the completeness flag match the context's, both IsAffected overloads answer for
 * still-live inputs, and the event serial is monotonic across events.
 */
struct FManifest_BroadcastBuildsManifest : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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
		AITEST_TRUE("The manifest registration is expected to succeed", Handle.IsValid());
		ON_SCOPE_EXIT
		{
			Ledger.UnregisterUnloadParticipant(Handle);
		};

		AITEST_TRUE("The suite package unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		AITEST_NOT_NULL("The participant is expected to have received the manifest", SeenManifest.Get());
		AITEST_TRUE("The context is expected to carry the same manifest it hands the participant", bContextCarriedSameManifest);

		AITEST_TRUE("The recorded element struct is expected to land in DeadElementStructs"
			, SeenManifest->DeadElementStructs.Contains(TObjectKey<const UScriptStruct>(FTestFragment_Int::StaticStruct())));
		AITEST_TRUE("The recorded system wrapper struct is expected to land in DeadSystemStructs"
			, SeenManifest->DeadSystemStructs.Contains(TObjectKey<const UScriptStruct>(FMassSystem_TestWorldSubsystem::StaticStruct())));
		AITEST_TRUE("The recorded processor class is expected to land in DeadProcessorClasses"
			, SeenManifest->DeadProcessorClasses.Contains(TObjectKey<const UClass>(UMassTestProcessorBase::StaticClass())));
		AITEST_TRUE("The package name is expected to land in the manifest", SeenManifest->UnloadedPackageNames.Contains(FName(SuitePackagePath)));
		AITEST_TRUE("The manifest is expected to be complete for a fully recorded package", SeenManifest->bAffectedSetsComplete);
		AITEST_TRUE("IsAffected is expected to answer for a dead-set struct", SeenManifest->IsAffected(FTestFragment_Int::StaticStruct()));
		AITEST_TRUE("IsAffected is expected to answer for a dead-set class", SeenManifest->IsAffected(UMassTestProcessorBase::StaticClass()));
		AITEST_FALSE("IsAffected is expected to reject a surviving struct", SeenManifest->IsAffected(FMassFragment::StaticStruct()));

		const uint64 FirstSerial = SeenManifest->EventSerial;
		AITEST_TRUE("The event serial is expected to be assigned", FirstSerial > 0);

		// second event of the same package: restore the record first, since the sweep dropped it
		Ledger.OnCompiledInUObjectsRegistered(FName(SuiteModuleName), ECompiledInUObjectsRegisteredStatus::PostCDO);
		AITEST_TRUE("The second unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		AITEST_TRUE("The event serial is expected to be monotonic across events", SeenManifest->EventSerial > FirstSerial);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_BroadcastBuildsManifest, "System.Mass.ModuleElementLedger.Manifest.BroadcastBuildsManifest");

/**
 * A nested re-entrant broadcast latches into the deferral before the manifest pass runs, so the deferred replay
 * is that event's only delivery to manifest participants - the replay must serve them. The nested event names a
 * different package than the outer sweep, so its record survives to the flush and the replay manifest is the
 * full recorded shape.
 */
struct FManifest_NestedBroadcastServesManifestParticipants : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		// loaded ahead of the ledger so its backfill records the fodder package the nested event names
		FModuleManager::Get().LoadModule(TEXT("MassUnloadingTestModule"));
		UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

		int32 ManifestInvocations = 0;
		bool bReplayManifestCarriedPackage = false;
		UE::Mass::FModuleUnloadParticipantHandle ManifestHandle = Ledger.RegisterManifestUnloadParticipant(
			[&ManifestInvocations, &bReplayManifestCarriedPackage]
				(const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>& Manifest)
			{
				++ManifestInvocations;
				if (ManifestInvocations == 2)
				{
					bReplayManifestCarriedPackage = Manifest->UnloadedPackageNames.Contains(FName(FodderPackagePath));
				}
				return UE::Mass::EModuleUnloadDisposition::Applied;
			}
			, [](UE::Mass::EModuleUnloadDeadline) {}
			, TEXT("ManifestTestNestedCapture"));
		AITEST_TRUE("The manifest registration is expected to succeed", ManifestHandle.IsValid());

		bool bNestedDispatched = false;
		UE::Mass::FModuleUnloadParticipantHandle StagedHandle = Ledger.RegisterUnloadParticipant(
			[&Ledger, &bNestedDispatched](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
			{
				if (Stage == UE::Mass::EModuleUnloadStage::SafePoint && !bNestedDispatched)
				{
					// the nested broadcast: a different package, latched into the deferral mid-sweep
					if (UPackage* FodderPackage = FindPackage(nullptr, FodderPackagePath))
					{
						UPackage* NestedPackages[] = { FodderPackage };
						Ledger.OnModulePackagesUnloaded(NestedPackages);
						bNestedDispatched = true;
					}
				}
			}
			, TEXT("ManifestTestNestedTrigger"));
		AITEST_TRUE("The staged registration is expected to succeed", StagedHandle.IsValid());
		ON_SCOPE_EXIT
		{
			Ledger.UnregisterUnloadParticipant(ManifestHandle);
			Ledger.UnregisterUnloadParticipant(StagedHandle);
		};

		// registered past the early returns above: a positive-count expectation left unmatched reports its own error
		// alongside the real failure
		GetTestRunner().AddExpectedMessagePlain(TEXT("Re-entrant module-unload broadcast"), EAutomationExpectedMessageFlags::Contains, 1);

		AITEST_TRUE("The outer unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		AITEST_TRUE("The nested broadcast is expected to have been dispatched from inside the stage loop", bNestedDispatched);
		AITEST_EQUAL("The outer broadcast alone is expected to have served the manifest participant once", ManifestInvocations, 1);

		Ledger.FlushDeferredSweep();
		AITEST_EQUAL("The replay is expected to serve the manifest participant for the nested event", ManifestInvocations, 2);
		AITEST_TRUE("The replay manifest is expected to carry the nested event's package", bReplayManifestCarriedPackage);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_NestedBroadcastServesManifestParticipants
	, "System.Mass.ModuleElementLedger.Manifest.NestedBroadcastServesManifestParticipants");

/**
 * A SafePoint veto cannot starve a manifest participant: it is served by the original broadcast, before the
 * stage loop. The deferred replay serves it again - the replay cannot tell a vetoed event (already served) from
 * a nested one (never served), and application is idempotent by contract - while the staged participant replays
 * the full stage sequence.
 */
struct FManifest_VetoDoesNotStarveManifestParticipants : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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

		AITEST_TRUE("The vetoed broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		AITEST_EQUAL("The vetoing staged participant is expected to stop after SafePoint", LegacyStagesSeen, 1);
		AITEST_EQUAL("The manifest participant is expected to be served despite the veto", ManifestInvocations, 1);

		bVetoNext = false;
		Ledger.FlushDeferredSweep();
		constexpr int32 NumStages = static_cast<int32>(UE::Mass::EModuleUnloadStage::MAX);
		AITEST_EQUAL("The replay is expected to run the full stage sequence for the staged participant", LegacyStagesSeen, 1 + NumStages);
		AITEST_EQUAL("The replay is expected to re-serve the manifest participant (idempotent by contract)", ManifestInvocations, 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_VetoDoesNotStarveManifestParticipants
	, "System.Mass.ModuleElementLedger.Manifest.VetoDoesNotStarveManifestParticipants");

/**
 * A package re-registration while its unload sweep is latched invalidates the latch: the record is rebuilt from
 * the new image at registration, so a replay would scrub the reloaded module's live registrations. The flush
 * after the reload delivers nothing.
 */
struct FManifest_ReloadInvalidatesDeferredSweep : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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

		AITEST_TRUE("The vetoed broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		AITEST_EQUAL("The manifest participant is expected to be served by the vetoed broadcast", ManifestInvocations, 1);
		AITEST_EQUAL("The vetoing staged participant is expected to stop after SafePoint", LegacyStagesSeen, 1);

		// the reload: the same module registers again while its sweep is latched
		GetTestRunner().AddExpectedMessagePlain(TEXT("re-registered while its unload sweep was still deferred")
			, EAutomationExpectedMessageFlags::Contains, 1);
		Ledger.OnCompiledInUObjectsRegistered(FName(SuiteModuleName), ECompiledInUObjectsRegisteredStatus::PostCDO);

		Ledger.FlushDeferredSweep();
		AITEST_EQUAL("The flush after the reload is expected to replay nothing to the manifest participant", ManifestInvocations, 1);
		AITEST_EQUAL("The flush after the reload is expected to replay nothing to the staged participant", LegacyStagesSeen, 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_ReloadInvalidatesDeferredSweep
	, "System.Mass.ModuleElementLedger.Manifest.ReloadInvalidatesDeferredSweep");

#if UE_WITH_MASS_TYPE_LEDGER_DEBUG
/**
 * The same invalidation inside the flush body: a re-registration landing after FlushDeferredSweep took the
 * latch (nothing left in it to remove) and before the replay must still cancel that package's replay, through
 * PackageNamesBeingFlushed.
 */
struct FManifest_ReloadDuringFlushInvalidatesReplay : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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

		AITEST_TRUE("The vetoed broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		AITEST_EQUAL("The manifest participant is expected to be served by the vetoed broadcast", ManifestInvocations, 1);

		// the re-registration lands after the flush takes the latch and before it resolves the names
		bVetoNext = false;
		Ledger.DebugFlushDeferredSweepPreResolveHook = [&Ledger]()
		{
			Ledger.OnCompiledInUObjectsRegistered(FName(SuiteModuleName), ECompiledInUObjectsRegisteredStatus::PostCDO);
		};
		GetTestRunner().AddExpectedMessagePlain(TEXT("re-registered while its unload sweep was still deferred")
			, EAutomationExpectedMessageFlags::Contains, 1);
		Ledger.FlushDeferredSweep();
		AITEST_EQUAL("The replay is expected to be cancelled by the mid-flush re-registration", ManifestInvocations, 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_ReloadDuringFlushInvalidatesReplay
	, "System.Mass.ModuleElementLedger.Manifest.ReloadDuringFlushInvalidatesReplay");
#endif // UE_WITH_MASS_TYPE_LEDGER_DEBUG

/**
 * The parked-work deadline: a participant that parked gets its deadline callback exactly once per deadline
 * broadcast (the record clears with the delivery), an Applied participant never gets one, and retirement
 * delivers the LedgerRetiring deadline before the registrations are dropped.
 */
struct FManifest_ParkedWorkDeadlines : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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

		AITEST_TRUE("The first unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));

		Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
		AITEST_EQUAL("The parked participant is expected to get the pre-GC deadline", ParkedDeadlines.Num(), 1);
		AITEST_TRUE("The deadline reason is expected to be PreGarbageCollect"
			, ParkedDeadlines.Last() == UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);

		Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
		AITEST_EQUAL("A second deadline with nothing newly parked is expected to deliver nothing", ParkedDeadlines.Num(), 1);

		// a participant that applies at its own safe point and says so gets no deadline
		Ledger.OnCompiledInUObjectsRegistered(FName(SuiteModuleName), ECompiledInUObjectsRegisteredStatus::PostCDO);
		AITEST_TRUE("The second unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		Ledger.NotifyParkedWorkApplied(ParkedHandle);
		Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
		AITEST_EQUAL("A parked record cleared by NotifyParkedWorkApplied is expected to deliver no deadline", ParkedDeadlines.Num(), 1);

		// park again, then retire: the LedgerRetiring deadline must arrive before the registrations are dropped
		Ledger.OnCompiledInUObjectsRegistered(FName(SuiteModuleName), ECompiledInUObjectsRegisteredStatus::PostCDO);
		AITEST_TRUE("The third unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		Ledger.Retire();
		AITEST_EQUAL("Retirement is expected to deliver the LedgerRetiring deadline", ParkedDeadlines.Num(), 2);
		AITEST_TRUE("The retirement deadline reason is expected to be LedgerRetiring"
			, ParkedDeadlines.Last() == UE::Mass::EModuleUnloadDeadline::LedgerRetiring);

		AITEST_EQUAL("The Applied participant is expected to never see a deadline", AppliedDeadlines, 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_ParkedWorkDeadlines, "System.Mass.ModuleElementLedger.Manifest.ParkedWorkDeadlines");

/**
 * The union a parked participant performs when a second event arrives: the manifest fields append cleanly, the
 * key sets deduplicate, and each event is served exactly once. Key survival past the objects' destruction is
 * TObjectKey's own guarantee and is not reproducible in-process, so it is deliberately not asserted here.
 */
struct FManifest_RetainedManifestUnions : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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

		AITEST_TRUE("The first unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		Ledger.OnCompiledInUObjectsRegistered(FName(SuiteModuleName), ECompiledInUObjectsRegisteredStatus::PostCDO);
		AITEST_TRUE("The second unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));

		AITEST_EQUAL("Both events are expected to have been served", Parkings, 2);
		AITEST_EQUAL("The union of two same-package events is expected to hold one package name", Accumulated.UnloadedPackageNames.Num(), 1);
		AITEST_TRUE("The unioned dead-key set is expected to keep answering membership"
			, Accumulated.DeadElementStructs.Contains(TObjectKey<const UScriptStruct>(FTestFragment_Int::StaticStruct())));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_RetainedManifestUnions, "System.Mass.ModuleElementLedger.Manifest.RetainedManifestUnions");

/**
 * The live free-function surface: registration routes through Get() on the process-wide ledger, the handle is
 * current, the applied-notification and unregistration free functions accept it. No broadcast is driven - the
 * live ledger's sweeps belong to the ledger tests - so this pins the registration route, not the sweep.
 */
struct FManifest_LiveSurfaceRegistration : FAITestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterManifestUnloadParticipant(
			[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
			{
				return UE::Mass::EModuleUnloadDisposition::Applied;
			}
			, [](UE::Mass::EModuleUnloadDeadline) {}
			, TEXT("ManifestTestLiveSurface"));
		AITEST_TRUE("The live-surface registration is expected to succeed", Handle.IsValid());
		AITEST_TRUE("The registration is expected to be current on the live ledger", MassLedger::IsParticipantRegistrationCurrent(Handle));
		// safe with nothing parked, by contract
		MassLedger::NotifyParkedWorkApplied(Handle);
		MassLedger::UnregisterUnloadParticipant(Handle);
		AITEST_FALSE("Unregistration is expected to reset the handle", Handle.IsValid());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_LiveSurfaceRegistration, "System.Mass.ModuleElementLedger.Manifest.LiveSurfaceRegistration");

/**
 * Unregistering a parked participant forfeits its deadline: the loss is logged at unregistration, and a later
 * deadline broadcast delivers nothing to it - the liveness re-check's silence, pinned.
 */
struct FManifest_UnregisteredParkedGetsNoDeadline : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

		int32 Deadlines = 0;
		UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterManifestUnloadParticipant(
			[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
			{
				return UE::Mass::EModuleUnloadDisposition::Parked;
			}
			, [&Deadlines](UE::Mass::EModuleUnloadDeadline)
			{
				++Deadlines;
			}
			, TEXT("ManifestTestForfeit"));
		AITEST_TRUE("The registration is expected to succeed", Handle.IsValid());

		AITEST_TRUE("The unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));

		GetTestRunner().AddExpectedMessagePlain(TEXT("is unregistering with parked work"), EAutomationExpectedMessageFlags::Contains, 1);
		Ledger.UnregisterUnloadParticipant(Handle);

		Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
		AITEST_EQUAL("An unregistered participant is expected to receive no deadline", Deadlines, 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_UnregisteredParkedGetsNoDeadline, "System.Mass.ModuleElementLedger.Manifest.UnregisteredParkedGetsNoDeadline");

/**
 * A participant unregistered mid-sweep stays stored until the sweep tail compacts, so storage cannot stand in
 * for liveness: a deadline broadcast arriving inside the same sweep (GC reached from a sweep callback) must not
 * deliver to it - its unregistration already declared the parked work lost.
 */
struct FManifest_MidSweepUnregistrationSuppressesDeadline : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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
		AITEST_TRUE("The parked registration is expected to succeed", ParkedHandle.IsValid());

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

		GetTestRunner().AddExpectedMessagePlain(TEXT("is unregistering with parked work"), EAutomationExpectedMessageFlags::Contains, 1);
		GetTestRunner().AddExpectedMessagePlain(TEXT("was unregistered during the sweep with parked work")
			, EAutomationExpectedMessageFlags::Contains, 1);
		AITEST_TRUE("The unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));
		AITEST_TRUE("The trigger participant is expected to have unregistered the parked one mid-sweep", bUnregisteredMidSweep);
		AITEST_EQUAL("The mid-sweep deadline is expected to deliver nothing to the unregistered participant", ParkedDeadlines, 0);

		// the sweep tail compacted the unregistered entry, so a later deadline delivers nothing either
		Ledger.BroadcastParkedWorkDeadline(UE::Mass::EModuleUnloadDeadline::PreGarbageCollect);
		AITEST_EQUAL("A post-sweep deadline is expected to deliver nothing to the unregistered participant", ParkedDeadlines, 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_MidSweepUnregistrationSuppressesDeadline
	, "System.Mass.ModuleElementLedger.Manifest.MidSweepUnregistrationSuppressesDeadline");

/**
 * The conservative-path manifest: an unload naming a package the ledger never saw registering produces a
 * names-only manifest - empty dead-key sets, completeness false - and IsAffected answers through the name
 * backstop only. The fabricated package is renamed out of /Script and garbage-marked before the test ends.
 */
struct FManifest_ConservativePathManifest : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

		// created after the detached instance's backfill, so this ledger never saw it register
		static int32 UniqueSuffix = 0;
		const FString PackageName = FString::Printf(TEXT("/Script/MassManifestTestUnseen_%d"), UniqueSuffix++);
		UPackage* FakePackage = CreatePackage(*PackageName);
		AITEST_NOT_NULL("The fabricated package is expected to be created", FakePackage);
		ON_SCOPE_EXIT
		{
			const FString RetiredName = FString::Printf(TEXT("/MassManifestRetired%s"), *PackageName.Replace(TEXT("/"), TEXT("_")));
			FakePackage->Rename(*RetiredName, nullptr, REN_NonTransactional | REN_DontCreateRedirectors);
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

		GetTestRunner().AddExpectedMessagePlain(TEXT("never observed registering"), EAutomationExpectedMessageFlags::Contains, 1);
		UPackage* Packages[] = { FakePackage };
		Ledger.OnModulePackagesUnloaded(Packages);

		AITEST_NOT_NULL("The participant is expected to have received the conservative manifest", SeenManifest.Get());
		AITEST_TRUE("The manifest is expected to carry the unseen package's name", SeenManifest->UnloadedPackageNames.Contains(FakePackage->GetFName()));
		AITEST_EQUAL("The dead element set is expected to be empty on the conservative path", SeenManifest->DeadElementStructs.Num(), 0);
		AITEST_EQUAL("The dead system set is expected to be empty on the conservative path", SeenManifest->DeadSystemStructs.Num(), 0);
		AITEST_EQUAL("The dead processor set is expected to be empty on the conservative path", SeenManifest->DeadProcessorClasses.Num(), 0);
		AITEST_EQUAL("The dead extension set is expected to be empty on the conservative path", SeenManifest->DeadExtensionClasses.Num(), 0);
		AITEST_FALSE("The conservative manifest is expected to report incomplete sets", SeenManifest->bAffectedSetsComplete);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_ConservativePathManifest, "System.Mass.ModuleElementLedger.Manifest.ConservativePathManifest");

/** The registration ensure's rejection path: an unbound deadline callback yields an invalid handle. */
struct FManifest_UnboundCallbackRejected : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
		UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

		GetTestRunner().AddExpectedMessagePlain(TEXT("with an unbound callback"), EAutomationExpectedMessageFlags::Contains, 1);
		UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterManifestUnloadParticipant(
			[](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
			{
				return UE::Mass::EModuleUnloadDisposition::Applied;
			}
			, UE::Mass::FManifestUnloadDeadlineFunction()
			, TEXT("ManifestTestUnbound"));
		AITEST_FALSE("A registration with an unbound deadline callback is expected to be rejected", Handle.IsValid());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_UnboundCallbackRejected, "System.Mass.ModuleElementLedger.Manifest.UnboundCallbackRejected");

#if UE_WITH_MASS_TYPE_LEDGER_DEBUG
/**
 * A registration attempted from inside a LedgerRetiring deadline callback is rejected, not revived-then-wiped:
 * Get()'s revival branch refuses while the retirement is in flight, and the husk's retired gate rejects the
 * registration. Needs the process-wide instance (the revival branch is Get()'s), so the swap isolates it.
 */
struct FManifest_RetiringLedgerRejectsRegistration : FManifestTestBase
{
	virtual bool InstantTest() override
	{
		UE::Mass::Test::FInProgressTestScope TestScope;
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
		AITEST_TRUE("The outer registration is expected to succeed", Handle.IsValid());

		AITEST_TRUE("The unload broadcast is expected to run", BroadcastSuiteUnload(Ledger));

		GetTestRunner().AddExpectedMessagePlain(TEXT("while it is retiring"), EAutomationExpectedMessageFlags::Contains, 1);
		GetTestRunner().AddExpectedMessagePlain(TEXT("with a retired ledger"), EAutomationExpectedMessageFlags::Contains, 1);
		UE::Mass::FModuleElementLedger::RetireInstance();

		AITEST_TRUE("The registration from inside the retiring deadline callback is expected to be rejected", bInnerRegistrationRejected);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FManifest_RetiringLedgerRejectsRegistration, "System.Mass.ModuleElementLedger.Manifest.RetiringLedgerRejectsRegistration");
#endif // UE_WITH_MASS_TYPE_LEDGER_DEBUG

} // namespace FMassUnloadManifestTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
