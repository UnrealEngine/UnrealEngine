// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CmdLineParameter.h"
#include "HAL/CriticalSection.h"
#include "Misc/Paths.h"

namespace FSubmitToolCmdLine
{
	const FString P4Server = TEXT("server");
	const FString P4Client = TEXT("client");
	const FString P4User = TEXT("user");
	const FString P4ChangeList = TEXT("cl");
	const FString RootDir = TEXT("root-dir");
	const FString EditorFlag = TEXT("from-editor");
	const FString AutoSubmit = TEXT("auto-submit");
	const FString Validate = TEXT("validate");
	const FString AcceptFailed = TEXT("accept-failed");
	const FString AcceptIncompatibleFiles = TEXT("accept-incompatible-files");
	const FString EventsFile = TEXT("events-file");
	const FString Update = TEXT("update");
	const FString JiraLogin = TEXT("jira-login");
	const FString Timeout = TEXT("timeout");
	const FString EnableLocks = TEXT("enablelocks");
	const FString TestMode = TEXT("test-mode");
	const FString WaitForDebugger = TEXT("wait-for-debugger");
	const FString IniFile = TEXT("ini-file");

	const TArray<TSharedPtr<FCmdLineParameter>> SubmitToolCmdLineArgs =
	{
		MakeShared<FCmdLineParameter>(P4Server, true, TEXT("Perforce Server information, expected with format '<address>:<port>'")),
		MakeShared<FCmdLineParameter>(P4Client, true, TEXT("Perforce workspace name.")),
		MakeShared<FCmdLineParameter>(P4User, true, TEXT("Perforce user name.")),
		MakeShared<FCmdLineParameter>(P4ChangeList, false, TEXT("Perforce changelist number to submit."), false, [](const FString& InValue) { return InValue.IsNumeric() || InValue.Equals(TEXT("default")); }),
		MakeShared<FCmdLineParameter>(RootDir, false, TEXT("Root directory for the branch this change is part of"), false, nullptr,
		[](FString& OutValue)
		{
			TArray<TCHAR> CharactersToRemove{ '\\', '\"' , '\''};

			size_t Left = 0;
			size_t Right = OutValue.Len() - 1;
			bool bKeepLooping = true;

			while (bKeepLooping)
			{
				bKeepLooping = false;

				if (CharactersToRemove.Contains(OutValue[Left]))
				{
					Left++;
					bKeepLooping = true;
				}

				if (CharactersToRemove.Contains(OutValue[Right]))
				{
					Right--;
					bKeepLooping = true;
				}
			}
			OutValue.MidInline(Left, (Right - Left) + 1);

			#if PLATFORM_WINDOWS
			if (OutValue.Len() > 1 && OutValue[1] == ':')
			{
				OutValue[0] = FChar::ToUpper(OutValue[0]);
			}
			#endif
			
			FPaths::NormalizeDirectoryName(OutValue);
		}),
		MakeShared<FCmdLineParameter>(EditorFlag, false, TEXT("Flag indicating if submit tool is being invoked from unreal editor."), true),
		MakeShared<FCmdLineParameter>(AutoSubmit, false, TEXT("Auto-submit once validation passes (headless under -validate, else pre-checks the GUI box). Under -validate, validators needing operator confirmation must be pre-accepted via -accept-failed, and incompatible-file prompts via -accept-incompatible-files, or the submit is declined."), true),
		MakeShared<FCmdLineParameter>(Validate, false, TEXT("Run all validators headless, print a result table, and exit. Exit: 0 pass, 1 optional-failed, 2 not-submittable, 3 session-error, 4 timeout, 5 submit-failed, 6 not-submitted. With -auto-submit, exit 0 means the CL was submitted and 1 never occurs (a green-with-warnings submit resolves to 0, 3, 5, or 6). The events file verdict/submitted_cl are authoritative."), true),
		MakeShared<FCmdLineParameter>(AcceptFailed, false, TEXT("With -validate -auto-submit: comma-separated validator names/ids whose failure or confirm-prompt the caller accepts (headless equivalent of the GUI confirm-failed-validations checkbox)."), false, nullptr,
		[](FString& OutValue)
		{
			OutValue.TrimQuotesInline();
			TArray<FString> Names;
			OutValue.ParseIntoArray(Names, TEXT(","));
			for (FString& Name : Names)
			{
				Name.TrimStartAndEndInline();
			}
			OutValue = FString::Join(Names, TEXT(","));
		}),
		MakeShared<FCmdLineParameter>(AcceptIncompatibleFiles, false, TEXT("With -validate -auto-submit: comma-separated [SubmitTool.IncompatibleFiles] group titles whose submit confirmation the caller accepts. Groups marked bIsError still block."), false, nullptr,
		[](FString& OutValue)
		{
			OutValue.TrimQuotesInline();
			TArray<FString> Titles;
			OutValue.ParseIntoArray(Titles, TEXT(","));
			for (FString& Title : Titles)
			{
				Title.TrimStartAndEndInline();
			}
			OutValue = FString::Join(Titles, TEXT(","));
		}),
		MakeShared<FCmdLineParameter>(EventsFile, false, TEXT("With -validate, -update or -jira-login: write that mode's JSON Lines events to this file, flushed per event and replaced each run. A path that cannot be opened aborts the run with exit 3."), false, nullptr,
		[](FString& OutValue)
		{
			OutValue.TrimQuotesInline();
		}),
		MakeShared<FCmdLineParameter>(Update, false, TEXT("Check Horde for a newer SubmitTool, download it, hand the swap to the platform update script and exit. Cannot be combined with -validate, -jira-login, -auto-submit or -accept-failed; does not open a CL. Exit: 0 already current, 7 update staged (wait on the script then re-run to confirm it applied), 4 download timed out, 3 cannot update. With -events-file the result event carries the update script pid."), true),
		MakeShared<FCmdLineParameter>(JiraLogin, false, TEXT("Log in to Jira (OAuth) and save the login for SubmitTool runs started afterwards, then exit. Prints the consent URL as JIRA_LOGIN_URL and opens it; the browser must run on this machine. Needs no Perforce arguments and does not open a CL; cannot be combined with -validate, -update, -auto-submit or -accept-failed. Exit: 0 logged in, 4 timed out, 3 cannot log in (including port 8451 in use). With -events-file the login URL and the result are also written as events."), true),
		MakeShared<FCmdLineParameter>(Timeout, false, TEXT("With -jira-login: seconds to wait for the browser login (default 300)."), false, [](const FString& InValue) { const double Seconds = FCString::Atod(*InValue); return InValue.IsNumeric() && FMath::IsFinite(Seconds) && Seconds > 0.0; }),
		MakeShared<FCmdLineParameter>(EnableLocks, false, TEXT("Enables lockdown files previously defined by the config by their id")),
		MakeShared<FCmdLineParameter>(TestMode, false, TEXT("Submit tool launched to execute RPC tests."), true),
		MakeShared<FCmdLineParameter>(WaitForDebugger, false, TEXT("Submit tool waits for a debugger to attach."), true),
		MakeShared<FCmdLineParameter>(IniFile, false, TEXT("Absolute path to an additional .ini file overlaid at highest priority before validator load."))
	};
}

