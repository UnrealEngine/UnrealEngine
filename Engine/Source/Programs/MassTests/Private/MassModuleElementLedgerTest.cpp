// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Engine/DeveloperSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Mass/ModuleElementLedger.h"
#include "Mass/ObserverManager.h"
#include "Mass/TypeManager.h"
#include "MassEntitySubsystem.h"
#include "MassSettings.h"
#include "MassSystem.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ModuleElementLedgerImpl.h"
#include "Subsystems/Subsystem.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#include "TestHarness.h"
#include "Tests/EnsureScope.h"

#include <atomic>

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

namespace MassLedger = UE::Mass::ModuleElementLedger;

namespace LedgerTest
{
	constexpr int32 NumStages = static_cast<int32>(UE::Mass::EModuleUnloadStage::MAX);

	// ensure message fragments
	// one ensureMsgf site reports at most once per re-armed scope, so repeat hits get a scope each
	constexpr const TCHAR* UnseenPackageEnsureText = TEXT("never observed registering");
	constexpr const TCHAR* ReentrantBroadcastEnsureText = TEXT("Re-entrant module-unload broadcast");
	constexpr const TCHAR* RetiredLedgerEnsureText = TEXT("with a retired ledger");
	constexpr const TCHAR* InvalidProvenanceEnsureText = TEXT("requires valid provenance");

	// The package that hosts every MassTests type, derived from a type so a module rename cannot leave a stale literal.
	static UPackage* GetSuitePackage()
	{
		return UMassLLTProcessorBase::StaticClass()->GetOutermost();
	}

	static FName GetMassCorePackageName()
	{
		return UMassProcessor::StaticClass()->GetOutermost()->GetFName();
	}

	/**
	 * The live ledger is created on first Get().
	 * The free-function queries go through TryGet and answer false on an instance that does not exist yet,
	 * so tests reading live state create it first.
	 */
	static void EnsureLiveLedgerExists()
	{
		UE::Mass::FModuleElementLedger::Get();
	}

	/**
	 * Premise guard for tests that broadcast a real, still-loaded package on the global removal delegate.
	 * The subsystem-collection watcher drops USubsystems attributed to the package,
	 * and Mass's TypeInvalidation participant dead-marks FMassSystem wrapper structs process-wide and irreversibly,
	 * so a sacrificial package must define neither.
	 * Fails for a null or empty package.
	 */
	static bool IsPackageSafeToBroadcastUnloadFor(UPackage* Package)
	{
		if (Package == nullptr)
		{
			return false;
		}
		bool bSafe = true;
		bool bSawAnyObject = false;
		ForEachObjectWithPackage(Package, [&bSafe, &bSawAnyObject](UObject* Object)
		{
			bSawAnyObject = true;
			if (const UClass* Class = Cast<UClass>(Object))
			{
				bSafe = (Class->IsChildOf(USubsystem::StaticClass()) == false);
			}
			else if (const UScriptStruct* Struct = Cast<UScriptStruct>(Object))
			{
				bSafe = (Struct->IsChildOf(FMassSystem::StaticStruct()) == false);
			}
			return bSafe;
		}, EGetObjectsFlags::None);
		return bSafe && bSawAnyObject;
	}

	/**
	 * Packages with script-style names the ledger never observed registering.
	 * On destruction each is renamed out of /Script and garbage-marked.
	 * BackfillLoadedPackages filters on IsScriptPackage, so a failed rename would leak the name into every later ledger's SeenPackages.
	 */
	struct FFabricatedPackages
	{
		TArray<TWeakObjectPtr<UPackage>> Packages;

		UPackage* Create(const TCHAR* BaseName)
		{
			static int32 UniqueSuffix = 0;
			const FString PackageName = FString::Printf(TEXT("%s_%d"), BaseName, UniqueSuffix++);
			UPackage* Package = CreatePackage(*PackageName);
			Packages.Add(Package);
			return Package;
		}

		~FFabricatedPackages()
		{
			for (const TWeakObjectPtr<UPackage>& WeakPackage : Packages)
			{
				if (UPackage* Package = WeakPackage.Get())
				{
					const FString RetiredName = FString::Printf(TEXT("/MassLedgerRetired%s"), *Package->GetName().Replace(TEXT("/"), TEXT("_")));
					INFO("The fabricated package is expected to be renamed out of /Script");
					CHECK(Package->Rename(*RetiredName, nullptr, REN_NonTransactional | REN_DontCreateRedirectors));
					Package->MarkAsGarbage();
				}
			}
		}
	};

	/**
	 * A loaded script package that defines no Mass types, no USubsystem and no FMassSystem wrapper,
	 * plus a UClass in it to point the tracked-class filter at.
	 * InputCore is always loaded under Engine.
	 * Resolved by name because MassTests does not link InputCore.
	 */
	namespace TrackedBaseClass
	{
		static const TCHAR* const PackagePath = TEXT("/Script/InputCore");

		static FName GetPackageName()
		{
			return FName(PackagePath);
		}

		static UPackage* FindTrackedPackage()
		{
			return FindPackage(nullptr, PackagePath);
		}

		static const UClass* FindTrackedClass()
		{
			return FindObject<UClass>(nullptr, TEXT("/Script/InputCore.InputCoreTypes"));
		}

		/**
		 * Registering a tracked base class on the live ledger is process-global with no matching unregister.
		 * Simulating an unload of its package drops the package record and prunes the class.
		 * @return Whether the package was found, passed the sacrificial-package premise, and the broadcast ran.
		 */
		[[nodiscard]] static bool Reset()
		{
			UPackage* Package = FindTrackedPackage();
			if (Package == nullptr || IsPackageSafeToBroadcastUnloadFor(Package) == false)
			{
				return false;
			}
			UPackage* Packages[] = { Package };
			FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
			return true;
		}
	} // namespace TrackedBaseClass
} // namespace LedgerTest

/**
 * The live ledger has observed every already-loaded script package: Mass modules end up seen and relevant, Mass-free modules seen but not relevant.
 */
TEST_CASE("Mass::ModuleElementLedger::SeenSetAndProvenancePopulation", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();

	const FName MassCorePackageName = LedgerTest::GetMassCorePackageName();
	INFO("MassCore is expected to be in the ledger's seen set");
	CHECK(MassLedger::HasSeenPackage(MassCorePackageName));
	INFO("MassCore defines UMassProcessor subclasses and the element hierarchy structs and is expected to be Mass-relevant");
	CHECK(MassLedger::IsPackageMassRelevant(MassCorePackageName));

	// MassEntity's Mass-relevant types all live in MassCore, so the module is only expected to be observed
	const FName MassEntityPackageName = UMassSettings::StaticClass()->GetOutermost()->GetFName();
	INFO("MassEntity is expected to be in the ledger's seen set");
	CHECK(MassLedger::HasSeenPackage(MassEntityPackageName));

	const FName SuitePackageName = LedgerTest::GetSuitePackage()->GetFName();
	INFO("The test program's package is expected to be in the ledger's seen set");
	CHECK(MassLedger::HasSeenPackage(SuitePackageName));
	INFO("The test program's package defines test processors and fragments and is expected to be Mass-relevant");
	CHECK(MassLedger::IsPackageMassRelevant(SuitePackageName));

	const FName InputCorePackageName(TEXT("/Script/InputCore"));
	INFO("InputCore is expected to be in the ledger's seen set");
	CHECK(MassLedger::HasSeenPackage(InputCorePackageName));
	INFO("InputCore defines no Mass types and is expected to not be Mass-relevant");
	CHECK_FALSE(MassLedger::IsPackageMassRelevant(InputCorePackageName));
}

/** Unloading a package the ledger has seen and that defines no Mass types skips the sweep entirely. */
TEST_CASE("Mass::ModuleElementLedger::EarlyOutOnSeenMassFreePackage", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();

	UPackage* InputCorePackage = FindPackage(nullptr, TEXT("/Script/InputCore"));
	INFO("InputCore's package is expected to be loaded");
	REQUIRE(InputCorePackage != nullptr);
	INFO("The sacrificial package must define no USubsystem and no FMassSystem wrapper");
	REQUIRE(LedgerTest::IsPackageSafeToBroadcastUnloadFor(InputCorePackage));
	INFO("InputCore is expected to be in the ledger's seen set");
	CHECK(MassLedger::HasSeenPackage(InputCorePackage->GetFName()));
	INFO("InputCore is expected to not be Mass-relevant");
	CHECK_FALSE(MassLedger::IsPackageMassRelevant(InputCorePackage->GetFName()));

	int32 InvocationCount = 0;
	UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterUnloadParticipant(
		[&InvocationCount](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++InvocationCount;
		}
		, TEXT("LedgerTestParticipant"));
	INFO("Participant registration is expected to succeed");
	REQUIRE(Handle.IsValid());

	UPackage* Packages[] = { InputCorePackage };
	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);

	MassLedger::UnregisterUnloadParticipant(Handle);

	INFO("The sweep is expected to be skipped for a seen, Mass-free package");
	CHECK(InvocationCount == 0);
}

/**
 * FTypeManager's TypeInvalidation sweep body, driven directly with a names-only context (the conservative shape):
 * registered subsystem types of an unloading package are dropped with their wrapper translations,
 * while a subsystem from a package the event does not name survives.
 * The fixture registers the MassTests subsystems up front.
 */
