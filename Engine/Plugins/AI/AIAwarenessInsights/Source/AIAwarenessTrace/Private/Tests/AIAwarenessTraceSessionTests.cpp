// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAwarenessTraceChannel.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_TRACE_AI_AWARENESS_ENABLED

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessTraceSessionSerialTest, "AIAwareness.Trace.SessionSerialAdvancesPerCapture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAIAwarenessTraceSessionSerialTest::RunTest(const FString& Parameters)
{
	// Calls the OnTraceStarted handler directly; broadcasting the global delegate would also run every other listener.
	const uint32 SerialBefore = FAIAwarenessTrace::GetSessionSerial();
	UE::AIAwarenessTrace::Private::HandleTraceStarted(FTraceAuxiliary::EConnectionType::File, FString(TEXT("AIAwarenessSessionTest.utrace")));
	const uint32 SerialAfter = FAIAwarenessTrace::GetSessionSerial();

	TestNotEqual(TEXT("A new capture starts a new session"), SerialBefore, SerialAfter);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_TRACE_AI_AWARENESS_ENABLED
