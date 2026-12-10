// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFAssertionParitySelfTests.h"

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFAssertionParitySelfTests)

namespace
{
	void FailThroughAutomationBase(FAutomationTestBase& Test)
	{
		Test.AddError(TEXT("helper error through FAutomationTestBase"));
	}
}

void USelfTest_AssertionParity::RunTest_Implementation(UModularTestSuite* Suite)
{
	{
		UModularTest* Probe = NewObject<USelfTest_AssertionParity>(GetTransientPackage());
		FailThroughAutomationBase(*Probe);

		AssertTrue(TEXT("A helper taking FAutomationTestBase& reports into the modular test"), Probe->HasErrors());
	}

	auto ExpectFail = [this](const FString& Label, TFunction<bool(UModularTest*)> Action)
	{
		UModularTest* Probe = NewObject<USelfTest_AssertionParity>(GetTransientPackage());
		const bool bReturned = Action(Probe);

		AssertFalse(FString::Printf(TEXT("%s: returns false"), *Label), bReturned);
		AssertTrue(FString::Printf(TEXT("%s: records an error"), *Label), Probe->HasErrors());
	};

	auto ExpectPass = [this](const FString& Label, TFunction<bool(UModularTest*)> Action)
	{
		UModularTest* Probe = NewObject<USelfTest_AssertionParity>(GetTransientPackage());
		const bool bReturned = Action(Probe);

		AssertTrue(FString::Printf(TEXT("%s: returns true"), *Label), bReturned);
		AssertFalse(FString::Printf(TEXT("%s: records no error"), *Label), Probe->HasErrors());
	};

	ExpectFail(TEXT("TestTrue(false)"), [](UModularTest* Probe) { return Probe->TestTrue(TEXT("must be true"), false); });
	ExpectPass(TEXT("TestTrue(true)"), [](UModularTest* Probe) { return Probe->TestTrue(TEXT("must be true"), true); });
	ExpectFail(TEXT("TestTrue(FString, false)"), [](UModularTest* Probe) { return Probe->TestTrue(FString(TEXT("must be true")), false); });

	ExpectFail(TEXT("TestFalse(true)"), [](UModularTest* Probe) { return Probe->TestFalse(TEXT("must be false"), true); });
	ExpectPass(TEXT("TestFalse(false)"), [](UModularTest* Probe) { return Probe->TestFalse(TEXT("must be false"), false); });

	ExpectFail(TEXT("TestEqual(int32)"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("ints"), 1, 2); });
	ExpectPass(TEXT("TestEqual(int32) equal"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("ints"), 2, 2); });
	ExpectFail(TEXT("TestEqual(FString What, int32)"), [](UModularTest* Probe) { return Probe->TestEqual(FString(TEXT("ints")), 1, 2); });

	ExpectFail(TEXT("TestEqual(FString)"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("strings"), FString(TEXT("a")), FString(TEXT("b"))); });
	ExpectPass(TEXT("TestEqual(FString, literal) equal"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("strings"), FString(TEXT("a")), TEXT("a")); });

	ExpectFail(TEXT("TestEqual(FName)"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("names"), FName(TEXT("A")), FName(TEXT("B"))); });
	ExpectPass(TEXT("TestEqual(FName) equal"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("names"), FName(TEXT("A")), FName(TEXT("A"))); });

	ExpectFail(TEXT("TestEqual(float, tolerance)"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("floats"), 1.0f, 1.5f, 0.1f); });
	ExpectPass(TEXT("TestEqual(float, tolerance) inside tolerance"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("floats"), 1.0f, 1.5f, 1.0f); });
	ExpectPass(TEXT("TestEqual(float) within default tolerance"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("floats"), 1.0f, 1.000001f); });

	ExpectFail(TEXT("TestEqual(FVector)"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("vectors"), FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0)); });
	ExpectPass(TEXT("TestEqual(FVector) equal"), [](UModularTest* Probe) { return Probe->TestEqual(TEXT("vectors"), FVector(1.0, 2.0, 3.0), FVector(1.0, 2.0, 3.0)); });

	ExpectFail(TEXT("TestNotEqual(int32) equal"), [](UModularTest* Probe) { return Probe->TestNotEqual(TEXT("ints"), 1, 1); });
	ExpectPass(TEXT("TestNotEqual(int32)"), [](UModularTest* Probe) { return Probe->TestNotEqual(TEXT("ints"), 1, 2); });
	ExpectFail(TEXT("TestNotEqual(FString) equal"), [](UModularTest* Probe) { return Probe->TestNotEqual(TEXT("strings"), FString(TEXT("a")), FString(TEXT("a"))); });

	ExpectFail(TEXT("TestNearlyEqual(float) outside tolerance"), [](UModularTest* Probe) { return Probe->TestNearlyEqual(TEXT("floats"), 1.0f, 2.0f, 0.5f); });
	ExpectPass(TEXT("TestNearlyEqual(float) inside tolerance"), [](UModularTest* Probe) { return Probe->TestNearlyEqual(TEXT("floats"), 1.0f, 1.2f, 0.5f); });

	ExpectFail(TEXT("TestNull(non-null)"), [](UModularTest* Probe) { return Probe->TestNull(TEXT("pointer"), Probe); });
	ExpectPass(TEXT("TestNull(nullptr)"), [](UModularTest* Probe) { return Probe->TestNull(TEXT("pointer"), static_cast<const UObject*>(nullptr)); });

	ExpectFail(TEXT("TestNotNull(nullptr)"), [](UModularTest* Probe) { return Probe->TestNotNull(TEXT("pointer"), static_cast<const UObject*>(nullptr)); });
	ExpectPass(TEXT("TestNotNull(non-null)"), [](UModularTest* Probe) { return Probe->TestNotNull(TEXT("pointer"), Probe); });

	{
		UModularTest* Probe = NewObject<USelfTest_AssertionParity>(GetTransientPackage());
		Probe->AddInfo(TEXT("parity info"));

		AssertFalse(TEXT("AddInfo records no error"), Probe->HasErrors());
		AssertEqual_Int(TEXT("AddInfo records one entry"), Probe->GetExecutionInfo().GetEntries().Num(), 1);
		AssertTrue(TEXT("AddInfo entry is informational"), Probe->GetExecutionInfo().GetEntries().Num() == 1 && Probe->GetExecutionInfo().GetEntries()[0].Event.Type == EAutomationEventType::Info);
	}
}