TEST_CASE_METHOD(FMassLLTFixture, "Mass::ModuleElementLedger::TypeManagerSweepDropsUnloadingSubsystemTypes", "[Mass][ModuleElementLedger]")
{
	REQUIRE(EntityManager);
	const TSharedRef<FMassEntityManager> EntityManagerRef = EntityManager.ToSharedRef();

	// the survivor: registered from a package the unload event does not name, so the sweep must keep it
	UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassEntitySubsystem::StaticClass()
		, UE::Mass::FSystemTypeTraits::Make(UMassEntitySubsystem::StaticClass()));

	UE::Mass::FTypeManager& TypeManager = EntityManager->GetTypeManager();
	const UScriptStruct* WorldWrapper = TypeManager.FindSystemStructForSubsystem(UMassLLTWorldSubsystem::StaticClass());
	INFO("The registered subsystem is expected to resolve to its wrapper");
	CHECK(WorldWrapper == FMassSystem_LLTWorldSubsystem::StaticStruct());
	INFO("The wrapper is expected to translate back to the subsystem class");
	CHECK(TypeManager.FindSubsystemForSystemStruct(FMassSystem_LLTWorldSubsystem::StaticStruct()) == UMassLLTWorldSubsystem::StaticClass());

	// both subsystems below live in the suite package, so a context naming it sweeps both
	// a second, unrelated package name in the event must not widen the effect
	UE::Mass::FModuleUnloadContext Context;
	Context.UnloadedPackageNames.Add(LedgerTest::GetSuitePackage()->GetFName());
	Context.UnloadedPackageNames.Add(FName(TEXT("/Script/MassLedgerTestTypeManagerSweepUnrelated")));
	TypeManager.OnModulePackagesUnloaded(Context);

	INFO("The swept subsystem is expected to no longer resolve to a wrapper");
	CHECK(TypeManager.FindSystemStructForSubsystem(UMassLLTWorldSubsystem::StaticClass()) == nullptr);
	INFO("The swept subsystem's wrapper translation is expected to be gone");
	CHECK(TypeManager.FindSubsystemForSystemStruct(FMassSystem_LLTWorldSubsystem::StaticStruct()) == nullptr);
	INFO("The second subsystem of the same package is expected to be swept too");
	CHECK(TypeManager.FindSystemStructForSubsystem(UMassLLTEngineSubsystem::StaticClass()) == nullptr);
	INFO("A subsystem from a package the event does not name is expected to survive the sweep");
	CHECK(TypeManager.FindSystemStructForSubsystem(UMassEntitySubsystem::StaticClass()) != nullptr);

	// re-registration after a reload-style cycle repopulates cleanly
	UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassLLTWorldSubsystem::StaticClass()
		, UE::Mass::FSystemTypeTraits::Make<UMassLLTWorldSubsystem>());
	INFO("Re-registering after the sweep is expected to restore the wrapper resolution");
	CHECK(TypeManager.FindSystemStructForSubsystem(UMassLLTWorldSubsystem::StaticClass()) == FMassSystem_LLTWorldSubsystem::StaticStruct());
}

/**
 * The targeted shape of the same sweep: complete affected sets remove element entries by key and sweep subsystems through the subsystem partition.
 * Pinned by an element of a named package that is absent from the affected set:
 * it survives the targeted sweep, and a follow-up conservative one removes it.
 */
TEST_CASE_METHOD(FMassLLTFixture, "Mass::ModuleElementLedger::TypeManagerTargetedSweepUsesAffectedSets", "[Mass][ModuleElementLedger]")
{
	REQUIRE(EntityManager);
	const TSharedRef<FMassEntityManager> EntityManagerRef = EntityManager.ToSharedRef();

	// the survivor: registered from a package the unload event does not name, so the sweep must keep it
	UE::Mass::Subsystems::RegisterSubsystemType(EntityManagerRef, UMassEntitySubsystem::StaticClass()
		, UE::Mass::FSystemTypeTraits::Make(UMassEntitySubsystem::StaticClass()));

	UE::Mass::FTypeManager& TypeManager = EntityManager->GetTypeManager();
	TypeManager.RegisterType(FTestSharedFragment_Int::StaticStruct(), UE::Mass::FSharedFragmentTypeTraits::Make<FTestSharedFragment_Int>());
	// the branch pin: absent from the affected set below, so the targeted path must leave it alone
	TypeManager.RegisterType(FTestSharedFragment_Float::StaticStruct(), UE::Mass::FSharedFragmentTypeTraits::Make<FTestSharedFragment_Float>());
	INFO("The element entry is expected to be registered before the sweep");
	REQUIRE(TypeManager.GetTypeInfo(TObjectKey<const UStruct>(FTestSharedFragment_Int::StaticStruct())) != nullptr);
	INFO("The branch-pinning element entry is expected to be registered before the sweep");
	REQUIRE(TypeManager.GetTypeInfo(TObjectKey<const UStruct>(FTestSharedFragment_Float::StaticStruct())) != nullptr);

	// AffectedSystemStructs is deliberately not populated: the targeted branch never reads it
	UE::Mass::FModuleUnloadContext Context;
	Context.UnloadedPackageNames.Add(LedgerTest::GetSuitePackage()->GetFName());
	Context.AffectedElementStructs.Add(FTestSharedFragment_Int::StaticStruct());
	Context.bAffectedSetsComplete = true;
	TypeManager.OnModulePackagesUnloaded(Context);

	INFO("The element entry named by the affected set is expected to be removed by key");
	CHECK(TypeManager.GetTypeInfo(TObjectKey<const UStruct>(FTestSharedFragment_Int::StaticStruct())) == nullptr);
	INFO("An element of a named package but absent from the complete affected set is expected to survive the targeted path");
	CHECK(TypeManager.GetTypeInfo(TObjectKey<const UStruct>(FTestSharedFragment_Float::StaticStruct())) != nullptr);
	INFO("The unloading subsystem is expected to be swept through the subsystem partition");
	CHECK(TypeManager.FindSystemStructForSubsystem(UMassLLTWorldSubsystem::StaticClass()) == nullptr);
	INFO("The swept subsystem's wrapper translation is expected to be gone");
	CHECK(TypeManager.FindSubsystemForSystemStruct(FMassSystem_LLTWorldSubsystem::StaticStruct()) == nullptr);
	INFO("A subsystem from a package the event does not name is expected to survive the targeted sweep");
	CHECK(TypeManager.FindSystemStructForSubsystem(UMassEntitySubsystem::StaticClass()) != nullptr);

	// the same event with incomplete sets takes the conservative scan, which collects what the targeted path forwent
	UE::Mass::FModuleUnloadContext ConservativeContext;
	ConservativeContext.UnloadedPackageNames.Add(LedgerTest::GetSuitePackage()->GetFName());
	TypeManager.OnModulePackagesUnloaded(ConservativeContext);
	INFO("The conservative scan is expected to remove the element the targeted path forwent");
	CHECK(TypeManager.GetTypeInfo(TObjectKey<const UStruct>(FTestSharedFragment_Float::StaticStruct())) == nullptr);
}

/**
 * Unloading a package the ledger never observed registering is a provenance hole:
 * the ledger ensures and runs the full sweep, handing participants the raw package list.
 */
