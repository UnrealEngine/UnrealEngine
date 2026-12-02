// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Trace/ChaosVDTraceProvider.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDLoadOptionsTest,
	"ChaosVDToolset.Engine.LoadOptions",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDLoadOptionsTest::RunTest(const FString& Parameters)
{
	const FString SessionA = TEXT("ChaosVDToolsetTest_SessionA");
	const FString SessionB = TEXT("ChaosVDToolsetTest_SessionB");

	FChaosVDTraceLoadOptions Options;
	Options.bSuppressInteractiveDialogs = true;
	Options.bAllowUnsafeData = true;
	FChaosVDTraceProvider::SetLoadOptionsForSession(SessionA, Options);

	const FChaosVDTraceLoadOptions ReadA = FChaosVDTraceProvider::GetLoadOptionsForSession(SessionA);
	TestTrue(TEXT("Session A suppresses dialogs"), ReadA.bSuppressInteractiveDialogs);
	TestTrue(TEXT("Session A allows unsafe data"), ReadA.bAllowUnsafeData);

	const FChaosVDTraceLoadOptions ReadB = FChaosVDTraceProvider::GetLoadOptionsForSession(SessionB);
	TestFalse(TEXT("An unknown session shows dialogs"), ReadB.bSuppressInteractiveDialogs);
	TestFalse(TEXT("An unknown session keeps safe loading"), ReadB.bAllowUnsafeData);

	FChaosVDTraceProvider::ClearLoadOptionsForSession(SessionA);
	const FChaosVDTraceLoadOptions ClearedA = FChaosVDTraceProvider::GetLoadOptionsForSession(SessionA);
	TestFalse(TEXT("A cleared session shows dialogs"), ClearedA.bSuppressInteractiveDialogs);
	TestFalse(TEXT("A cleared session keeps safe loading"), ClearedA.bAllowUnsafeData);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
