// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Misc/OutputDeviceRedirector.h"
#include "Scripting/WorldPartitionBuildLogCapture.h"

using UE::NavigationEditor::FScopedWorldPartitionBuildLogCapture;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_WorldPartitionBuildLogCaptureDescribesTheFailure,
	"System.Navigation.Scripting.Build.WorldPartitionBuildLogCaptureDescribesTheFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_WorldPartitionBuildLogCaptureDescribesTheFailure::RunTest(const FString& Parameters)
{
	const FName Category(TEXT("LogWorldPartitionEditor"));
	const FString Reason(TEXT("Build failed! See log for details."));

	{
		// nothing logged: the reason is relayed as it is
		FScopedWorldPartitionBuildLogCapture Capture;
		TestEqual(TEXT("Nothing captured describes the reason alone"), Capture.Describe(Reason), Reason);
	}

	{
		// the module's dump as RunCommandletAsExternalProcess writes it: its own lines, the path line, the relayed child log lines
		// (timestamped, as the child writes them), the end marker; the verbosity a device sees may have been rewritten, so it is varied
		FScopedWorldPartitionBuildLogCapture Capture;
		Capture.Serialize(TEXT("#### COMMANDLET OUTPUT >> LogEarlier: Error: relayed before the dump opens"), ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("#### Commandlet Failed ####"), ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("UnrealEditor-Cmd.exe \"Project.uproject\" -run=WorldPartitionBuilderCommandlet")
			, ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("Return Code: 1"), ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("#### BEGIN COMMANDLET OUTPUT (from C:/Project/Saved/Logs/WorldPartition/Builder-1.log) ####")
			, ELogVerbosity::Warning, Category);
		Capture.Serialize(TEXT("#### COMMANDLET OUTPUT >> [2026.11.12-15.28.29:368][  0]LogWorldPartitionBuilder: Display: Loading cell 3")
			, ELogVerbosity::Display, Category);
		Capture.Serialize(TEXT("#### COMMANDLET OUTPUT >> [2026.11.12-15.28.30:001][  0]LogWorldPartitionBuilder: Warning: Slow cell")
			, ELogVerbosity::Error, Category);
		Capture.Serialize(
			TEXT("  #### COMMANDLET OUTPUT >> [2026.11.12-15.28.31:002][  0]LogWorldPartitionBuilder: Error: World must be initialized.")
			, ELogVerbosity::Warning, Category);
		Capture.Serialize(TEXT("  #### COMMANDLET OUTPUT >> LogInit: Fatal: Out of memory"), ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("#### END COMMANDLET OUTPUT ####"), ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("#### COMMANDLET OUTPUT >> LogLater: Error: relayed after the dump closes"), ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("Failed to reopen world."), ELogVerbosity::Error, Category);
		Capture.Serialize(TEXT("LogOther: Error: not this category"), ELogVerbosity::Error, FName(TEXT("LogOther")));

		TestEqual(TEXT("The child log path is read from the dump")
			, Capture.GetLogPath(), FString(TEXT("C:/Project/Saved/Logs/WorldPartition/Builder-1.log")));
		TestEqual(TEXT("The child's Error and Fatal lines are kept"), Capture.GetErrorLines().Num(), 2);
		const FString Text = Capture.Describe(Reason);
		TestTrue(TEXT("The description starts with the reason"), Text.StartsWith(Reason));
		TestTrue(TEXT("The description names the log"), Text.Contains(TEXT("Builder log: C:/Project/Saved/Logs/WorldPartition/Builder-1.log")));
		TestTrue(TEXT("The child's error line is relayed without the module's prefix")
			, Text.Contains(TEXT("\n[2026.11.12-15.28.31:002][  0]LogWorldPartitionBuilder: Error: World must be initialized.")));
		TestTrue(TEXT("The child's fatal line is relayed"), Text.Contains(TEXT("\nLogInit: Fatal: Out of memory")));
		TestFalse(TEXT("Child Display lines are not relayed"), Text.Contains(TEXT("Loading cell 3")));
		TestFalse(TEXT("Child Warning lines are not relayed"), Text.Contains(TEXT("Slow cell")));
		TestFalse(TEXT("The module's own lines outside the dump are not relayed"), Text.Contains(TEXT("Return Code")));
		TestFalse(TEXT("Lines after the end marker are not relayed"), Text.Contains(TEXT("Failed to reopen world")));
		TestFalse(TEXT("A relayed-looking line before the dump opens is not kept"), Text.Contains(TEXT("before the dump opens")));
		TestFalse(TEXT("A relayed-looking line after the dump closes is not kept"), Text.Contains(TEXT("after the dump closes")));
		TestFalse(TEXT("Other categories are not relayed"), Text.Contains(TEXT("not this category")));
		TestFalse(TEXT("Marker lines are not relayed"), Text.Contains(TEXT("####")));
	}

	{
		// long dumps are cut after MaxDescribedLines and the rest counted
		FScopedWorldPartitionBuildLogCapture Capture;
		Capture.Serialize(TEXT("#### BEGIN COMMANDLET OUTPUT (from C:/Builder-2.log) ####"), ELogVerbosity::Error, Category);
		for (int32 Index = 0; Index < FScopedWorldPartitionBuildLogCapture::MaxDescribedLines + 5; ++Index)
		{
			Capture.Serialize(*FString::Printf(TEXT("#### COMMANDLET OUTPUT >> LogTest: Error: line %d"), Index), ELogVerbosity::Error, Category);
		}
		const FString Text = Capture.Describe(Reason);
		TestTrue(TEXT("The last described line is kept")
			, Text.Contains(*FString::Printf(TEXT("line %d\n"), FScopedWorldPartitionBuildLogCapture::MaxDescribedLines - 1)));
		TestFalse(TEXT("Lines past the limit are not described")
			, Text.Contains(*FString::Printf(TEXT("line %d"), FScopedWorldPartitionBuildLogCapture::MaxDescribedLines)));
		TestTrue(TEXT("The rest is counted"), Text.Contains(TEXT("... 5 more error lines in the builder log")));
	}

	{
		// registered on GLog for the scope, and a line logged through the redirector reaches it
		AddExpectedError(TEXT("NavigationEditorCaptureProbe"), EAutomationExpectedErrorFlags::Contains, 2);
		FScopedWorldPartitionBuildLogCapture Capture;
		TestTrue(TEXT("The capture is registered on GLog"), GLog->IsRedirectingTo(&Capture));
		GLog->Serialize(TEXT("#### BEGIN COMMANDLET OUTPUT (from C:/NavigationEditorCaptureProbe.log) ####"), ELogVerbosity::Error, Category);
		GLog->Serialize(TEXT("#### COMMANDLET OUTPUT >> LogTest: Error: NavigationEditorCaptureProbe line"), ELogVerbosity::Error, Category);
		TestEqual(TEXT("The path logged through GLog is captured"), Capture.GetLogPath(), FString(TEXT("C:/NavigationEditorCaptureProbe.log")));
		TestEqual(TEXT("The line logged through GLog is captured"), Capture.GetErrorLines().Num(), 1);
	}
	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
