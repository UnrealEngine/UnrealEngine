// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MultiUser/ConsoleVariableRemotePolicy.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace UE::ConsoleVariables::MultiUser::Private::Tests
{
	/** Registers a console variable for the duration of a test and fully unregisters it afterwards. */
	struct FScopedTestConsoleVariable
	{
		FScopedTestConsoleVariable(const TCHAR* InName, uint32 InFlags)
			: Name(InName)
		{
			Variable = IConsoleManager::Get().RegisterConsoleVariable(InName, 0, TEXT("ConsoleVariablesEditor remote policy test variable."), InFlags);
		}

		~FScopedTestConsoleVariable()
		{
			IConsoleManager::Get().UnregisterConsoleObject(*Name, false);
		}

		FString Name;
		IConsoleVariable* Variable = nullptr;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConsoleVariablesEditorRemotePolicyRejectsCommandsTest,
	"Editor.ConsoleVariablesEditor.MultiUser.RemotePolicy.RejectsNonVariables",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConsoleVariablesEditorRemotePolicyRejectsCommandsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ConsoleVariables::MultiUser::Private;

	const FRemoteConsoleVariablePolicy Policy;

	// The reported exploit: "py" is handled by an Exec handler and is not a registered console variable.
	TestEqual(TEXT("'py' is refused"), LexToString(Policy.Evaluate(TEXT("py"))), LexToString(ERemoteConsoleVariableVerdict::NotAConsoleVariable));
	TestEqual(TEXT("Unknown names are refused"), LexToString(Policy.Evaluate(TEXT("CVETest.DoesNotExist"))), LexToString(ERemoteConsoleVariableVerdict::NotAConsoleVariable));

	// Names that embed a command line are refused before any lookup.
	TestEqual(TEXT("Empty name is refused"), LexToString(Policy.Evaluate(TEXT(""))), LexToString(ERemoteConsoleVariableVerdict::InvalidName));
	TestEqual(TEXT("Name with a space is refused"), LexToString(Policy.Evaluate(TEXT("py import os"))), LexToString(ERemoteConsoleVariableVerdict::InvalidName));
	TestEqual(TEXT("Name with a tab is refused"), LexToString(Policy.Evaluate(TEXT("r.Test\tvalue"))), LexToString(ERemoteConsoleVariableVerdict::InvalidName));
	TestEqual(TEXT("Name with a newline is refused"), LexToString(Policy.Evaluate(TEXT("r.Test\nquit"))), LexToString(ERemoteConsoleVariableVerdict::InvalidName));

	// Registered console commands are refused, and resolving them never yields something that can be applied.
	const TCHAR* CommandName = TEXT("CVETest.RemotePolicy.Command");
	IConsoleManager::Get().RegisterConsoleCommand(CommandName, TEXT("ConsoleVariablesEditor remote policy test command."),
		FConsoleCommandDelegate::CreateLambda([]() {}));
	ON_SCOPE_EXIT
	{
		IConsoleManager::Get().UnregisterConsoleObject(CommandName, false);
	};

	TestEqual(TEXT("Registered console command is refused"), LexToString(Policy.Evaluate(CommandName)), LexToString(ERemoteConsoleVariableVerdict::NotAConsoleVariable));

	ERemoteConsoleVariableVerdict Verdict = ERemoteConsoleVariableVerdict::Allowed;
	TestNull(TEXT("Registered console command does not resolve to a variable"), Policy.ResolveAllowedVariable(CommandName, Verdict));
	TestEqual(TEXT("Registered console command resolve verdict"), LexToString(Verdict), LexToString(ERemoteConsoleVariableVerdict::NotAConsoleVariable));

	Verdict = ERemoteConsoleVariableVerdict::Allowed;
	TestNull(TEXT("'py' does not resolve to a variable"), Policy.ResolveAllowedVariable(TEXT("py"), Verdict));
	TestEqual(TEXT("'py' resolve verdict"), LexToString(Verdict), LexToString(ERemoteConsoleVariableVerdict::NotAConsoleVariable));

	Verdict = ERemoteConsoleVariableVerdict::Allowed;
	TestNull(TEXT("Name embedding a command line does not resolve"), Policy.ResolveAllowedVariable(TEXT("py import os"), Verdict));
	TestEqual(TEXT("Name embedding a command line resolve verdict"), LexToString(Verdict), LexToString(ERemoteConsoleVariableVerdict::InvalidName));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConsoleVariablesEditorRemotePolicySanitizeForLogTest,
	"Editor.ConsoleVariablesEditor.MultiUser.RemotePolicy.SanitizeForLog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConsoleVariablesEditorRemotePolicySanitizeForLogTest::RunTest(const FString& Parameters)
{
	using namespace UE::ConsoleVariables::MultiUser::Private;

	TestEqual(TEXT("Plain names are unchanged"), SanitizeRemoteNameForLog(TEXT("r.ScreenPercentage")), FString(TEXT("r.ScreenPercentage")));
	TestEqual(TEXT("Control characters are replaced"), SanitizeRemoteNameForLog(TEXT("a\r\nLogFake: Error: b\tc")), FString(TEXT("a??LogFake: Error: b?c")));

	const FString LongName = FString::ChrN(300, TEXT('x'));
	const FString Sanitized = SanitizeRemoteNameForLog(LongName);
	TestEqual(TEXT("Long names are truncated"), Sanitized, FString::ChrN(128, TEXT('x')) + TEXT("..."));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConsoleVariablesEditorRemotePolicyFlagsTest,
	"Editor.ConsoleVariablesEditor.MultiUser.RemotePolicy.VariableFlags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConsoleVariablesEditorRemotePolicyFlagsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ConsoleVariables::MultiUser::Private;
	using namespace UE::ConsoleVariables::MultiUser::Private::Tests;

	const FScopedTestConsoleVariable Writable(TEXT("CVETest.RemotePolicy.Writable"), ECVF_Default);
	const FScopedTestConsoleVariable ReadOnly(TEXT("CVETest.RemotePolicy.ReadOnly"), ECVF_ReadOnly);
	const FScopedTestConsoleVariable Cheat(TEXT("CVETest.RemotePolicy.Cheat"), ECVF_Cheat);
	if (!TestNotNull(TEXT("Writable test variable registered"), Writable.Variable)
		|| !TestNotNull(TEXT("ReadOnly test variable registered"), ReadOnly.Variable)
		|| !TestNotNull(TEXT("Cheat test variable registered"), Cheat.Variable))
	{
		return false;
	}

	FRemoteConsoleVariablePolicy Policy;
	TestEqual(TEXT("Writable variable is allowed"), LexToString(Policy.Evaluate(*Writable.Name)), LexToString(ERemoteConsoleVariableVerdict::Allowed));

	ERemoteConsoleVariableVerdict Verdict = ERemoteConsoleVariableVerdict::NotAConsoleVariable;
	TestTrue(TEXT("Writable variable resolves to the registered variable"), Policy.ResolveAllowedVariable(*Writable.Name, Verdict) == Writable.Variable);
	TestEqual(TEXT("Writable variable resolve verdict"), LexToString(Verdict), LexToString(ERemoteConsoleVariableVerdict::Allowed));
	TestNull(TEXT("Read-only variable does not resolve"), Policy.ResolveAllowedVariable(*ReadOnly.Name, Verdict));
	TestEqual(TEXT("Read-only variable resolve verdict"), LexToString(Verdict), LexToString(ERemoteConsoleVariableVerdict::ReadOnly));
	TestEqual(TEXT("Lookup is case-insensitive"), LexToString(Policy.Evaluate(TEXT("cvetest.remotepolicy.writable"))), LexToString(ERemoteConsoleVariableVerdict::Allowed));
	TestEqual(TEXT("Read-only variable is refused"), LexToString(Policy.Evaluate(*ReadOnly.Name)), LexToString(ERemoteConsoleVariableVerdict::ReadOnly));
	TestEqual(TEXT("Cheat variable is refused by default"), LexToString(Policy.Evaluate(*Cheat.Name)), LexToString(ERemoteConsoleVariableVerdict::Cheat));

	Policy.bAllowCheatConsoleVariables = true;
	TestEqual(TEXT("Cheat variable is allowed when opted in"), LexToString(Policy.Evaluate(*Cheat.Name)), LexToString(ERemoteConsoleVariableVerdict::Allowed));
	TestEqual(TEXT("Read-only variable is still refused when cheats are opted in"), LexToString(Policy.Evaluate(*ReadOnly.Name)), LexToString(ERemoteConsoleVariableVerdict::ReadOnly));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConsoleVariablesEditorRemotePolicyDenyListTest,
	"Editor.ConsoleVariablesEditor.MultiUser.RemotePolicy.DenyList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FConsoleVariablesEditorRemotePolicyDenyListTest::RunTest(const FString& Parameters)
{
	using namespace UE::ConsoleVariables::MultiUser::Private;
	using namespace UE::ConsoleVariables::MultiUser::Private::Tests;

	FRemoteConsoleVariablePolicy Policy;

	// Built-in entries, including prefix patterns, match regardless of case.
	TestTrue(TEXT("r.HighResScreenshot.AdditionalCmds is denied"), Policy.IsDenied(TEXT("r.HighResScreenshot.AdditionalCmds")));
	TestTrue(TEXT("Deny list is case-insensitive"), Policy.IsDenied(TEXT("R.HIGHRESSCREENSHOT.ADDITIONALCMDS")));
	TestTrue(TEXT("console.CmdLink.* prefix is denied"), Policy.IsDenied(TEXT("console.CmdLink.enable")));
	TestTrue(TEXT("Engine.Python.* prefix is denied"), Policy.IsDenied(TEXT("Engine.Python.IsPythonInRestrictiveMode")));
	TestTrue(TEXT("WebControl.* prefix is denied"), Policy.IsDenied(TEXT("WebControl.EnableServerOnStartup")));
	TestTrue(TEXT("RemoteControl.* prefix is denied"), Policy.IsDenied(TEXT("RemoteControl.EnableLocalForwardingInterceptor")));
	TestTrue(TEXT("Concert.* prefix is denied"), Policy.IsDenied(TEXT("Concert.IgnoreTransactionFilters")));
	TestTrue(TEXT("PixelStreaming2.ConnectionURL is denied"), Policy.IsDenied(TEXT("PixelStreaming2.ConnectionURL")));
	TestTrue(TEXT("http.UrlPatternsTo* prefix is denied"), Policy.IsDenied(TEXT("http.UrlPatternsToMockResponse")));
	TestFalse(TEXT("Unrelated variable is not denied"), Policy.IsDenied(TEXT("r.ScreenPercentage")));
	TestFalse(TEXT("Exact entries do not act as prefixes"), Policy.IsDenied(TEXT("r.HighResScreenshot.AdditionalCmdsExtra")));

	// The built-in entry that feeds GEngine->Exec is registered by the engine and must be refused end to end.
	TestNotNull(TEXT("r.HighResScreenshot.AdditionalCmds is registered"), IConsoleManager::Get().FindConsoleVariable(TEXT("r.HighResScreenshot.AdditionalCmds")));
	TestEqual(TEXT("r.HighResScreenshot.AdditionalCmds is refused"),
		LexToString(Policy.Evaluate(TEXT("r.HighResScreenshot.AdditionalCmds"))), LexToString(ERemoteConsoleVariableVerdict::Denied));

	// Project-configured entries extend the built-in list.
	const FScopedTestConsoleVariable Configured(TEXT("CVETest.RemotePolicy.Configured"), ECVF_Default);
	const FScopedTestConsoleVariable Prefixed(TEXT("CVETest.RemotePolicyPrefix.Value"), ECVF_Default);
	if (!TestNotNull(TEXT("Configured test variable registered"), Configured.Variable)
		|| !TestNotNull(TEXT("Prefixed test variable registered"), Prefixed.Variable))
	{
		return false;
	}

	TestEqual(TEXT("Variable is allowed before configuration"), LexToString(Policy.Evaluate(*Configured.Name)), LexToString(ERemoteConsoleVariableVerdict::Allowed));

	Policy.AdditionalDeniedPatterns.Add(TEXT("  CVETest.RemotePolicy.Configured  "));
	Policy.AdditionalDeniedPatterns.Add(TEXT("CVETest.RemotePolicyPrefix.*"));
	Policy.AdditionalDeniedPatterns.Add(TEXT("*"));
	Policy.AdditionalDeniedPatterns.Add(TEXT(""));

	TestEqual(TEXT("Configured exact entry is refused"), LexToString(Policy.Evaluate(*Configured.Name)), LexToString(ERemoteConsoleVariableVerdict::Denied));
	TestEqual(TEXT("Configured prefix entry is refused"), LexToString(Policy.Evaluate(*Prefixed.Name)), LexToString(ERemoteConsoleVariableVerdict::Denied));
	TestFalse(TEXT("A lone '*' or empty entry does not match everything"), Policy.IsDenied(TEXT("r.ScreenPercentage")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
