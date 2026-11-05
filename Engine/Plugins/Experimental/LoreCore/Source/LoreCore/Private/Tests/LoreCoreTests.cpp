// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "LoreResult.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoreCoreTest,
	"LoreCore.Test",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLoreCoreTest::RunTest(const FString& Parameters)
{
	FLoreResult result;

	TestFalse(TEXT("Should IsSuccess() initialy be false"), result.IsSuccess());
	TestTrue(TEXT("Should have log containers initialized empty"),
		result.Trace.IsEmpty() && result.Debug.IsEmpty() &&
		result.Messages.IsEmpty()&& result.Warnings.IsEmpty() &&
		result.Errors.IsEmpty());
	TestEqual(TEXT("Should have an untimed duration until a driver sets it"),
		result.DurationSeconds, 0.0);
	TestFalse(TEXT("Should not claim END arrived until a driver records it"),
		result.bEndEventDelivered);

	return true;
}

#endif