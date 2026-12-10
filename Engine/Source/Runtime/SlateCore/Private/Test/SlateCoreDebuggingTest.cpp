// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for the Slate debugger console commands (Debugging/).

#if WITH_SLATE_DEBUGGING
/** SlateDebugger.Break.* WidgetId= must not reinterpret the id as a widget pointer. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreDebuggerBreakWidgetIdTest, "Slate.Core.Debugging.Break.WidgetIdIsNotAPointer", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreDebuggerBreakWidgetIdTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	// 12345 is not a valid address. Nothing is painted between the two commands, so the break is never reached.
	ExecuteConsoleCommand(*this, TEXT("SlateDebugger.Break.OnWidgetBeginPaint"), { TEXT("WidgetId=12345") });
	ExecuteConsoleCommand(*this, TEXT("SlateDebugger.Break.OnWidgetEndPaint"), { TEXT("WidgetId=12345") });
	ExecuteConsoleCommand(*this, TEXT("SlateDebugger.Break.OnWidgetInvalidation"), { TEXT("WidgetId=12345") });
	ExecuteConsoleCommand(*this, TEXT("SlateDebugger.Break.RemoveAll"), {});
	return true;
}
#endif // WITH_SLATE_DEBUGGING

#if WITH_SLATE_DEBUGGING
/** SlateDebugger.Event.Set*Filter must ignore the MAX entry of the enum. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreDebuggerEventFilterMaxTest, "Slate.Core.Debugging.Event.FilterIgnoresMax", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreDebuggerEventFilterMaxTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	ExecuteConsoleCommand(*this, TEXT("SlateDebugger.Event.SetInputFilter"), { TEXT("MAX"), TEXT("false") });
	ExecuteConsoleCommand(*this, TEXT("SlateDebugger.Event.SetFocusFilter"), { TEXT("MAX"), TEXT("false") });
	return true;
}
#endif // WITH_SLATE_DEBUGGING

#endif // WITH_AUTOMATION_WORKER