TEST_CASE("Mass::ModuleElementLedger::UnseenPackageRunsFullSweep", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();
	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestNeverRegistered"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);
	INFO("Test package is expected to be unknown to the ledger");
	REQUIRE_FALSE(MassLedger::HasSeenPackage(FakePackage->GetFName()));

	TArray<UE::Mass::EModuleUnloadStage> StagesSeen;
	bool bSawRawPackage = true;
	UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterUnloadParticipant(
		[&StagesSeen, &bSawRawPackage, FakePackage](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext& Context)
		{
			StagesSeen.Add(Stage);
			bSawRawPackage = bSawRawPackage && Context.Packages.Contains(FakePackage);
		}
		, TEXT("LedgerTestParticipant"));
	INFO("Participant registration is expected to succeed");
	REQUIRE(Handle.IsValid());

	{
		// the unseen package trips the conservative-path ensure
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		UPackage* Packages[] = { FakePackage };
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
		INFO("The unseen package is expected to be reported once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	MassLedger::UnregisterUnloadParticipant(Handle);

	INFO("The participant is expected to be invoked once per stage");
	REQUIRE(StagesSeen.Num() == LedgerTest::NumStages);
	for (int32 StageIndex = 0; StageIndex < StagesSeen.Num(); ++StageIndex)
	{
		INFO("Stages are expected to run in declaration order");
		CHECK(static_cast<int32>(StagesSeen[StageIndex]) == StageIndex);
	}
	INFO("Every stage is expected to carry the raw unloaded package list");
	CHECK(bSawRawPackage);
}

/**
 * A module-unload broadcast arriving while a sweep is running is flagged, kept out of the sweep in flight, and deferred rather than dropped:
 * a later flush replays its sweep.
 */
TEST_CASE("Mass::ModuleElementLedger::ReentrantBroadcastDeferred", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();
	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestReentrant"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);

	int32 InvocationCount = 0;
	bool bRebroadcastDone = false;
	UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterUnloadParticipant(
		[&InvocationCount, &bRebroadcastDone, FakePackage](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			++InvocationCount;
			if (Stage == UE::Mass::EModuleUnloadStage::ProcessorSweep && !bRebroadcastDone)
			{
				bRebroadcastDone = true;
				UPackage* InnerPackages[] = { FakePackage };
				FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(InnerPackages);
			}
		}
		, TEXT("LedgerTestParticipant"));
	INFO("Participant registration is expected to succeed");
	REQUIRE(Handle.IsValid());
	// the participant captures locals by reference on the live ledger, and a nested event left latched would replay into a later test's flush,
	// so unregister first, then drain
	ON_SCOPE_EXIT
	{
		MassLedger::UnregisterUnloadParticipant(Handle);
		FEnsureScope ExpectedUnseenPackageEnsure;
		MassLedger::FlushDeferredSweep();
	};

	int32 InvocationsAfterOuterSweep = 0;
	{
		// the outer sweep reports the unseen package
		// the nested broadcast defers before classifying
		FEnsureTally OuterSweepEnsures({ LedgerTest::UnseenPackageEnsureText, LedgerTest::ReentrantBroadcastEnsureText });
		{
			FReArmedEnsureScope ExpectedLedgerEnsures(OuterSweepEnsures.MakeFilter());
			UPackage* Packages[] = { FakePackage };
			FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
			InvocationsAfterOuterSweep = InvocationCount;
		}
		INFO("The outer sweep is expected to report the unseen package once");
		CHECK(OuterSweepEnsures.GetCount(LedgerTest::UnseenPackageEnsureText) == 1);
		INFO("The nested broadcast is expected to be reported as re-entrant once");
		CHECK(OuterSweepEnsures.GetCount(LedgerTest::ReentrantBroadcastEnsureText) == 1);
	}
	{
		// the nested event was latched, not lost: the flush replays its full stage sequence
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		MassLedger::FlushDeferredSweep();
		INFO("The replay is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	INFO("The re-entrant broadcast is expected to have been attempted");
	CHECK(bRebroadcastDone);
	INFO("The nested event is expected to sit the running sweep out, leaving one invocation per stage");
	CHECK(InvocationsAfterOuterSweep == LedgerTest::NumStages);
	INFO("The deferred nested event is expected to replay in full on the next flush");
	CHECK(InvocationCount == 2 * LedgerTest::NumStages);

	MassLedger::FlushDeferredSweep();
	INFO("A flush with nothing deferred is expected to be a no-op");
	CHECK(InvocationCount == 2 * LedgerTest::NumStages);
}

/**
 * Registering a participant while a sweep is running succeeds, contributes nothing to the sweep in flight,
 * and takes part in every stage of the next one.
 */
TEST_CASE("Mass::ModuleElementLedger::RegistrationDuringSweepDeferred", "[Mass][ModuleElementLedger]")
{
	// detached: driven directly, so production participants never see these sweeps
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);
	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestMidSweepRegistration"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);

	int32 MidSweepStageCount = 0;
	UE::Mass::FModuleUnloadParticipantHandle MidSweepHandle;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterUnloadParticipant(
		[&Ledger, &MidSweepStageCount, &MidSweepHandle](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			if (Stage == UE::Mass::EModuleUnloadStage::SafePoint && MidSweepHandle.IsValid() == false)
			{
				MidSweepHandle = Ledger.RegisterUnloadParticipant(
					[&MidSweepStageCount](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
					{
						++MidSweepStageCount;
					}
					, TEXT("LedgerTestMidSweepParticipant"));
			}
		}
		, TEXT("LedgerTestParticipant"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(MidSweepHandle);
		Ledger.UnregisterUnloadParticipant(Handle);
	};

	UPackage* Packages[] = { FakePackage };
	bool bMidSweepHandleValid = false;
	int32 StageCountAfterFirstSweep = 0;
	{
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		Ledger.OnModulePackagesUnloaded(Packages);
		bMidSweepHandleValid = MidSweepHandle.IsValid();
		StageCountAfterFirstSweep = MidSweepStageCount;
		INFO("The first sweep is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}
	{
		// a second broadcast, by which point the deferred registration has been merged in
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		Ledger.OnModulePackagesUnloaded(Packages);
		INFO("The second sweep is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	INFO("Registration during a sweep is expected to yield a valid handle");
	CHECK(bMidSweepHandleValid);
	INFO("The deferred participant is expected to sit the in-flight sweep out");
	CHECK(StageCountAfterFirstSweep == 0);
	INFO("The deferred participant is expected to receive every stage of the next sweep");
	CHECK(MidSweepStageCount == LedgerTest::NumStages);
}

/**
 * Unregistering a participant from inside a sweep takes effect immediately, so it receives no further stages of that sweep,
 * and leaves a compacted participant list afterwards.
 */
TEST_CASE("Mass::ModuleElementLedger::UnregistrationDuringSweepIsImmediate", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);
	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestMidSweepUnregistration"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);

	int32 VictimStageCount = 0;
	UE::Mass::FModuleUnloadParticipantHandle VictimHandle = Ledger.RegisterUnloadParticipant(
		[&VictimStageCount](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++VictimStageCount;
		}
		, TEXT("LedgerTestVictimParticipant"));
	// without this, the at-most-SafePoint assertion below is also satisfied by a victim that never existed
	INFO("Victim registration is expected to succeed");
	REQUIRE(VictimHandle.IsValid());

	// registered second so that, within SafePoint, the victim may or may not have run already
	// either way it must receive nothing from InstanceData onwards
	UE::Mass::FModuleUnloadParticipantHandle KillerHandle = Ledger.RegisterUnloadParticipant(
		[&Ledger, &VictimHandle](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			if (Stage == UE::Mass::EModuleUnloadStage::SafePoint)
			{
				Ledger.UnregisterUnloadParticipant(VictimHandle);
			}
		}
		, TEXT("LedgerTestKillerParticipant"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(KillerHandle);
	};

	UPackage* Packages[] = { FakePackage };
	bool bHandleResetByFirstSweep = false;
	int32 StageCountAfterFirstSweep = 0;
	{
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		Ledger.OnModulePackagesUnloaded(Packages);
		bHandleResetByFirstSweep = (VictimHandle.IsValid() == false);
		StageCountAfterFirstSweep = VictimStageCount;
		INFO("The first sweep is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}
	{
		// the unregistration must have survived the sweep's compaction, so a second broadcast reaches nothing
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		Ledger.OnModulePackagesUnloaded(Packages);
		INFO("The second sweep is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	INFO("Unregistering is expected to have reset the handle");
	CHECK(bHandleResetByFirstSweep);
	INFO("The unregistered participant is expected to have received at most the SafePoint stage");
	CHECK(StageCountAfterFirstSweep <= 1);
	INFO("The unregistered participant is expected to be gone from later sweeps");
	CHECK(VictimStageCount == StageCountAfterFirstSweep);
}

/** With two participants registered, all of them finish stage N before any of them starts stage N+1. */
TEST_CASE("Mass::ModuleElementLedger::StageBarrier", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();
	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestStageBarrier"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);

	using FInvocationRecord = TPair<int32 /*ParticipantIndex*/, UE::Mass::EModuleUnloadStage>;
	TArray<FInvocationRecord> Invocations;

	auto MakeRecordingParticipant = [&Invocations](const int32 ParticipantIndex)
	{
		return [&Invocations, ParticipantIndex](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			Invocations.Emplace(ParticipantIndex, Stage);
		};
	};

	UE::Mass::FModuleUnloadParticipantHandle HandleA = MassLedger::RegisterUnloadParticipant(MakeRecordingParticipant(0), TEXT("LedgerTestParticipantA"));
	UE::Mass::FModuleUnloadParticipantHandle HandleB = MassLedger::RegisterUnloadParticipant(MakeRecordingParticipant(1), TEXT("LedgerTestParticipantB"));
	ON_SCOPE_EXIT
	{
		MassLedger::UnregisterUnloadParticipant(HandleA);
		MassLedger::UnregisterUnloadParticipant(HandleB);
	};
	INFO("Both registrations are expected to succeed");
	REQUIRE((HandleA.IsValid() && HandleB.IsValid()));

	{
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		UPackage* Packages[] = { FakePackage };
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
		INFO("The unseen package is expected to be reported once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	constexpr int32 NumParticipants = 2;
	INFO("Every participant is expected to run once per stage");
	REQUIRE(Invocations.Num() == NumParticipants * LedgerTest::NumStages);

	for (int32 StageIndex = 0; StageIndex < LedgerTest::NumStages; ++StageIndex)
	{
		int32 ParticipantsSeen = 0;
		for (int32 SlotIndex = 0; SlotIndex < NumParticipants; ++SlotIndex)
		{
			const FInvocationRecord& Record = Invocations[StageIndex * NumParticipants + SlotIndex];
			INFO("No participant is expected to start a stage before all participants finished the previous one");
			CHECK(static_cast<int32>(Record.Value) == StageIndex);
			ParticipantsSeen |= 1 << Record.Key;
		}
		INFO("Every participant is expected to run in every stage");
		CHECK(ParticipantsSeen == (1 << NumParticipants) - 1);
	}
}

/**
 * Raw callables must declare their provenance.
 * A valid declaration keeps the owning package relevant until unregistered.
 */
TEST_CASE("Mass::ModuleElementLedger::CallableProvenance", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();

	UE::Mass::FCallableProvenanceHandle InvalidHandle;
	{
		FReArmedEnsureScope ExpectedInvalidProvenanceEnsure(EnsureMessageContains(LedgerTest::InvalidProvenanceEnsureText));
		InvalidHandle = MassLedger::RegisterCallableProvenance(FName());
		INFO("The missing provenance is expected to be reported once");
		CHECK(ExpectedInvalidProvenanceEnsure.GetCount() == 1);
	}
	INFO("Registration without provenance is expected to be rejected");
	CHECK_FALSE(InvalidHandle.IsValid());

	const FName ProvenancePackageName(TEXT("/Script/MassLedgerTestCallableProvenance"));
	INFO("The provenance package is expected to start out not Mass-relevant");
	CHECK_FALSE(MassLedger::IsPackageMassRelevant(ProvenancePackageName));

	UE::Mass::FCallableProvenanceHandle Handle = MassLedger::RegisterCallableProvenance(ProvenancePackageName);
	INFO("Registration with valid provenance is expected to succeed");
	REQUIRE(Handle.IsValid());
	INFO("A live callable registration is expected to make its package Mass-relevant");
	CHECK(MassLedger::IsPackageMassRelevant(ProvenancePackageName));

	MassLedger::UnregisterCallableProvenance(Handle);
	INFO("The handle is expected to be reset by unregistration");
	CHECK_FALSE(Handle.IsValid());
	INFO("The package is expected to lose relevance once its last callable is unregistered");
	CHECK_FALSE(MassLedger::IsPackageMassRelevant(ProvenancePackageName));
}

/**
 * Registering an additional base class attributes its already-loaded hierarchy to the defining packages,
 * making a previously Mass-free package relevant, and is idempotent.
 * Live ledger, undone through TrackedBaseClass::Reset.
 */
TEST_CASE("Mass::ModuleElementLedger::TrackedBaseClassBackfill", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();
	namespace TrackedBaseClass = LedgerTest::TrackedBaseClass;

	// asserted before the registration: Reset() refuses an unsafe package, which would leave the registration behind
	const UClass* TrackedClass = TrackedBaseClass::FindTrackedClass();
	INFO("The tracked base class is expected to be loaded");
	REQUIRE(TrackedClass != nullptr);
	INFO("The sacrificial package must define no USubsystem and no FMassSystem wrapper");
	REQUIRE(LedgerTest::IsPackageSafeToBroadcastUnloadFor(TrackedBaseClass::FindTrackedPackage()));

	const bool bSeenUpFront = MassLedger::HasSeenPackage(TrackedBaseClass::GetPackageName());
	const bool bRelevantUpFront = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	MassLedger::RegisterTrackedBaseClass(TrackedClass);
	const bool bRelevantAfterRegistration = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	// a repeat registration returns early, and the package must not lose its record over it
	MassLedger::RegisterTrackedBaseClass(TrackedClass);
	const bool bRelevantAfterRepeat = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	// reset before the assertions so a failing expectation cannot leak the registration into later tests
	const bool bResetRan = TrackedBaseClass::Reset();
	const bool bRelevantAfterReset = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	INFO("The tracked base class package is expected to be in the ledger's seen set");
	CHECK(bSeenUpFront);
	INFO("The tracked base class package is expected to start out not Mass-relevant");
	CHECK_FALSE(bRelevantUpFront);
	INFO("Registering a tracked base class is expected to make its package Mass-relevant");
	CHECK(bRelevantAfterRegistration);
	INFO("A repeat registration is expected to be a no-op rather than drop the record");
	CHECK(bRelevantAfterRepeat);
	INFO("The reset broadcast is expected to have run on a safe, loaded package");
	CHECK(bResetRan);
	INFO("Unloading the package is expected to drop the record the registration created");
	CHECK_FALSE(bRelevantAfterReset);
}

/**
 * A tracked base class registered while a sweep is in flight is backfilled normally as long as its own package is not the one being unloaded.
 */
TEST_CASE("Mass::ModuleElementLedger::TrackedBaseClassDuringUnrelatedSweep", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();
	namespace TrackedBaseClass = LedgerTest::TrackedBaseClass;

	const UClass* TrackedClass = TrackedBaseClass::FindTrackedClass();
	INFO("The tracked base class is expected to be loaded");
	REQUIRE(TrackedClass != nullptr);
	INFO("The sacrificial package must define no USubsystem and no FMassSystem wrapper");
	REQUIRE(LedgerTest::IsPackageSafeToBroadcastUnloadFor(TrackedBaseClass::FindTrackedPackage()));

	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestTrackedBaseClassSweep"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);

	const bool bRelevantUpFront = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	// an unseen package forces a full sweep, which is when the registration below happens
	bool bRegisteredMidSweep = false;
	UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterUnloadParticipant(
		[&bRegisteredMidSweep, TrackedClass](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			if (Stage == UE::Mass::EModuleUnloadStage::ProcessorSweep && bRegisteredMidSweep == false)
			{
				bRegisteredMidSweep = true;
				MassLedger::RegisterTrackedBaseClass(TrackedClass);
			}
		}
		, TEXT("LedgerTestTrackedBaseClassParticipant"));

	{
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		UPackage* Packages[] = { FakePackage };
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
		INFO("The unseen package is expected to be reported once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	const bool bRelevantAfterSweep = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	MassLedger::UnregisterUnloadParticipant(Handle);
	const bool bResetRan = TrackedBaseClass::Reset();

	INFO("The tracked base class package is expected to start out not Mass-relevant");
	CHECK_FALSE(bRelevantUpFront);
	INFO("The mid-sweep registration is expected to have run");
	CHECK(bRegisteredMidSweep);
	INFO("The reset broadcast is expected to have run on a safe, loaded package");
	CHECK(bResetRan);
	INFO("A package the sweep is not unloading is expected to be backfilled even mid-sweep");
	CHECK(bRelevantAfterSweep);
}

/**
 * A tracked base class whose own package is the one being unloaded must not be recorded:
 * the sweep drops the package's record on the way out, and anything added during the sweep would linger as dead weak pointers.
 */
TEST_CASE("Mass::ModuleElementLedger::TrackedBaseClassDuringOwnSweep", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();
	namespace TrackedBaseClass = LedgerTest::TrackedBaseClass;

	const UClass* TrackedClass = TrackedBaseClass::FindTrackedClass();
	UPackage* TargetPackage = TrackedBaseClass::FindTrackedPackage();
	INFO("The tracked base class is expected to be loaded");
	REQUIRE(TrackedClass != nullptr);
	INFO("The sacrificial package must define no USubsystem and no FMassSystem wrapper");
	REQUIRE(LedgerTest::IsPackageSafeToBroadcastUnloadFor(TargetPackage));

	const bool bRelevantUpFront = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	// the package is seen and Mass-free, so the sweep would early-out before any participant runs
	// a callable registration against it makes it relevant without touching the tracked-class filter
	UE::Mass::FCallableProvenanceHandle ProvenanceHandle = MassLedger::RegisterCallableProvenance(TrackedBaseClass::GetPackageName());

	bool bRegisteredMidSweep = false;
	UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterUnloadParticipant(
		[&bRegisteredMidSweep, TrackedClass](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			if (Stage == UE::Mass::EModuleUnloadStage::ProcessorSweep && bRegisteredMidSweep == false)
			{
				bRegisteredMidSweep = true;
				MassLedger::RegisterTrackedBaseClass(TrackedClass);
			}
		}
		, TEXT("LedgerTestTrackedBaseClassOwnSweepParticipant"));

	UPackage* Packages[] = { TargetPackage };
	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);

	// the sweep dropped the package's record, callable registration included,
	// so only a mid-sweep tracked-class backfill could still make the package relevant
	const bool bRelevantAfterSweep = MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName());

	MassLedger::UnregisterUnloadParticipant(Handle);
	MassLedger::UnregisterCallableProvenance(ProvenanceHandle);
	// a recorded mid-sweep registration would keep the package relevant for every later case
	if (MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName()))
	{
		(void)TrackedBaseClass::Reset();
	}

	INFO("The tracked base class package is expected to start out not Mass-relevant");
	CHECK_FALSE(bRelevantUpFront);
	INFO("The mid-sweep registration is expected to have run");
	CHECK(bRegisteredMidSweep);
	INFO("A package the sweep is unloading is expected not to be recorded mid-sweep");
	CHECK_FALSE(bRelevantAfterSweep);
}

/** A live callable-provenance registration makes an otherwise Mass-free package's unload run the sweep instead of skipping it. */
TEST_CASE("Mass::ModuleElementLedger::CallableProvenanceForcesSweep", "[Mass][ModuleElementLedger]")
{
	// detached: the "unload" of a live, not-actually-unloading package must not reach production participants
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	UPackage* InputCorePackage = FindPackage(nullptr, TEXT("/Script/InputCore"));
	INFO("InputCore's package is expected to be loaded");
	REQUIRE(InputCorePackage != nullptr);
	INFO("InputCore is expected to start out not Mass-relevant");
	CHECK_FALSE(Ledger.IsPackageMassRelevant(InputCorePackage->GetFName()));

	UE::Mass::FCallableProvenanceHandle ProvenanceHandle = Ledger.RegisterCallableProvenance(InputCorePackage->GetFName());
	INFO("Callable registration is expected to succeed");
	REQUIRE(ProvenanceHandle.IsValid());

	int32 InvocationCount = 0;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterUnloadParticipant(
		[&InvocationCount](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++InvocationCount;
		}
		, TEXT("LedgerTestParticipant"));

	UPackage* Packages[] = { InputCorePackage };
	Ledger.OnModulePackagesUnloaded(Packages);

	Ledger.UnregisterUnloadParticipant(Handle);
	// the sweep dropped the package's record, callable registration included
	// unregistering the stale handle is expected to be a harmless no-op that still resets it
	Ledger.UnregisterCallableProvenance(ProvenanceHandle);

	INFO("A live callable registration is expected to make the package's unload sweep run");
	CHECK(InvocationCount == LedgerTest::NumStages);
	INFO("The package is expected to be Mass-free again once the sweep dropped its record");
	CHECK_FALSE(Ledger.IsPackageMassRelevant(InputCorePackage->GetFName()));
	INFO("Unregistering after the sweep is expected to still reset the handle");
	CHECK_FALSE(ProvenanceHandle.IsValid());
}

/**
 * Subclasses of a tracked base class arriving through the registration delegate after the base was registered are attributed to their packages.
 * UDeveloperSettings lives in a different package than UMassSettings,
 * so the sweep that drops the subclass package's record leaves the base in the filter,
 * and re-registering the package exercises the delegate pickup in isolation.
 */
TEST_CASE("Mass::ModuleElementLedger::TrackedBaseClassDelegatePickup", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	// keyed off UMassSettings' package
	// the premise is only that the package defines no processors or element structs
	UPackage* SubclassPackage = UMassSettings::StaticClass()->GetPackage();
	const FName SubclassPackageName = SubclassPackage->GetFName();
	const FName SubclassModuleName(*FPackageName::GetShortName(SubclassPackageName));
	INFO("The subclass package is expected to start out not Mass-relevant");
	REQUIRE_FALSE(Ledger.IsPackageMassRelevant(SubclassPackageName));

	// backfill path: registering the base attributes the already-loaded subclass
	Ledger.RegisterTrackedBaseClass(UDeveloperSettings::StaticClass());
	INFO("Registering the tracked base is expected to attribute already-loaded subclasses");
	CHECK(Ledger.IsPackageMassRelevant(SubclassPackageName));

	// drop the package's record via an unload
	// the base survives in the filter, its package is not unloading
	UPackage* Packages[] = { SubclassPackage };
	Ledger.OnModulePackagesUnloaded(Packages);
	INFO("The sweep is expected to have dropped the package's record");
	CHECK_FALSE(Ledger.IsPackageMassRelevant(SubclassPackageName));

	// SkippedCDO deliberately: the terminal status preemptive-CDO-disabled configurations broadcast
	Ledger.OnCompiledInUObjectsRegistered(SubclassModuleName, ECompiledInUObjectsRegisteredStatus::SkippedCDO);
	INFO("A module registering after the base was tracked is expected to have its subclasses attributed");
	CHECK(Ledger.IsPackageMassRelevant(SubclassPackageName));

	// a module with no script package at all stays "seen with no record" rather than erroring
	Ledger.OnCompiledInUObjectsRegistered(TEXT("MassLedgerTestNoSuchModule"), ECompiledInUObjectsRegisteredStatus::PostCDO);
	INFO("A module with no UObjects is expected to end up seen");
	CHECK(Ledger.HasSeenPackage(TEXT("/Script/MassLedgerTestNoSuchModule")));
	INFO("A module with no UObjects is expected to end up not relevant");
	CHECK_FALSE(Ledger.IsPackageMassRelevant(TEXT("/Script/MassLedgerTestNoSuchModule")));
}

/**
 * Retirement clears all state and rejects registration.
 * Revival rebuilds provenance by re-running the backfill and accepts registrations again.
 * A global broadcast does not reach a detached instance.
 */
TEST_CASE("Mass::ModuleElementLedger::RetireRevive", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);
	LedgerTest::FFabricatedPackages Fabricated;

	const FName MassCorePackageName = LedgerTest::GetMassCorePackageName();
	INFO("A fresh detached ledger is expected to have backfilled provenance");
	CHECK(Ledger.IsPackageMassRelevant(MassCorePackageName));

	int32 PreRetireInvocations = 0;
	UE::Mass::FModuleUnloadParticipantHandle PreRetireHandle = Ledger.RegisterUnloadParticipant(
		[&PreRetireInvocations](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++PreRetireInvocations;
		}
		, TEXT("LedgerTestPreRetireParticipant"));
	INFO("Registration before retirement is expected to succeed");
	REQUIRE(PreRetireHandle.IsValid());

	Ledger.Retire();
	INFO("The ledger is expected to report itself retired");
	CHECK(Ledger.IsRetired());
	INFO("A retired ledger is expected to have forgotten its provenance");
	CHECK_FALSE(Ledger.HasSeenPackage(MassCorePackageName));

	UE::Mass::FModuleUnloadParticipantHandle RejectedHandle;
	{
		FReArmedEnsureScope ExpectedRetiredLedgerEnsure(EnsureMessageContains(LedgerTest::RetiredLedgerEnsureText));
		RejectedHandle = Ledger.RegisterUnloadParticipant(
			[](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&) {}
			, TEXT("LedgerTestRejectedParticipant"));
		INFO("The retired-ledger registration is expected to be reported once");
		CHECK(ExpectedRetiredLedgerEnsure.GetCount() == 1);
	}
	INFO("Registration into a retired ledger is expected to be rejected");
	CHECK_FALSE(RejectedHandle.IsValid());

	Ledger.Initialize();
	INFO("A revived ledger is expected to no longer report itself retired");
	CHECK_FALSE(Ledger.IsRetired());
	INFO("Revival is expected to rebuild provenance via the backfill");
	CHECK(Ledger.IsPackageMassRelevant(MassCorePackageName));

	int32 PostReviveInvocations = 0;
	UE::Mass::FModuleUnloadParticipantHandle PostReviveHandle = Ledger.RegisterUnloadParticipant(
		[&PostReviveInvocations](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++PostReviveInvocations;
		}
		, TEXT("LedgerTestPostReviveParticipant"));
	INFO("Registration after revival is expected to succeed");
	REQUIRE(PostReviveHandle.IsValid());
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(PostReviveHandle);
	};

	// created after the revival on purpose: Initialize()'s backfill enumerates every script package
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestRetireRevive"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);
	{
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		// a null entry is a supported input, which must be skipped rather than crash or affect classification
		UPackage* Packages[] = { nullptr, FakePackage };
		Ledger.OnModulePackagesUnloaded(Packages);
		INFO("The unseen package is expected to be reported once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	INFO("A participant registered before retirement is expected to stay forgotten after revival");
	CHECK(PreRetireInvocations == 0);
	INFO("A participant registered after revival is expected to be driven");
	CHECK(PostReviveInvocations == LedgerTest::NumStages);

	// a detached instance is not subscribed, so a real global broadcast must not reach it
	// InputCore is seen and Mass-free process-wide, so the live ledger skips it ensure-free
	UPackage* InputCorePackage = FindPackage(nullptr, TEXT("/Script/InputCore"));
	INFO("InputCore's package is expected to be loaded");
	REQUIRE(InputCorePackage != nullptr);
	INFO("The sacrificial package must define no USubsystem and no FMassSystem wrapper");
	REQUIRE(LedgerTest::IsPackageSafeToBroadcastUnloadFor(InputCorePackage));
	UPackage* GlobalPackages[] = { InputCorePackage };
	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(GlobalPackages);
	INFO("A global broadcast is expected not to reach a detached instance");
	CHECK(PostReviveInvocations == LedgerTest::NumStages);
}

/**
 * The participant handle's generation stamp: registration stamps the issuing instance's generation, retirement re-draws it,
 * and generations are process-globally unique, so a handle is current only on the instance that issued it.
 */
TEST_CASE("Mass::ModuleElementLedger::ParticipantHandleGenerations", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterUnloadParticipant(
		[](UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&) {}, TEXT("LedgerTestGenerationProbe"));
	INFO("A fresh registration is expected to be current");
	CHECK(Ledger.IsParticipantRegistrationCurrent(Handle));

	UE::Mass::FModuleElementLedger OtherLedger(UE::Mass::FModuleElementLedger::EMode::Detached);
	INFO("A handle is expected to be current only on the instance that issued it");
	CHECK_FALSE(OtherLedger.IsParticipantRegistrationCurrent(Handle));

	Ledger.Retire();
	// IsValid alone cannot see a retirement, so a holder deciding whether to re-register must ask IsParticipantRegistrationCurrent
	INFO("Retirement is expected to leave the handle looking valid - staleness is the ledger's answer, not the handle's");
	CHECK(Handle.IsValid());
	INFO("Retirement is expected to make the registration stale");
	CHECK_FALSE(Ledger.IsParticipantRegistrationCurrent(Handle));

	Ledger.Initialize();
	INFO("Revival is expected to keep the pre-retirement handle stale");
	CHECK_FALSE(Ledger.IsParticipantRegistrationCurrent(Handle));

	Handle.Reset();
	Handle = Ledger.RegisterUnloadParticipant(
		[](UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&) {}, TEXT("LedgerTestGenerationProbe"));
	INFO("A post-revival registration is expected to be current");
	CHECK(Ledger.IsParticipantRegistrationCurrent(Handle));

	Ledger.UnregisterUnloadParticipant(Handle);
}

/**
 * The affected sets a broadcast-built context carries, read through a participant:
 * the unloading packages' recorded element structs, system wrapper structs and tracked-extension classes land in their sets,
 * the completeness flag is set, and both IsAffected overloads answer for set members.
 */
TEST_CASE("Mass::ModuleElementLedger::ContextCarriesAffectedSets", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	const UClass* TrackedClass = LedgerTest::TrackedBaseClass::FindTrackedClass();
	UPackage* TrackedPackage = LedgerTest::TrackedBaseClass::FindTrackedPackage();
	INFO("The tracked base class is expected to be loaded");
	REQUIRE(TrackedClass != nullptr);
	INFO("The tracked base class's package is expected to be loaded");
	REQUIRE(TrackedPackage != nullptr);
	Ledger.RegisterTrackedBaseClass(TrackedClass);

	bool bSawElementStruct = false;
	bool bSawSystemStruct = false;
	bool bSawExtensionClass = false;
	bool bComplete = false;
	bool bStructAffected = false;
	bool bClassAffected = false;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterUnloadParticipant(
		[&bSawElementStruct, &bSawSystemStruct, &bSawExtensionClass, &bComplete, &bStructAffected, &bClassAffected, TrackedClass]
			(const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext& Context)
		{
			if (Stage != UE::Mass::EModuleUnloadStage::SafePoint)
			{
				return;
			}
			bSawElementStruct = Context.AffectedElementStructs.Contains(FTestFragment_Int::StaticStruct());
			bSawSystemStruct = Context.AffectedSystemStructs.Contains(FMassSystem_LLTWorldSubsystem::StaticStruct());
			bSawExtensionClass = Context.AffectedExtensionClasses.Contains(TrackedClass);
			bComplete = Context.bAffectedSetsComplete;
			bStructAffected = Context.IsAffected(FTestFragment_Int::StaticStruct());
			bClassAffected = Context.IsAffected(TrackedClass);
		}
		, TEXT("LedgerTestContextSetsProbe"));
	INFO("The probe registration is expected to succeed");
	REQUIRE(Handle.IsValid());
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(Handle);
	};

	// one event naming both packages: the Mass types come from the suite package, the tracked-extension hierarchy from the tracked base class's
	UPackage* Packages[] = { LedgerTest::GetSuitePackage(), TrackedPackage };
	Ledger.OnModulePackagesUnloaded(Packages);

	INFO("The recorded element struct is expected to land in AffectedElementStructs");
	CHECK(bSawElementStruct);
	INFO("The recorded system wrapper struct is expected to land in AffectedSystemStructs");
	CHECK(bSawSystemStruct);
	INFO("The tracked base class is expected to land in AffectedExtensionClasses");
	CHECK(bSawExtensionClass);
	INFO("Both packages were seen by the backfill, so the sets are expected to be complete");
	CHECK(bComplete);
	INFO("IsAffected is expected to answer for a set-member struct");
	CHECK(bStructAffected);
	INFO("IsAffected is expected to answer for a set-member class");
	CHECK(bClassAffected);
}

/**
 * The ledger's own package arriving in a nested unload broadcast is not lost:
 * the nested call cannot retire the ledger under the running sweep, so the signal is deferred to the owning sweep and honoured on its exit.
 */
TEST_CASE("Mass::ModuleElementLedger::NestedSelfUnloadRetires", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);
	LedgerTest::FFabricatedPackages Fabricated;

	UPackage* MassCorePackage = UMassProcessor::StaticClass()->GetOutermost();
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestNestedSelfUnload"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);

	int32 StagesAfterNestedBroadcast = 0;
	bool bNestedBroadcastDone = false;
	bool bSweepingObservedInCallback = false;
	UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterUnloadParticipant(
		[&Ledger, &bNestedBroadcastDone, &StagesAfterNestedBroadcast, &bSweepingObservedInCallback, MassCorePackage]
			(const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			if (Stage == UE::Mass::EModuleUnloadStage::SafePoint && !bNestedBroadcastDone)
			{
				bNestedBroadcastDone = true;
				bSweepingObservedInCallback = Ledger.IsSweeping();
				UPackage* NestedPackages[] = { MassCorePackage };
				Ledger.OnModulePackagesUnloaded(NestedPackages);
			}
			else if (bNestedBroadcastDone)
			{
				++StagesAfterNestedBroadcast;
			}
		}
		, TEXT("LedgerTestNestingParticipant"));
	INFO("Participant registration is expected to succeed");
	REQUIRE(Handle.IsValid());

	{
		// the unseen-package and re-entrancy ensures, and the retirement's lost-latch warning for the nested event
		FEnsureTally LedgerEnsures({ LedgerTest::UnseenPackageEnsureText, LedgerTest::ReentrantBroadcastEnsureText });
		{
			FReArmedEnsureScope ExpectedLedgerEnsures(LedgerEnsures.MakeFilter());
			FExpectMassWarnings ExpectedLostLatchWarning;
			UPackage* Packages[] = { FakePackage };
			Ledger.OnModulePackagesUnloaded(Packages);
		}
		INFO("The unseen package is expected to be reported once");
		CHECK(LedgerEnsures.GetCount(LedgerTest::UnseenPackageEnsureText) == 1);
		INFO("The nested broadcast is expected to be reported as re-entrant once");
		CHECK(LedgerEnsures.GetCount(LedgerTest::ReentrantBroadcastEnsureText) == 1);
	}

	INFO("The nested broadcast is expected to have run");
	CHECK(bNestedBroadcastDone);
	INFO("The ledger is expected to report sweeping from inside a participant callback");
	CHECK(bSweepingObservedInCallback);
	INFO("The outer sweep is expected to finish all its stages before the deferred retirement");
	CHECK(StagesAfterNestedBroadcast == LedgerTest::NumStages - 1);
	INFO("The deferred self-unload is expected to have retired the ledger on the owning sweep's exit");
	CHECK(Ledger.IsRetired());
}

/**
 * Off-game-thread registration, unregistration and queries racing repeated sweeps.
 * Non-deterministic by nature: the assertions are on final-state coherence.
 * The value is exercising PendingParticipants diversion and the callback lock under real contention.
 * Sweeps stay on the game thread per contract.
 */
TEST_CASE("Mass::ModuleElementLedger::ConcurrentRegistrationStress", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);
	LedgerTest::FFabricatedPackages Fabricated;

	// observed registering, so sweeps are ensure-free
	// a fresh callable registration per sweep keeps it relevant
	UPackage* StressPackage = Fabricated.Create(TEXT("/Script/MassLedgerTestStress"));
	INFO("Test package is expected to be created");
	REQUIRE(StressPackage != nullptr);
	Ledger.OnCompiledInUObjectsRegistered(FPackageName::GetShortFName(StressPackage->GetFName()), ECompiledInUObjectsRegisteredStatus::PostCDO);
	INFO("The stress package is expected to be seen");
	REQUIRE(Ledger.HasSeenPackage(StressPackage->GetFName()));

	std::atomic<int32> WorkerInvocations = 0;
	std::atomic<bool> bStop = false;
	const FName MassCorePackageName = LedgerTest::GetMassCorePackageName();

	constexpr int32 NumWorkers = 4;
	TArray<TFuture<void>> Workers;
	for (int32 WorkerIndex = 0; WorkerIndex < NumWorkers; ++WorkerIndex)
	{
		Workers.Add(Async(EAsyncExecution::Thread, [&Ledger, &WorkerInvocations, &bStop, MassCorePackageName]()
		{
			while (!bStop.load(std::memory_order_relaxed))
			{
				UE::Mass::FModuleUnloadParticipantHandle Handle = Ledger.RegisterUnloadParticipant(
					[&WorkerInvocations](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
					{
						WorkerInvocations.fetch_add(1, std::memory_order_relaxed);
					}
					, TEXT("LedgerTestStressParticipant"));
				Ledger.HasSeenPackage(MassCorePackageName);
				Ledger.UnregisterUnloadParticipant(Handle);
			}
		}));
	}

	UPackage* Packages[] = { StressPackage };
	constexpr int32 NumSweeps = 50;
	for (int32 SweepIndex = 0; SweepIndex < NumSweeps; ++SweepIndex)
	{
		UE::Mass::FCallableProvenanceHandle ProvenanceHandle = Ledger.RegisterCallableProvenance(StressPackage->GetFName());
		Ledger.OnModulePackagesUnloaded(Packages);
		Ledger.UnregisterCallableProvenance(ProvenanceHandle);
	}

	bStop.store(true, std::memory_order_relaxed);
	for (TFuture<void>& Worker : Workers)
	{
		Worker.Wait();
	}

	// coherence, not counts: every worker participant unregistered itself, so a final sweep drives only the probe
	int32 ProbeInvocations = 0;
	UE::Mass::FModuleUnloadParticipantHandle ProbeHandle = Ledger.RegisterUnloadParticipant(
		[&ProbeInvocations](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++ProbeInvocations;
		}
		, TEXT("LedgerTestStressProbe"));
	UE::Mass::FCallableProvenanceHandle FinalProvenance = Ledger.RegisterCallableProvenance(StressPackage->GetFName());
	const int32 WorkerInvocationsBeforeFinalSweep = WorkerInvocations.load();
	Ledger.OnModulePackagesUnloaded(Packages);

	INFO("After every worker unregistered, a sweep is expected to drive only the probe participant");
	CHECK(ProbeInvocations == LedgerTest::NumStages);
	INFO("No worker participant is expected to survive its own unregistration");
	CHECK(WorkerInvocations.load() == WorkerInvocationsBeforeFinalSweep);

	Ledger.UnregisterUnloadParticipant(ProbeHandle);
	Ledger.UnregisterCallableProvenance(FinalProvenance);
}

/**
 * The unregistration contract's blocking half:
 * an off-thread unregistration arriving while the sweep is inside a participant callback blocks until that callback returns.
 * The callback observes the worker still blocked 100 ms after it attempted the unregistration,
 * so the timing assertion only fails in the direction of a broken contract.
 */
TEST_CASE("Mass::ModuleElementLedger::UnregistrationBlocksOnExecutingCallback", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);
	LedgerTest::FFabricatedPackages Fabricated;

	std::atomic<bool> bInCallback = false;
	std::atomic<bool> bWorkerTried = false;
	std::atomic<bool> bWorkerDone = false;
	bool bWorkerWasBlocked = false;

	// the lock is not fair, so while the worker is blocked the sweep may still win the next stage's acquisition and drive the victim again
	// the contract is only that no stage runs after the unregistration returns
	bool bVictimRanAfterUnregisterReturned = false;
	UE::Mass::FModuleUnloadParticipantHandle VictimHandle = Ledger.RegisterUnloadParticipant(
		[&bVictimRanAfterUnregisterReturned, &bWorkerDone](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			bVictimRanAfterUnregisterReturned |= bWorkerDone.load();
		}
		, TEXT("LedgerTestVictimParticipant"));

	UE::Mass::FModuleUnloadParticipantHandle BlockerHandle = Ledger.RegisterUnloadParticipant(
		[&bInCallback, &bWorkerTried, &bWorkerDone, &bWorkerWasBlocked](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			if (Stage != UE::Mass::EModuleUnloadStage::SafePoint)
			{
				return;
			}
			bInCallback.store(true);
			// deliberately violates the "a participant callback must not block waiting on another thread" contract,
			// the only way to observe the blocking from inside
			// the 5 s bound keeps a scheduling stall from hanging the run
			const double WaitStart = FPlatformTime::Seconds();
			while (!bWorkerTried.load() && FPlatformTime::Seconds() - WaitStart < 5.0)
			{
				FPlatformProcess::Sleep(0.001f);
			}
			FPlatformProcess::Sleep(0.1f);
			bWorkerWasBlocked = bWorkerTried.load() && !bWorkerDone.load();
		}
		, TEXT("LedgerTestBlockerParticipant"));
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(BlockerHandle);
	};

	std::atomic<bool> bWorkerStarted = false;
	TFuture<void> Worker = Async(EAsyncExecution::Thread, [&Ledger, &bWorkerStarted, &bInCallback, &bWorkerTried, &bWorkerDone, &VictimHandle]()
	{
		bWorkerStarted.store(true);
		const double WaitStart = FPlatformTime::Seconds();
		while (!bInCallback.load() && FPlatformTime::Seconds() - WaitStart < 5.0)
		{
			FPlatformProcess::Sleep(0.001f);
		}
		bWorkerTried.store(true);
		Ledger.UnregisterUnloadParticipant(VictimHandle);
		bWorkerDone.store(true);
	});

	// take thread-launch latency out of the callback's bounded wait
	const double LaunchWaitStart = FPlatformTime::Seconds();
	while (!bWorkerStarted.load() && FPlatformTime::Seconds() - LaunchWaitStart < 5.0)
	{
		FPlatformProcess::Sleep(0.001f);
	}

	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestUnregisterBlock"));
#if UE_WITH_MASS_TYPE_LEDGER_DEBUG
	const int32 ContendedCountBefore = Ledger.DebugUnregisterContendedCount.load();
#endif
	{
		// the unseen-package ensure, and under UE_WITH_MASS_TYPE_LEDGER_DEBUG the watchdog Warning for the blocker's deliberate overrun
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		FExpectMassWarnings ExpectedWatchdogWarning;
		UPackage* Packages[] = { FakePackage };
		Ledger.OnModulePackagesUnloaded(Packages);
		INFO("The unseen package is expected to be reported once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	Worker.Wait();

	// asserted separately so a starved worker thread names itself instead of accusing the lock
	INFO("The worker is expected to have attempted the unregistration within the callback's wait budget");
	CHECK(bWorkerTried.load());
	INFO("The worker's unregistration is expected to have been blocked while the callback executed");
	CHECK(bWorkerWasBlocked);
#if UE_WITH_MASS_TYPE_LEDGER_DEBUG
	// the timing flag can pass vacuously when the worker is descheduled between its store and the lock acquisition
	// the contention probe only counts an unregistration that actually found the callback lock held
	INFO("The ledger is expected to have recorded the unregistration as contended");
	CHECK(Ledger.DebugUnregisterContendedCount.load() > ContendedCountBefore);
#endif
	INFO("The worker's unregistration is expected to have completed once the sweep released the lock");
	CHECK(bWorkerDone.load());
	INFO("The unregistered handle is expected to be reset");
	CHECK_FALSE(VictimHandle.IsValid());
	INFO("The victim must not receive a stage after the unregistration returned");
	CHECK_FALSE(bVictimRanAfterUnregisterReturned);
}

/**
 * SafePoint deferral at the ledger level: a participant vetoing at SafePoint stops the whole event,
 * and FlushDeferredSweep replays the full stage sequence once the veto is lifted.
 * A re-vetoed replay stays deferred.
 * A flush with nothing latched is a no-op.
 */
TEST_CASE("Mass::ModuleElementLedger::SafePointDeferralAndFlush", "[Mass][ModuleElementLedger]")
{
	LedgerTest::EnsureLiveLedgerExists();
	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestLedgerDeferral"));
	INFO("Test package is expected to be created");
	REQUIRE(FakePackage != nullptr);

	bool bVeto = true;
	TArray<UE::Mass::EModuleUnloadStage> StagesSeen;
	UE::Mass::FModuleUnloadParticipantHandle Handle = MassLedger::RegisterUnloadParticipant(
		[&bVeto, &StagesSeen](const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext& Context)
		{
			StagesSeen.Add(Stage);
			if (Stage == UE::Mass::EModuleUnloadStage::SafePoint && bVeto)
			{
				Context.RequestSweepDeferral();
			}
		}, TEXT("LedgerTestVetoingParticipant"));
	INFO("Participant registration is expected to succeed");
	REQUIRE(Handle.IsValid());
	// a latched veto left on the live ledger would replay into a later test's flush
	ON_SCOPE_EXIT
	{
		MassLedger::UnregisterUnloadParticipant(Handle);
		bVeto = false;
		FEnsureScope ExpectedUnseenPackageEnsure;
		MassLedger::FlushDeferredSweep();
	};

	TArray<UE::Mass::EModuleUnloadStage> StagesOfVetoedEvent;
	int32 StagesAfterRevetoedReplay = 0;
	// the unseen-package classification runs once per sweep attempt
	{
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		UPackage* Packages[] = { FakePackage };
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
		StagesOfVetoedEvent = StagesSeen;
		INFO("The vetoed sweep is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}
	{
		// a replay that is vetoed again stays deferred
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		MassLedger::FlushDeferredSweep();
		StagesAfterRevetoedReplay = StagesSeen.Num();
		INFO("The re-vetoed replay is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}
	{
		bVeto = false;
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		MassLedger::FlushDeferredSweep();
		INFO("The completed replay is expected to report the unseen package once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 1);
	}

	INFO("A vetoed event is expected to stop after SafePoint");
	REQUIRE(StagesOfVetoedEvent.Num() == 1);
	INFO("The one stage that ran is expected to be SafePoint");
	CHECK(static_cast<int32>(StagesOfVetoedEvent.Last()) == static_cast<int32>(UE::Mass::EModuleUnloadStage::SafePoint));
	INFO("A re-vetoed replay is expected to stop after SafePoint again");
	CHECK(StagesAfterRevetoedReplay == 2);
	INFO("The lifted veto is expected to let the full stage sequence run");
	REQUIRE(StagesSeen.Num() == 2 + LedgerTest::NumStages);
	for (int32 StageIndex = 0; StageIndex < LedgerTest::NumStages; ++StageIndex)
	{
		INFO("The replay is expected to run the stages in order");
		CHECK(static_cast<int32>(StagesSeen[2 + StageIndex]) == StageIndex);
	}

	// the successful replay consumed the latch
	MassLedger::FlushDeferredSweep();
	INFO("A flush with nothing deferred is expected to be a no-op");
	CHECK(StagesSeen.Num() == 2 + LedgerTest::NumStages);
}

/**
 * The phase coordinator's SafePoint veto end to end: an initialized coordinator vetoes an unload broadcast arriving while a phase is in flight,
 * and the phase boundary's implicit FlushDeferredSweep replays the full sequence with the accumulated packages before TriggerPhase returns.
 * The broadcasts fire from an OnPhaseStart callback, the way mid-phase state occurs in production.
 */
TEST_CASE_METHOD(FMassLLTFixture, "Mass::ModuleElementLedger::PhaseCoordinatorSafePointDefersMidPhaseUnload", "[Mass][ModuleElementLedger]")
{
	REQUIRE(EntityManager);
	LedgerTest::FFabricatedPackages Fabricated;
	UPackage* FakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestSafePointDeferral"));
	UPackage* SecondFakePackage = Fabricated.Create(TEXT("/Script/MassLedgerTestSafePointDeferralSecond"));
	INFO("Test packages are expected to be created");
	REQUIRE((FakePackage != nullptr && SecondFakePackage != nullptr));

	int32 NumStagesSeen = 0;
	bool bReplaySawBothPackages = false;
	UE::Mass::FModuleUnloadParticipantHandle ProbeHandle = MassLedger::RegisterUnloadParticipant(
		[&NumStagesSeen, &bReplaySawBothPackages, FakePackage, SecondFakePackage]
			(const UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext& Context)
		{
			++NumStagesSeen;
			if (Stage == UE::Mass::EModuleUnloadStage::InstanceData)
			{
				bReplaySawBothPackages = Context.IsUnloading(FakePackage->GetFName()) && Context.IsUnloading(SecondFakePackage->GetFName());
			}
		}, TEXT("LedgerTestDeferralProbe"));
	INFO("Probe registration is expected to succeed");
	REQUIRE(ProbeHandle.IsValid());

	FMassLLTProcessingPhaseManager PhaseManager;
	// before PhaseManager's destructor: the probe captures locals by reference on the live ledger,
	// and the coordinator's Deinitialize drains a latched veto while there is still a quiescent coordinator to replay it
	ON_SCOPE_EXIT
	{
		MassLedger::UnregisterUnloadParticipant(ProbeHandle);
		FEnsureScope ExpectedUnseenPackageEnsure;
		PhaseManager.Deinitialize();
	};
	// one config per phase: the prune loop ensures on a config index per EMassProcessingPhase entry
	TArray<FMassProcessingPhaseConfig> PhaseConfigs;
	PhaseConfigs.AddDefaulted(static_cast<int32>(EMassProcessingPhase::MAX));
	PhaseManager.Initialize(*GetTransientPackageAsObject(), PhaseConfigs);
	PhaseManager.Start(EntityManager);

	// OnPhaseStartInternal sets CurrentPhaseIndex before the OnPhaseStart broadcast,
	// so the SafePoint veto window is open here and must stop each event for every participant, this probe included
	int32 NumStagesSeenMidPhase = -1;
	int32 NumStagesSeenAfterSecondEvent = -1;
	PhaseManager.GetOnPhaseStart(EMassProcessingPhase::PrePhysics).AddLambda(
		[&NumStagesSeen, &NumStagesSeenMidPhase, &NumStagesSeenAfterSecondEvent, FakePackage, SecondFakePackage](const float)
		{
			UPackage* Packages[] = { FakePackage };
			FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
			NumStagesSeenMidPhase = NumStagesSeen;

			// a second broadcast while still mid-phase accumulates instead of losing either event
			// re-armed so the unseen-package site can report again
			ResetEnsureState();
			UPackage* SecondPackages[] = { SecondFakePackage };
			FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(SecondPackages);
			NumStagesSeenAfterSecondEvent = NumStagesSeen;
		});
	// OnPhaseEnd broadcasts before OnPhaseEndInternal replays the deferred sweep, so re-arming here lets the replay report too
	PhaseManager.GetOnPhaseEnd(EMassProcessingPhase::PrePhysics).AddLambda([](const float)
		{
			ResetEnsureState();
		});

	{
		// the unseen-package classification runs once per sweep attempt: two vetoed broadcasts plus the boundary replay
		// the phase is empty, so every branch completes synchronously and the replay has run by the time TriggerPhase returns
		// the completion event is dispatched manually since no tick task owns it
		FReArmedEnsureScope ExpectedUnseenPackageEnsure(EnsureMessageContains(LedgerTest::UnseenPackageEnsureText));
		const FGraphEventRef PhaseCompletionEvent = FGraphEvent::CreateGraphEvent();
		PhaseManager.TriggerPhase(EMassProcessingPhase::PrePhysics, /*DeltaTime=*/0.f, PhaseCompletionEvent);
		PhaseCompletionEvent->DispatchSubsequents();
		INFO("Each sweep attempt is expected to report the unseen packages once");
		CHECK(ExpectedUnseenPackageEnsure.GetCount() == 3);
	}

	INFO("A mid-phase unload is expected to stop after SafePoint");
	CHECK(NumStagesSeenMidPhase == 1);
	INFO("A second mid-phase unload is expected to stop after SafePoint too");
	CHECK(NumStagesSeenAfterSecondEvent == 2);
	INFO("The phase boundary is expected to have replayed the full stage sequence");
	CHECK(NumStagesSeen == 2 + LedgerTest::NumStages);
	INFO("The replayed context is expected to carry both accumulated packages");
	CHECK(bReplaySawBothPackages);

	MassLedger::FlushDeferredSweep();
	INFO("A flush with nothing deferred is expected to be a no-op");
	CHECK(NumStagesSeen == 2 + LedgerTest::NumStages);
}

/**
 * The observer manager does not veto unload events - only its own pipeline prune parks, applied at the notification's end.
 * The staged event's deferral belongs to the entity manager's InstanceData participant instead:
 * a broadcast during a processing scope, or from inside an observer notification (observer execution opens one),
 * stops at SafePoint and the full stage sequence replays at the next FlushDeferredSweep.
 * The notification gate's discriminator is pinned through the debug accessor.
 * Live ledger, with the tracked class undone as in TrackedBaseClass::Reset.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ModuleElementLedger::ObserverParksInsteadOfVetoing", "[Mass][ModuleElementLedger]")
{
	REQUIRE(EntityManager);
	namespace TrackedBaseClass = LedgerTest::TrackedBaseClass;

	const UClass* TrackedClass = TrackedBaseClass::FindTrackedClass();
	UPackage* SacrificialPackage = TrackedBaseClass::FindTrackedPackage();
	INFO("The tracked base class is expected to be loaded");
	REQUIRE(TrackedClass != nullptr);
	INFO("The sacrificial package must define no USubsystem and no FMassSystem wrapper");
	REQUIRE(LedgerTest::IsPackageSafeToBroadcastUnloadFor(SacrificialPackage));
	UPackage* Packages[] = { SacrificialPackage };

#if WITH_MASSENTITY_DEBUG
	{
		// the discriminator: a processing scope with no notification in flight must not read as one
		FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
		INFO("The processing scope is expected to report processing");
		CHECK(EntityManager->IsProcessing());
		INFO("A processing scope alone is expected to leave the notification gate untripped");
		CHECK(EntityManager->GetObserverManager().DebugGetNotificationsInFlightCount() == 0);
	}
#endif // WITH_MASSENTITY_DEBUG

	int32 StagesSeen = 0;
	UE::Mass::FModuleUnloadParticipantHandle ProbeHandle = MassLedger::RegisterUnloadParticipant(
		[&StagesSeen](const UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++StagesSeen;
		}
		, TEXT("LedgerTestObserverVetoProbe"));
	INFO("The probe registration is expected to succeed");
	REQUIRE(ProbeHandle.IsValid());
	ON_SCOPE_EXIT
	{
		MassLedger::UnregisterUnloadParticipant(ProbeHandle);
		// a latched veto would replay into a later test's flush, and a tracked-class registration would linger process-globally
		// mirrors TrackedBaseClass::Reset for the failure paths
		MassLedger::FlushDeferredSweep();
		if (MassLedger::IsPackageMassRelevant(TrackedBaseClass::GetPackageName()))
		{
			(void)TrackedBaseClass::Reset();
		}
	};

	// the sacrificial package is Mass-free on its own, and the tracked hierarchy is what makes its unloads sweep
	MassLedger::RegisterTrackedBaseClass(TrackedClass);
	{
		// processing open, no notification in flight: the entity manager's participant defers the event at SafePoint
		FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
		INFO("The processing scope is expected to report processing");
		CHECK(EntityManager->IsProcessing());
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
	}
	INFO("A broadcast during processing is expected to stop at SafePoint - the entity manager's participant defers it");
	CHECK(StagesSeen == 1);
	MassLedger::FlushDeferredSweep();
	INFO("The deferred sweep is expected to replay every stage at the flush");
	CHECK(StagesSeen == 1 + LedgerTest::NumStages);

	// the sweep pruned the tracked class along with the package record
	// re-arm for the second leg
	MassLedger::RegisterTrackedBaseClass(TrackedClass);

	// a broadcast from inside an observer callback: the observer manager's own prune parks rather than vetoing,
	// while the staged event defers at SafePoint - observer execution opens a processing scope
	UMassLLTProcessorBase* BroadcastingObserver = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
	bool bObserverRan = false;
	bool bGateTrippedInObserver = false;
	BroadcastingObserver->ExecutionFunction = [&bObserverRan, &bGateTrippedInObserver, &Packages](FMassEntityManager& InEntityManager, FMassExecutionContext&)
	{
		bObserverRan = true;
#if WITH_MASSENTITY_DEBUG
		bGateTrippedInObserver = InEntityManager.GetObserverManager().DebugGetNotificationsInFlightCount() > 0;
#endif // WITH_MASSENTITY_DEBUG
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
	};
	EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct()
		, EMassObservedOperationFlags::AddElement, BroadcastingObserver);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(EmptyArchetype);
	EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
	INFO("The broadcasting observer is expected to have run");
	CHECK(bObserverRan);
#if WITH_MASSENTITY_DEBUG
	INFO("The notification gate is expected to be tripped inside the observer callback");
	CHECK(bGateTrippedInObserver);
#endif // WITH_MASSENTITY_DEBUG
	INFO("A broadcast from inside an observer notification is expected to stop at SafePoint");
	CHECK(StagesSeen == 2 + LedgerTest::NumStages);
	MassLedger::FlushDeferredSweep();
	INFO("The flush is expected to replay the second deferred event in full");
	CHECK(StagesSeen == 2 + 2 * LedgerTest::NumStages);
}

#if UE_WITH_MASS_TYPE_LEDGER_DEBUG

/**
 * The bounded retry in ProcessScriptPackage, triggered deterministically:
 * the debug hook fires between the enumeration and the locked store, changes the tracked-class filter,
 * and the store detects the stale snapshot and re-enumerates.
 * Two hook invocations prove two enumeration passes.
 */
TEST_CASE("Mass::ModuleElementLedger::TrackedBaseClassRetryOnFilterChange", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	UPackage* SubclassPackage = UMassSettings::StaticClass()->GetPackage();
	const FName SubclassModuleName(*FPackageName::GetShortName(SubclassPackage->GetFName()));
	INFO("The subclass package is expected to start out not Mass-relevant");
	REQUIRE_FALSE(Ledger.IsPackageMassRelevant(SubclassPackage->GetFName()));

	int32 HookInvocations = 0;
	bool bFilterChanged = false;
	Ledger.DebugProcessScriptPackagePreStoreHook = [&Ledger, &HookInvocations, &bFilterChanged]()
	{
		++HookInvocations;
		if (!bFilterChanged)
		{
			bFilterChanged = true;
			Ledger.RegisterTrackedBaseClass(UDeveloperSettings::StaticClass());
		}
	};
	ON_SCOPE_EXIT
	{
		Ledger.DebugProcessScriptPackagePreStoreHook = nullptr;
	};

	Ledger.OnCompiledInUObjectsRegistered(SubclassModuleName, ECompiledInUObjectsRegisteredStatus::PostCDO);

	INFO("The stale snapshot is expected to have forced a second enumeration pass");
	CHECK(HookInvocations == 2);
	INFO("The retried enumeration is expected to attribute the newly tracked base's subclasses");
	CHECK(Ledger.IsPackageMassRelevant(SubclassPackage->GetFName()));
}

/**
 * TryGet-based passive calls racing retire/revive cycles on the process-wide instance.
 * FScopedLedgerSwap stashes the production instance, so the churn runs on fresh instances the registration calls create.
 * Assertions are on coherence, not interleavings.
 * A bare TEST_CASE on purpose: a fixture's FMassEntityManager would register production unload participants on whichever ledger Get() resolves to,
 * which inside the swap window is the instance this test churns and discards.
 */
TEST_CASE("Mass::ModuleElementLedger::QueriesRaceRetirement", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FScopedLedgerSwap LedgerSwap;

	const FName MassCorePackageName = LedgerTest::GetMassCorePackageName();
	const FName ProbePackageName(TEXT("/Script/MassLedgerRaceProbe"));

	std::atomic<bool> bStop = false;
	constexpr int32 NumWorkers = 3;
	TArray<TFuture<void>> Workers;
	for (int32 WorkerIndex = 0; WorkerIndex < NumWorkers; ++WorkerIndex)
	{
		Workers.Add(Async(EAsyncExecution::Thread, [&bStop, MassCorePackageName]()
		{
			while (!bStop.load(std::memory_order_relaxed))
			{
				// passive by contract: safe from any thread against any lifetime state
				MassLedger::HasSeenPackage(MassCorePackageName);
				MassLedger::IsPackageMassRelevant(MassCorePackageName);
			}
		}));
	}

	// game thread: churn the lifetime the workers are racing
	constexpr int32 NumCycles = 25;
	for (int32 Cycle = 0; Cycle < NumCycles; ++Cycle)
	{
		// creates on the first cycle, revives on every later one
		UE::Mass::FCallableProvenanceHandle Handle = MassLedger::RegisterCallableProvenance(ProbePackageName);
		MassLedger::UnregisterCallableProvenance(Handle);
		UE::Mass::FModuleElementLedger::RetireInstance();
	}

	bStop.store(true, std::memory_order_relaxed);
	for (TFuture<void>& Worker : Workers)
	{
		Worker.Wait();
	}

	UE::Mass::FCallableProvenanceHandle FinalHandle = MassLedger::RegisterCallableProvenance(ProbePackageName);
	INFO("Registration after the churn is expected to succeed");
	CHECK(FinalHandle.IsValid());
	INFO("The revived ledger is expected to have rebuilt its provenance");
	CHECK(MassLedger::HasSeenPackage(MassCorePackageName));
	MassLedger::UnregisterCallableProvenance(FinalHandle);
}

#endif // UE_WITH_MASS_TYPE_LEDGER_DEBUG

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