class FCmdLineParameters
{
public:
	FCmdLineParameters();
	const TCHAR* InitializeParameters() const;
	bool ValidateParameters() const;
	void LogParameters() const;

	const static FCmdLineParameters& Get();

	/// True for a switch -InKey, or -InKey=... unless InKey is a flag.
	bool Contains(const FString& InKey) const;
	bool GetValue(const FString& InKey, FString& OutValue) const;
	bool GetValueArray(const FString& InKey, TArray<FString>& OutValue, FString&& Delimiter = TEXT(",")) const;
private:
	struct FParsedCommandLine
	{
		uint32 Version = 0;
		/// As written, so a switch keeps its '-'.
		TArray<FString> Tokens;
		/// Without the '-'.
		TArray<FString> Switches;
	};

	const static FCmdLineParameters Instance;
	void ConfigureCoreLimit() const;
	void ConfigurePerforce() const;
	void ConfigureTrace() const;

	/// Re-parses only when FCommandLine has changed since the last call.
	TSharedRef<const FParsedCommandLine> GetParsedCommandLine() const;
	const FCmdLineParameter* FindDefinition(const FString& InKey) const;

	const TArray<TSharedPtr<FCmdLineParameter>> Parameters;

	mutable FRWLock ParsedLock;
	mutable TSharedPtr<const FParsedCommandLine> Parsed;
};
