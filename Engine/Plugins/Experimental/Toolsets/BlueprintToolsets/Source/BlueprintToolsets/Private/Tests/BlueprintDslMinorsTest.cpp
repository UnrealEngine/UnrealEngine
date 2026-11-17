// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintDslTestFixture.h"

#include "Engine/Blueprint.h"
#include "Internationalization/StringTableRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Unity builds concatenate files; scoping keeps these using-directives out of later files.
namespace BlueprintDslMinorsTestScope
{

using namespace UE::GraphDsl;
using namespace UE::GraphDsl::BlueprintDsl;

// Small write-path diagnostics that have no larger group of their own.
BEGIN_DEFINE_SPEC(FBlueprintDslMinorsSpec, "GraphDsl.Blueprint.Minors", BlueprintDslTest::SpecFlags)
	// Writes one print of Entry to a fresh Blueprint and returns the write's error, or empty when it succeeded.
	FString WritePrintTextError(const FString& Entry)
	{
		BlueprintDslTest::FTempBlueprints Temps;
		ON_SCOPE_EXIT { Temps.Release(); };
		UBlueprint* Blueprint = Temps.Make(TEXT("DslMinors"), TEXT("LocTable"));
		if (!TestNotNull(TEXT("fixture"), Blueprint))
		{
			return FString();
		}
		const FString Doc = FString::Printf(TEXT("(event `DslText`\n  (`KismetSystemLibrary.PrintText` %s))\n"), *Entry);
		const TValueOrError<FGraphDslResult, FGraphDslError> Write = BlueprintDslTest::WriteDoc(*Blueprint, Doc, BlueprintDslTest::EntryScope(TEXT("DslText")));
		return Write.HasError() ? Write.GetError().FormatForModel() : FString();
	}
END_DEFINE_SPEC(FBlueprintDslMinorsSpec)

void FBlueprintDslMinorsSpec::Define()
{
	BeforeAll([]()
	{
		LOCTABLE_NEW("DslMinorsTable", "DslMinorsTable");
		LOCTABLE_SETSTRING("DslMinorsTable", "Greeting", "Hello");
	});
	AfterAll([]() { FStringTableRegistry::Get().UnregisterStringTable(TEXT("DslMinorsTable")); });

	Describe(TEXT("StringTable"), [this]()
	{
		It(TEXT("names the table and the key when the table has no such key"), [this]()
		{
			const FString Error = WritePrintTextError(TEXT("(loctable \"DslMinorsTable\" \"NoSuchKey\")"));
			TestTrue(FString::Printf(TEXT("the write fails naming the table and the key (%s)"), *Error),
				Error.Contains(TEXT("DslMinorsTable")) && Error.Contains(TEXT("no key \"NoSuchKey\"")));
		});

		It(TEXT("says which part an entry with an empty key or table id is missing"), [this]()
		{
			const FString NoKey = WritePrintTextError(TEXT("(loctable \"DslMinorsTable\" \"\")"));
			TestTrue(FString::Printf(TEXT("an empty key is named as missing (%s)"), *NoKey), NoKey.Contains(TEXT("names no key")));
			const FString NoTable = WritePrintTextError(TEXT("(loctable \"\" \"Greeting\")"));
			TestTrue(FString::Printf(TEXT("an empty table id is named as missing (%s)"), *NoTable), NoTable.Contains(TEXT("names no table id")));
			TestTrue(TEXT("a well-formed entry still writes"), WritePrintTextError(TEXT("(loctable \"DslMinorsTable\" \"Greeting\")")).IsEmpty());
		});
	});
}

} // namespace BlueprintDslMinorsTestScope

#endif // WITH_DEV_AUTOMATION_TESTS
