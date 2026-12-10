// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationExecutionInfoAddEntryKeepsTheEntryTest, "System.Core.Automation.ExecutionInfo.AddEntryKeepsTheEntryAsRecorded", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAutomationExecutionInfoAddEntryKeepsTheEntryTest::RunTest(const FString& Parameters)
{
	FAutomationEvent RecordedEvent(EAutomationEventType::Error, TEXT("Recorded elsewhere"), TEXT("RecordedContext"));
	RecordedEvent.Artifact = FGuid::NewGuid();

	FAutomationExecutionEntry RecordedEntry(RecordedEvent, TEXT("RecordedFile.cpp"), 42);
	RecordedEntry.Timestamp = FDateTime(2001, 2, 3);

	FAutomationTestExecutionInfo Info;
	Info.PushContext(TEXT("AmbientContext"));
	Info.AddEntry(RecordedEntry);

	if (!TestEqual(TEXT("The entry was added"), Info.GetEntries().Num(), 1))
	{
		return true;
	}

	const FAutomationExecutionEntry& AddedEntry = Info.GetEntries()[0];

	TestEqual(TEXT("The message is kept"), AddedEntry.Event.Message, RecordedEvent.Message);
	TestEqual(TEXT("The recorded context is kept, not replaced by the ambient one"), AddedEntry.Event.Context, RecordedEvent.Context);
	TestTrue(TEXT("The artifact is kept"), AddedEntry.Event.Artifact == RecordedEvent.Artifact);
	TestEqual(TEXT("The file is kept"), AddedEntry.Filename, RecordedEntry.Filename);
	TestEqual(TEXT("The line is kept"), AddedEntry.LineNumber, RecordedEntry.LineNumber);
	TestTrue(TEXT("The timestamp is kept"), AddedEntry.Timestamp == RecordedEntry.Timestamp);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationExecutionInfoAddEntryLeavesUnsetFieldsUnsetTest, "System.Core.Automation.ExecutionInfo.AddEntryLeavesUnsetFieldsUnset", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAutomationExecutionInfoAddEntryLeavesUnsetFieldsUnsetTest::RunTest(const FString& Parameters)
{
	FAutomationTestExecutionInfo Info;
	Info.PushContext(TEXT("AmbientContext"));
	Info.AddEntry(FAutomationExecutionEntry(FAutomationEvent(EAutomationEventType::Error, TEXT("No location, no context"))));

	if (!TestEqual(TEXT("The entry was added"), Info.GetEntries().Num(), 1))
	{
		return true;
	}

	const FAutomationExecutionEntry& AddedEntry = Info.GetEntries()[0];

	TestTrue(TEXT("No callstack location is captured"), AddedEntry.Filename.IsEmpty());
	TestEqual(TEXT("No line is invented"), AddedEntry.LineNumber, -1);
	TestTrue(TEXT("The ambient context is not applied"), AddedEntry.Event.Context.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationExecutionInfoAddEntryCountsByTypeTest, "System.Core.Automation.ExecutionInfo.AddEntryCountsErrorsAndWarnings", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAutomationExecutionInfoAddEntryCountsByTypeTest::RunTest(const FString& Parameters)
{
	FAutomationTestExecutionInfo Info;
	Info.AddEntry(FAutomationExecutionEntry(FAutomationEvent(EAutomationEventType::Error, TEXT("First error"))));
	Info.AddEntry(FAutomationExecutionEntry(FAutomationEvent(EAutomationEventType::Error, TEXT("Second error"))));
	Info.AddEntry(FAutomationExecutionEntry(FAutomationEvent(EAutomationEventType::Warning, TEXT("A warning"))));
	Info.AddEntry(FAutomationExecutionEntry(FAutomationEvent(EAutomationEventType::Info, TEXT("An info"))));

	TestEqual(TEXT("Every entry is kept"), Info.GetEntries().Num(), 4);
	TestEqual(TEXT("Errors are counted"), Info.GetErrorTotal(), 2);
	TestEqual(TEXT("Warnings are counted"), Info.GetWarningTotal(), 1);

	const int32 RemovedErrors = Info.RemoveAllEvents(EAutomationEventType::Error);

	TestEqual(TEXT("Removal finds the added errors"), RemovedErrors, 2);
	TestEqual(TEXT("Removal brings the error count back to zero"), Info.GetErrorTotal(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationExecutionInfoAddEntryTakesItsOwnEntryTest, "System.Core.Automation.ExecutionInfo.AddEntryTakesOneOfItsOwnEntries", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAutomationExecutionInfoAddEntryTakesItsOwnEntryTest::RunTest(const FString& Parameters)
{
	FAutomationTestExecutionInfo Info;
	Info.AddEntry(FAutomationExecutionEntry(FAutomationEvent(EAutomationEventType::Error, TEXT("Recorded once")), TEXT("RecordedFile.cpp"), 42));

	Info.AddEntry(Info.GetEntries()[0]);

	if (!TestEqual(TEXT("The entry was added again"), Info.GetEntries().Num(), 2))
	{
		return true;
	}

	TestEqual(TEXT("The copy has the message"), Info.GetEntries()[1].Event.Message, Info.GetEntries()[0].Event.Message);
	TestEqual(TEXT("The copy has the file"), Info.GetEntries()[1].Filename, Info.GetEntries()[0].Filename);
	TestEqual(TEXT("Both are counted"), Info.GetErrorTotal(), 2);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