void USelfTest_ExpectedMessageParity::RunTest_Implementation(UModularTestSuite* Suite)
{
	{
		UModularTest* Probe = NewObject<USelfTest_ExpectedMessageParity>(GetTransientPackage());
		Probe->AddExpectedError(TEXT("[parity] exact probe"), EAutomationExpectedErrorFlags::Exact, 1, /*bIsRegex*/ false);
		Probe->AddError(TEXT("[parity] exact probe"));

		AssertFalse(TEXT("Exact plain match drops the error"), Probe->HasUnexpectedErrors());
		AssertTrue(TEXT("Exact plain match tallies the occurrence"), Probe->HasMetExpectedErrors());
	}

	{
		UModularTest* Probe = NewObject<USelfTest_ExpectedMessageParity>(GetTransientPackage());
		Probe->AddExpectedError(TEXT("[parity] exact probe"), EAutomationExpectedErrorFlags::Exact, 1, /*bIsRegex*/ false);
		Probe->AddError(TEXT("prefix [parity] exact probe"));

		AssertTrue(TEXT("Exact match rejects a superstring"), Probe->HasUnexpectedErrors());
	}

	{
		UModularTest* Probe = NewObject<USelfTest_ExpectedMessageParity>(GetTransientPackage());
		Probe->AddExpectedError(TEXT("regex pr.be"), EAutomationExpectedErrorFlags::Contains, 1);
		Probe->AddError(TEXT("a regex probe here"));

		AssertFalse(TEXT("Regex contains match drops the error"), Probe->HasUnexpectedErrors());
		AssertTrue(TEXT("Regex contains match tallies the occurrence"), Probe->HasMetExpectedErrors());
	}

	{
		UModularTest* Probe = NewObject<USelfTest_ExpectedMessageParity>(GetTransientPackage());
		Probe->AddExpectedMessage(TEXT("parity message probe"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		Probe->AddWarning(TEXT("a parity message probe"));

		AssertEqual_Int(TEXT("Matched warning is not recorded"), Probe->GetExecutionInfo().GetWarningTotal(), 0);
		AssertTrue(TEXT("Matched warning tallies the occurrence"), Probe->HasMetExpectedErrors());
	}

	{
		UModularTest* Probe = NewObject<USelfTest_ExpectedMessageParity>(GetTransientPackage());
		Probe->AddExpectedMessage(TEXT("never logged"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		AssertFalse(TEXT("Unmet expected message fails"), Probe->HasMetExpectedErrors());
	}

	{
		UModularTest* Probe = NewObject<USelfTest_ExpectedMessageParity>(GetTransientPackage());
		Probe->AddExpectedMessage(TEXT("parity any-verbosity probe"), EAutomationExpectedMessageFlags::Contains, 1);
		Probe->AddError(TEXT("parity any-verbosity probe"));

		AssertFalse(TEXT("Verbosity-less overload matches an error"), Probe->HasUnexpectedErrors());
		AssertTrue(TEXT("Verbosity-less overload tallies the occurrence"), Probe->HasMetExpectedErrors());
	}

	{
		UModularTest* Probe = NewObject<USelfTest_ExpectedMessageParity>(GetTransientPackage());
		Probe->AddExpectedMessage(TEXT("display probe"), ELogVerbosity::Display);

		AssertTrue(TEXT("A verbosity the capture never sees fails at registration"), Probe->HasErrors());
	}
}
