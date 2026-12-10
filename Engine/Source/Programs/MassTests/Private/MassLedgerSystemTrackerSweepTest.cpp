// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "Mass/ModuleElementLedger.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ModuleElementLedgerImpl.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

/**
 * End-of-sweep participant compaction after a misbehaving callback:
 * one participant unregisters another, registers a new participant, and unregisters itself, all from inside its own stage callback.
 * Mid-sweep removals stop running from the next stage on, a mid-sweep registration sits the in-flight sweep out,
 * and the completed sweep compacts both parked lists so the next sweep sees only the survivors.
 * Swept package: a fabricated one made seen and kept relevant through callable provenance, on a detached ledger,
 * so the sweeps are ensure-free and no type is dead-marked.
 */
TEST_CASE("Mass::ModuleElementLedger::MisbehavingParticipantCompaction", "[Mass][ModuleElementLedger]")
{
	UE::Mass::FModuleElementLedger Ledger(UE::Mass::FModuleElementLedger::EMode::Detached);

	static int32 UniqueSuffix = 0;
	const FString PackageName = FString::Printf(TEXT("/Script/MassLedgerTestCompaction_%d"), UniqueSuffix++);
	UPackage* SweptPackage = CreatePackage(*PackageName);
	INFO("The swept package is expected to be created");
	REQUIRE(SweptPackage != nullptr);
	ON_SCOPE_EXIT
	{
		// BackfillLoadedPackages filters on IsScriptPackage, so a failed rename would leak the name into every later ledger's SeenPackages
		const FString RetiredName = FString::Printf(TEXT("/MassLedgerRetired%s"), *PackageName.Replace(TEXT("/"), TEXT("_")));
		INFO("The fabricated package is expected to be renamed out of /Script");
		CHECK(SweptPackage->Rename(*RetiredName, nullptr, REN_NonTransactional | REN_DontCreateRedirectors));
		SweptPackage->MarkAsGarbage();
	};
	Ledger.OnCompiledInUObjectsRegistered(FPackageName::GetShortFName(SweptPackage->GetFName()), ECompiledInUObjectsRegisteredStatus::PostCDO);

	// every sweep drops the package's record, callable registrations included, so each sweep gets a fresh one
	UE::Mass::FCallableProvenanceHandle ProvenanceHandle = Ledger.RegisterCallableProvenance(SweptPackage->GetFName());
	INFO("The swept package is expected to be Mass-relevant");
	REQUIRE(Ledger.IsPackageMassRelevant(SweptPackage->GetFName()));

	int32 VictimStagesSeen = 0;
	bool bVictimSawOnlySafePoint = true;
	int32 MisbehaverStagesSeen = 0;
	int32 JoinerStagesSeen = 0;

	UE::Mass::FModuleUnloadParticipantHandle VictimHandle;
	UE::Mass::FModuleUnloadParticipantHandle MisbehaverHandle;
	UE::Mass::FModuleUnloadParticipantHandle JoinerHandle;
	ON_SCOPE_EXIT
	{
		Ledger.UnregisterUnloadParticipant(VictimHandle);
		Ledger.UnregisterUnloadParticipant(MisbehaverHandle);
		Ledger.UnregisterUnloadParticipant(JoinerHandle);
		Ledger.UnregisterCallableProvenance(ProvenanceHandle);
	};

	VictimHandle = Ledger.RegisterUnloadParticipant(
		[&VictimStagesSeen, &bVictimSawOnlySafePoint](UE::Mass::EModuleUnloadStage Stage, const UE::Mass::FModuleUnloadContext&)
		{
			++VictimStagesSeen;
			bVictimSawOnlySafePoint &= (Stage == UE::Mass::EModuleUnloadStage::SafePoint);
		}
		, TEXT("LedgerTestCompactionVictim"));

	MisbehaverHandle = Ledger.RegisterUnloadParticipant(
		[&Ledger, &MisbehaverStagesSeen, &VictimHandle, &MisbehaverHandle, &JoinerHandle, &JoinerStagesSeen]
			(UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
		{
			++MisbehaverStagesSeen;
			// runs once, the self-unregistration skips it from the next stage on
			Ledger.UnregisterUnloadParticipant(VictimHandle);
			JoinerHandle = Ledger.RegisterUnloadParticipant(
				[&JoinerStagesSeen](UE::Mass::EModuleUnloadStage, const UE::Mass::FModuleUnloadContext&)
				{
					++JoinerStagesSeen;
				}
				, TEXT("LedgerTestCompactionMidSweepJoiner"));
			Ledger.UnregisterUnloadParticipant(MisbehaverHandle);
		}
		, TEXT("LedgerTestCompactionMisbehaver"));

	INFO("Both up-front registrations are expected to succeed");
	REQUIRE((VictimHandle.IsValid() && MisbehaverHandle.IsValid()));

	UPackage* Packages[] = { SweptPackage };
	Ledger.OnModulePackagesUnloaded(Packages);

	INFO("The misbehaver is expected to run exactly once - it unregistered itself in its first stage");
	CHECK(MisbehaverStagesSeen == 1);
	// within-stage order is unspecified by contract, so the victim sees SafePoint once or not at all, never later
	INFO("The victim is expected to see at most one stage");
	CHECK(VictimStagesSeen <= 1);
	INFO("Any stage the victim saw is expected to be SafePoint");
	CHECK(bVictimSawOnlySafePoint);
	INFO("A participant registered mid-sweep is expected to sit that sweep out");
	CHECK(JoinerStagesSeen == 0);
	INFO("The victim's handle is expected to be reset by the mid-sweep unregistration");
	CHECK_FALSE(VictimHandle.IsValid());
	INFO("The misbehaver's handle is expected to be reset by its self-unregistration");
	CHECK_FALSE(MisbehaverHandle.IsValid());
	INFO("The mid-sweep registration is expected to hand back a valid handle");
	CHECK(JoinerHandle.IsValid());

	const int32 VictimStagesAfterFirstSweep = VictimStagesSeen;

	// a seen package without a record is skipped as Mass-free, so restore relevance for the second sweep
	Ledger.UnregisterCallableProvenance(ProvenanceHandle);
	ProvenanceHandle = Ledger.RegisterCallableProvenance(SweptPackage->GetFName());
	INFO("The swept package is expected to be Mass-relevant for the second sweep");
	REQUIRE(Ledger.IsPackageMassRelevant(SweptPackage->GetFName()));
	Ledger.OnModulePackagesUnloaded(Packages);

	INFO("The compacted-away victim is expected to be skipped by the second sweep");
	CHECK(VictimStagesSeen == VictimStagesAfterFirstSweep);
	INFO("The compacted-away misbehaver is expected to be skipped by the second sweep");
	CHECK(MisbehaverStagesSeen == 1);
	INFO("The mid-sweep joiner is expected to run every stage of the second sweep");
	CHECK(JoinerStagesSeen == static_cast<int32>(UE::Mass::EModuleUnloadStage::MAX));
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
