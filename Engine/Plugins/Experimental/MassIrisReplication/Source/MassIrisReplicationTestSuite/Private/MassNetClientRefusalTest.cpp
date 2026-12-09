// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassNetClientSubsystem.h"
#include "MassNetProfile.h"
#include "MassNetTypes.h"
#include "UObject/StrongObjectPtr.h"

#define LOCTEXT_NAMESPACE "MassIrisReplicationClientRefusalTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassNetClientRefusalTest
{

namespace RefusalHelpers
{
	// Arbitrary non-zero ids. Zero is InvalidMassNetSchemaId and is rejected by the profile registry.
	constexpr FMassNetSchemaId SchemaA = 0xA1A1A1A1;
	constexpr FMassNetSchemaId SchemaB = 0xB2B2B2B2;

	// Distinct ids for occupancy tests, offset so they never collide with SchemaA or SchemaB.
	FMassNetSchemaId NthSchema(int32 Index)
	{
		return static_cast<FMassNetSchemaId>(0x10000 + Index);
	}

	// BuildClientProfile never calls GetWorld(), so a bare subsystem is enough. Each test owns its own so
	// no assertion depends on another test having run.
	TStrongObjectPtr<UMassNetClientSubsystem> MakeSubsystem()
	{
		return TStrongObjectPtr<UMassNetClientSubsystem>(NewObject<UMassNetClientSubsystem>());
	}

	// A path that resolves to a UScriptStruct which is not an FMassFragment, so it reaches the
	// non-fragment refusal rather than the resolve-failure one.
	TArray<FString> NonFragmentPath()
	{
		return TArray<FString>({ TBaseStructure<FVector>::Get()->GetPathName() });
	}
}

// A refused archetype reports once, not once per entity. Every entity of it arrives with the same header.
struct FRefusal_ReportedOnce : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragment type paths")
			, EAutomationExpectedErrorFlags::Contains, 1);

		TStrongObjectPtr<UMassNetClientSubsystem> Subsystem = RefusalHelpers::MakeSubsystem();
		const TSharedPtr<const FMassNetReplicationProfile> First =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());
		const TSharedPtr<const FMassNetReplicationProfile> Second =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());

		AITEST_NULL("The first header is expected to be refused", First.Get());
		AITEST_NULL("The repeat is expected to be refused too", Second.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRefusal_ReportedOnce
	, "System.Mass.IrisReplication.ClientRefusal.ReportedOnce");


// Each distinct invalid SchemaId gets its own line. One archetype's refusals must not silence another's.
struct FRefusal_DistinctSchemasEachReport : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragment type paths")
			, EAutomationExpectedErrorFlags::Contains, 2);

		TStrongObjectPtr<UMassNetClientSubsystem> Subsystem = RefusalHelpers::MakeSubsystem();
		const TSharedPtr<const FMassNetReplicationProfile> FirstA =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());
		const TSharedPtr<const FMassNetReplicationProfile> RepeatA =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());
		const TSharedPtr<const FMassNetReplicationProfile> FirstB =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaB, TArray<FString>());
		const TSharedPtr<const FMassNetReplicationProfile> RepeatB =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaB, TArray<FString>());

		AITEST_NULL("The first header for one schema is expected to be refused", FirstA.Get());
		AITEST_NULL("Its repeat is expected to be refused", RepeatA.Get());
		AITEST_NULL("The first header for the other schema is expected to be refused", FirstB.Get());
		AITEST_NULL("Its repeat is expected to be refused", RepeatB.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRefusal_DistinctSchemasEachReport
	, "System.Mass.IrisReplication.ClientRefusal.DistinctSchemasEachReport");


// A second, unrelated refusal site reports the same way.
struct FRefusal_NonFragmentPathReported : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("is not a FMassFragment")
			, EAutomationExpectedErrorFlags::Contains, 1);

		TStrongObjectPtr<UMassNetClientSubsystem> Subsystem = RefusalHelpers::MakeSubsystem();
		const TSharedPtr<const FMassNetReplicationProfile> First =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, RefusalHelpers::NonFragmentPath());
		Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, RefusalHelpers::NonFragmentPath());

		AITEST_NULL("A non-fragment path is expected to be refused", First.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRefusal_NonFragmentPathReported
	, "System.Mass.IrisReplication.ClientRefusal.NonFragmentPathReported");


// A known profile is served without reaching the build or the report set.
struct FRefusal_ExistingProfileSkipsTheBuild : FAITestBase
{
	virtual bool InstantTest() override
	{
		TStrongObjectPtr<UMassNetClientSubsystem> Subsystem = RefusalHelpers::MakeSubsystem();

		TSharedPtr<FMassNetReplicationProfile> Existing = MakeShared<FMassNetReplicationProfile>();
		Existing->SchemaId = RefusalHelpers::SchemaA;
		Subsystem->RegisterProfile(Existing);

		const TSharedPtr<const FMassNetReplicationProfile> Profile =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());

		AITEST_NOT_NULL("A registered profile is expected to be served", Profile.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRefusal_ExistingProfileSkipsTheBuild
	, "System.Mass.IrisReplication.ClientRefusal.ExistingProfileSkipsTheBuild");


// Deinitialize drops the report set, so a later refusal for the same SchemaId reports again.
struct FRefusal_DeinitializeClearsReports : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragment type paths")
			, EAutomationExpectedErrorFlags::Contains, 2);

		TStrongObjectPtr<UMassNetClientSubsystem> Subsystem = RefusalHelpers::MakeSubsystem();
		Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());

		// Outered to the transient package, so GetWorld() is null and the UMassNetworkSubsystem block is
		// skipped. No proxies and no bindings exist, so nothing else in Deinitialize has work to do.
		Subsystem->Deinitialize();

		Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRefusal_DeinitializeClearsReports
	, "System.Mass.IrisReplication.ClientRefusal.DeinitializeClearsReports");


// At the cap a new SchemaId is never recorded, so it reports on every header that carries it.
struct FRefusal_CapDegradesToMoreLogging : FAITestBase
{
	virtual bool InstantTest() override
	{
		// MaxReportedRefusals distinct SchemaIds fill the cap, then the uncapped one reports on both of its
		// headers.
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragment type paths")
			, EAutomationExpectedErrorFlags::Contains
			, UMassNetClientSubsystem::MaxReportedRefusals + 2);

		TStrongObjectPtr<UMassNetClientSubsystem> Subsystem = RefusalHelpers::MakeSubsystem();
		for (int32 Index = 0; Index < UMassNetClientSubsystem::MaxReportedRefusals; ++Index)
		{
			AITEST_NULL("Every header filling the set is expected to be refused"
				, Subsystem->BuildClientProfile(RefusalHelpers::NthSchema(Index), TArray<FString>()).Get());
		}

		const TSharedPtr<const FMassNetReplicationProfile> PastCapFirst =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());
		const TSharedPtr<const FMassNetReplicationProfile> PastCapRepeat =
			Subsystem->BuildClientProfile(RefusalHelpers::SchemaA, TArray<FString>());

		AITEST_NULL("A header past the cap is expected to be refused", PastCapFirst.Get());
		AITEST_NULL("Its repeat is expected to be refused", PastCapRepeat.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRefusal_CapDegradesToMoreLogging
	, "System.Mass.IrisReplication.ClientRefusal.CapDegradesToMoreLogging");

} // FMassNetClientRefusalTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
