// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommandLine/CmdLineParameters.h"
#include "Logging/SubmitToolLog.h"
#include "SubmitToolCoreUtils.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/ScopeRWLock.h"
#include "String/ParseTokens.h"

const FCmdLineParameters FCmdLineParameters::Instance = FCmdLineParameters();

FCmdLineParameters::FCmdLineParameters()
	: Parameters(FSubmitToolCmdLine::SubmitToolCmdLineArgs)
{
}

const TCHAR* FCmdLineParameters::InitializeParameters(const FString& InLaunchDirectory) const
{
	UE_LOGF(LogSubmitTool, Log, "Original command line: %ls", FCommandLine::Get());
	// Their substring checks run before the launch directory is on the command line.
	ConfigureCoreLimit();
	ConfigureTrace();
	ConfigureRootDir(InLaunchDirectory);
	// Decided before ConfigurePerforce: the Perforce settings it fills in are not the caller's arguments.
	FSubmitToolProviderSelection Selection = GetProviderSelection();
	UE_LOGF(LogSubmitToolDebug, Log, "Source control provider selected: %ls (reason: %ls).",
		FSubmitToolProviderSelector::GetProviderName(Selection.Provider), FSubmitToolProviderSelector::GetReasonName(Selection.Reason));
	if (Selection.Reason == ESubmitToolProviderReason::Disabled)
	{
		UE_LOGF(LogSubmitTool, Warning, "%ls is set: Lore support is switched off for this run and Perforce is used.", FSubmitToolProviderSelector::DisableLoreEnvVar);
	}
	ConfigurePerforce(Selection.IsLore());
	InitialSelection = MoveTemp(Selection);
	InitialSelectionVersion = FCommandLine::GetCommandLineVersion();
	InitialSelectionCommandLine = FCommandLine::Get();
	UE_LOGF(LogSubmitTool, Log, "Modified command line: %ls", FCommandLine::Get());
	return FCommandLine::Get();
}

void FCmdLineParameters::ConfigureRootDir(const FString& InLaunchDirectory) const
{
	// An explicit -root-dir is left as given, even without a value.
	if (Contains(FSubmitToolCmdLine::RootDir))
	{
		return;
	}

	FString RootDir = InLaunchDirectory;
	FPaths::NormalizeDirectoryName(RootDir);
	// A quote cannot be passed through the quoted argument, and $(root) would expand into itself.
	if (!RootDir.IsEmpty() && !RootDir.Contains(TEXT("\"")) && !RootDir.Contains(TEXT("$(")))
	{
		FCommandLine::Append(*WriteToString<256>(" -", FSubmitToolCmdLine::RootDir, " \"", RootDir, "\""));
	}
}

void FCmdLineParameters::ConfigureCoreLimit() const
{
	// Setup corelimit if an existing option is not found on the command line
	FString CommandLine = FCommandLine::Get();
	if (CommandLine.Find("-corelimit") == INDEX_NONE)
	{
		FCommandLine::Append(TEXT(" -corelimit=16"));
	}
}

void FCmdLineParameters::ConfigurePerforce(bool bInLoreProvider) const
{
	if (bInLoreProvider)
	{
		// The Lore provider runs no Perforce command, so no Perforce settings are looked up.
		return;
	}

	const TCHAR* CommandLine = FCommandLine::Get();

	FString ServerAndPort;
	FString UserName;
	FString ClientName;

	// 1. Check if all perforce parameters have been supplied on the command line
	int32 NumParameters = 0;
	NumParameters += GetValue(*FSubmitToolCmdLine::P4Server, ServerAndPort);
	NumParameters += GetValue(*FSubmitToolCmdLine::P4User, UserName);
	NumParameters += GetValue(*FSubmitToolCmdLine::P4Client, ClientName);

	UE_LOGF(LogSubmitTool, Log, "Perforce parameters after reading command line: Server: '%ls' | User: '%ls' | Workspace: '%ls'", *ServerAndPort, *UserName, *ClientName);
	if (NumParameters == 3)
	{
		return;
	}

	// 2. Fill missing perforce parameters from an existing p4config file in the root directory.
	// The cl to review is expected to be in the same P4Client as the directory where SubmitTool is running.
	TArray<FString, TInlineAllocator<3>> ConfigFilenames;
	if (FString Filename = FPlatformMisc::GetEnvironmentVariable(TEXT("P4CONFIG")); !Filename.IsEmpty())
	{
		ConfigFilenames.Add(MoveTemp(Filename));
	}
	else
	{
		ConfigFilenames.Append({"p4config.txt", ".p4config.txt", ".p4config"});
	}
	// The workspace given with -root-dir first: provider selection reads its config file, and an installed
	// SubmitTool has another root.
	TArray<FString, TInlineAllocator<6>> ConfigFilePaths;
	FString WorkspaceRootDir;
	GetValue(*FSubmitToolCmdLine::RootDir, WorkspaceRootDir);
	for (const FString& ConfigDir : { WorkspaceRootDir, FString(FPaths::RootDir()) })
	{
		if (ConfigDir.IsEmpty())
		{
			continue;
		}
		for (const FString& P4ConfigFilename : ConfigFilenames)
		{
			ConfigFilePaths.AddUnique(FPaths::ConvertRelativePathToFull(ConfigDir / P4ConfigFilename));
		}
	}
	for (const FString& P4ConfigFilePath : ConfigFilePaths)
	{
		if (IFileManager::Get().FileExists(*P4ConfigFilePath))
		{
			FFileHelper::LoadFileToStringWithLineVisitor(
				*P4ConfigFilePath,
				[&NumParameters, &ServerAndPort, &UserName, &ClientName](FStringView Line)
				{
					using namespace UE::String;
					TArray<FStringView, TInlineAllocator<2>> Tokens;
					ParseTokens(Line, '=', Tokens, EParseTokensOptions::Trim | EParseTokensOptions::SkipEmpty);
					if (Tokens.Num() != 2)
					{
						return;
					}
					if (Tokens[0] == TEXTVIEW("P4PORT"))
					{
						if (ServerAndPort.IsEmpty())
						{
							++NumParameters;
							ServerAndPort = Tokens[1];
							FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4Server, " ", ServerAndPort));
						}
					}
					else if (Tokens[0] == TEXTVIEW("P4USER"))
					{
						if (UserName.IsEmpty())
						{
							++NumParameters;
							UserName = Tokens[1];
							FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4User, " ", UserName));
						}
					}
					else if (Tokens[0] == TEXTVIEW("P4CLIENT"))
					{
						if (ClientName.IsEmpty())
						{
							++NumParameters;
							ClientName = Tokens[1];
							FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4Client, " ", ClientName));
						}
					}
				});
			UE_LOGF(LogSubmitTool, Log, "Perforce parameters after reading file \"%ls\": Server: '%ls' | User: '%ls' | Workspace: '%ls'",
				*P4ConfigFilePath, *ServerAndPort, *UserName, *ClientName);
			if (NumParameters == 3)
			{
				return;
			}
		}
	}

	// 3. Fill missing perforce parameters from P4 environment variables.
	// An empty value is not appended: "-server " followed by the next switch reads as a missing value
	// either way, and a Lore workspace has no Perforce settings to fill in.
	if (ServerAndPort.IsEmpty())
	{
		ServerAndPort = FPlatformMisc::GetEnvironmentVariable(TEXT("P4PORT"));
		if (!ServerAndPort.IsEmpty())
		{
			FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4Server, " ", ServerAndPort));
		}
	}
	if (UserName.IsEmpty())
	{
		UserName = FPlatformMisc::GetEnvironmentVariable(TEXT("P4USER"));
		if (!UserName.IsEmpty())
		{
			FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4User, " ", UserName));
		}
	}
	if (ClientName.IsEmpty())
	{
		ClientName = FPlatformMisc::GetEnvironmentVariable(TEXT("P4CLIENT"));
		if (!ClientName.IsEmpty())
		{
			FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4Client, " ", ClientName));
		}
	}
	UE_LOGF(LogSubmitTool, Log, "Perforce parameters after reading environment variables: Server: '%ls' | User: '%ls' | Workspace: '%ls'",
		*ServerAndPort, *UserName, *ClientName);
}


void FCmdLineParameters::ConfigureTrace() const
{
	// Setup tracing to file if no existing trace options are found on the command line
	FString CommandLine = FCommandLine::Get();
	if (CommandLine.Find("-trace") == INDEX_NONE)
	{
		FString TraceFile = FPaths::Combine(FPaths::ProjectLogDir(), "SubmitTool.utrace");
		TraceFile = FPaths::ConvertRelativePathToFull(TraceFile);
		if (IFileManager::Get().FileExists(*TraceFile))
		{
			IFileManager::Get().Delete(*TraceFile);
		}
		FCommandLine::Append(*WriteToString<128>(" -trace=cpu,log,bookmark,region,tasks -tracefile=\"", *TraceFile, "\""));
	}
}

bool FCmdLineParameters::ValidateParameters() const
{
	const bool bHasJiraLogin = Contains(FSubmitToolCmdLine::JiraLogin);
	const FSubmitToolProviderSelection Selection = GetProviderSelection();
	const bool bLoreMode = Selection.IsLore();

	bool bIsValid = true;
	if (!Selection.ParameterError.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Error, "%ls", *Selection.ParameterError);
		bIsValid = false;
	}

	for (const TSharedPtr<FCmdLineParameter>& Parameter : Parameters)
	{
		// Neither -jira-login nor a Lore workspace talks to Perforce.
		if ((bHasJiraLogin || bLoreMode)
			&& (Parameter->Key == FSubmitToolCmdLine::P4Server || Parameter->Key == FSubmitToolCmdLine::P4Client || Parameter->Key == FSubmitToolCmdLine::P4User))
		{
			continue;
		}

		// -cl is a Perforce changelist; it only reaches a Lore session through an explicit -provider lore.
		if (bLoreMode && Parameter->Key == FSubmitToolCmdLine::P4ChangeList && Contains(Parameter->Key))
		{
			UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' is a Perforce changelist and is not supported with the Lore provider; use '-%ls <hash|number>' to validate an existing Lore revision.",
				*Parameter->Key, *FSubmitToolCmdLine::LoreRevision);
			bIsValid = false;
			continue;
		}

		// The parameter's own validator knows nothing of Lore revisions: a hash or a revision number.
		if (Parameter->Key == FSubmitToolCmdLine::LoreRevision && Contains(Parameter->Key))
		{
			FString Val;
			if (!bLoreMode)
			{
				UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' is only supported with the Lore provider (selected: perforce, reason: %ls).",
					*Parameter->Key, FSubmitToolProviderSelector::GetReasonName(Selection.Reason));
				bIsValid = false;
			}
			else if (!GetValue(Parameter->Key, Val) || Val.IsEmpty())
			{
				UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' has no value.", *Parameter->Key);
				bIsValid = false;
			}
			else if (!Val.IsNumeric() && !IsLoreRevisionId(Val))
			{
				UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' value '%ls' is not a Lore revision.", *Parameter->Key, *Val);
				bIsValid = false;
			}
			continue;
		}

		// Checked through the selection above.
		if (Parameter->Key == FSubmitToolCmdLine::Provider)
		{
			continue;
		}

		// The description file and the change request switches feed the Lore submit only; Perforce reads the
		// description from the changelist and has no change request step.
		const bool bLoreOnlyKey = Parameter->Key == FSubmitToolCmdLine::DescriptionFile
			|| Parameter->Key == FSubmitToolCmdLine::CreateReview
			|| Parameter->Key == FSubmitToolCmdLine::NoCreateReview
			|| Parameter->Key == FSubmitToolCmdLine::CommitOnly;
		if (!bLoreMode && bLoreOnlyKey && Contains(Parameter->Key))
		{
			UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' is only supported with the Lore provider (selected: perforce, reason: %ls).",
				*Parameter->Key, FSubmitToolProviderSelector::GetReasonName(Selection.Reason));
			bIsValid = false;
			continue;
		}

		// A Lore change request is created by the submit's push, never by a review request.
		if (bLoreMode && Parameter->Key == FSubmitToolCmdLine::RequestReview && Contains(Parameter->Key))
		{
			UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' is only supported with the Perforce provider (selected: lore, reason: %ls).",
				*Parameter->Key, FSubmitToolProviderSelector::GetReasonName(Selection.Reason));
			bIsValid = false;
			continue;
		}

		if (Parameter->bIsRequired)
		{
			if (Parameter->bIsFlag)
			{
				if (!Contains(Parameter->Key))
				{
					UE_LOGF(LogSubmitTool, Error, "Command Line missing '-%ls' argument.", *Parameter->Key);
					bIsValid = false;
				}
			}
			else
			{
				FString Val;
				if (GetValue(Parameter->Key, Val))
				{
					if (Val.IsEmpty())
					{
						UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' has no value.", *Parameter->Key);
						bIsValid = false;
					}
					else if (!Parameter->IsValid(Val))
					{
						UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' value '%ls' is invalid.", *Parameter->Key, *Val);
						bIsValid = false;
					}
				}
				else
				{
					UE_LOGF(LogSubmitTool, Error, "Command Line missing '-%ls' argument.", *Parameter->Key);
					bIsValid = false;
				}
			}
		}
		else
		{
			FString Val;
			if (!Parameter->bIsFlag && Contains(Parameter->Key))
			{
				if (!GetValue(Parameter->Key, Val) || Val.IsEmpty())
				{
					UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' has no value.", *Parameter->Key);
					bIsValid = false;
				}
				else if (!Parameter->IsValid(Val))
				{
					UE_LOGF(LogSubmitTool, Error, "Command Line argument '-%ls' value '%ls' is invalid.", *Parameter->Key, *Val);
					bIsValid = false;
				}
			}
		}
	}

	const bool bHasUpdate = Contains(FSubmitToolCmdLine::Update);
	const bool bHasValidate = Contains(FSubmitToolCmdLine::Validate);

	const auto Requires = [this, &bIsValid](const FString& InKey, const TArray<FString>& InRequired)
	{
		if (Contains(InKey) && InRequired.ContainsByPredicate([this](const FString& InFlag) { return !Contains(InFlag); }))
		{
			UE_LOGF(LogSubmitTool, Error, "'-%ls' requires '-%ls'.", *InKey, *FString::Join(InRequired, TEXT("' and '-")));
			bIsValid = false;
		}
	};
	const auto Excludes = [this, &bIsValid](const FString& InKey, const FString& InOther)
	{
		if (Contains(InKey) && Contains(InOther))
		{
			UE_LOGF(LogSubmitTool, Error, "'-%ls' cannot be combined with '-%ls'.", *InKey, *InOther);
			bIsValid = false;
		}
	};

	FString HeadlessOnlyValue;
	Requires(FSubmitToolCmdLine::AcceptFailed, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::AcceptIncompatibleFiles, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::SkippedAsFailed, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::ListValidators, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::Validators, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::DryRun, { FSubmitToolCmdLine::Validate, FSubmitToolCmdLine::AutoSubmit });
	Requires(FSubmitToolCmdLine::AnswersFile, { FSubmitToolCmdLine::Validate, FSubmitToolCmdLine::RequestInput });
	Requires(FSubmitToolCmdLine::AlwaysShelve, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::RequestReview, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::RequestInput, { FSubmitToolCmdLine::Validate });
	Requires(FSubmitToolCmdLine::WaitForPreflight, { FSubmitToolCmdLine::Validate });
	// A run of selected validators is never a complete validation, so it cannot submit.
	Excludes(FSubmitToolCmdLine::ListValidators, FSubmitToolCmdLine::AutoSubmit);
	Excludes(FSubmitToolCmdLine::Validators, FSubmitToolCmdLine::AutoSubmit);
	Excludes(FSubmitToolCmdLine::ListValidators, FSubmitToolCmdLine::Validators);
	// Listing runs nothing, so it neither creates a review nor saves the shelving consent.
	Excludes(FSubmitToolCmdLine::ListValidators, FSubmitToolCmdLine::RequestReview);
	Excludes(FSubmitToolCmdLine::ListValidators, FSubmitToolCmdLine::AlwaysShelve);

	if (!bHasValidate && !bHasUpdate && !bHasJiraLogin && GetValue(FSubmitToolCmdLine::EventsFile, HeadlessOnlyValue))
	{
		UE_LOGF(LogSubmitTool, Error, "'-%ls' requires '-%ls', '-%ls' or '-%ls'.",
			*FSubmitToolCmdLine::EventsFile, *FSubmitToolCmdLine::Validate, *FSubmitToolCmdLine::Update, *FSubmitToolCmdLine::JiraLogin);
		bIsValid = false;
	}

	if (!bHasJiraLogin && Contains(FSubmitToolCmdLine::Timeout))
	{
		UE_LOGF(LogSubmitTool, Error, "'-%ls' requires '-%ls'.", *FSubmitToolCmdLine::Timeout, *FSubmitToolCmdLine::JiraLogin);
		bIsValid = false;
	}

	if (bHasJiraLogin
		&& (bHasValidate
			|| bHasUpdate
			|| Contains(FSubmitToolCmdLine::AutoSubmit)
			|| GetValue(FSubmitToolCmdLine::AcceptFailed, HeadlessOnlyValue)))
	{
		UE_LOGF(LogSubmitTool, Error, "'-%ls' cannot be combined with '-%ls', '-%ls', '-%ls' or '-%ls'.",
			*FSubmitToolCmdLine::JiraLogin, *FSubmitToolCmdLine::Validate, *FSubmitToolCmdLine::Update,
			*FSubmitToolCmdLine::AutoSubmit, *FSubmitToolCmdLine::AcceptFailed);
		bIsValid = false;
	}

	if (Contains(FSubmitToolCmdLine::CreateReview) && Contains(FSubmitToolCmdLine::NoCreateReview))
	{
		UE_LOGF(LogSubmitTool, Error, "'-%ls' cannot be combined with '-%ls'.", *FSubmitToolCmdLine::CreateReview, *FSubmitToolCmdLine::NoCreateReview);
		bIsValid = false;
	}

	if (Contains(FSubmitToolCmdLine::CommitOnly))
	{
		if (!bHasValidate || !Contains(FSubmitToolCmdLine::AutoSubmit))
		{
			UE_LOGF(LogSubmitTool, Error, "'-%ls' requires '-%ls -%ls'.", *FSubmitToolCmdLine::CommitOnly, *FSubmitToolCmdLine::Validate, *FSubmitToolCmdLine::AutoSubmit);
			bIsValid = false;
		}
		// A change request needs the pushed branch, and an existing revision is never committed again.
		for (const FString& Conflicting : { FSubmitToolCmdLine::CreateReview, FSubmitToolCmdLine::LoreRevision })
		{
			if (Contains(Conflicting))
			{
				UE_LOGF(LogSubmitTool, Error, "'-%ls' cannot be combined with '-%ls'.", *FSubmitToolCmdLine::CommitOnly, *Conflicting);
				bIsValid = false;
			}
		}
	}

	// -update triggers a binary update and runs nothing else, so it cannot be combined with a validation
	// run or its options. -events-file is shared: all headless modes report through it.
	if (bHasUpdate
		&& (bHasValidate
			|| Contains(FSubmitToolCmdLine::AutoSubmit)
			|| GetValue(FSubmitToolCmdLine::AcceptFailed, HeadlessOnlyValue)))
	{
		UE_LOGF(LogSubmitTool, Error, "'-%ls' cannot be combined with '-%ls', '-%ls' or '-%ls'.",
			*FSubmitToolCmdLine::Update, *FSubmitToolCmdLine::Validate, *FSubmitToolCmdLine::AutoSubmit,
			*FSubmitToolCmdLine::AcceptFailed);
		bIsValid = false;
	}

	return bIsValid;
}

void FCmdLineParameters::LogParameters() const
{
	for (const TSharedPtr<FCmdLineParameter>& Parameter : Parameters)
	{
		UE_LOGF(LogSubmitTool, Warning, "-%ls\t%ls", *Parameter->Key, *Parameter->Description);
	}
}

FSubmitToolProviderSelection FCmdLineParameters::GetProviderSelection() const
{
	if (InitialSelection.IsSet() && (InitialSelectionVersion == FCommandLine::GetCommandLineVersion() || InitialSelectionCommandLine.Equals(FCommandLine::Get(), ESearchCase::CaseSensitive)))
	{
		return InitialSelection.GetValue();
	}

	FString RootDir;
	GetValue(FSubmitToolCmdLine::RootDir, RootDir);
	return FSubmitToolProviderSelector::Select(*this, RootDir);
}

bool FCmdLineParameters::IsLoreMode() const
{
	return GetProviderSelection().IsLore();
}

bool FCmdLineParameters::IsLoreRevisionId(const FString& InValue)
{
	if (InValue.Len() < 8 || InValue.Len() > 64)
	{
		return false;
	}

	for (const TCHAR Char : InValue)
	{
		if (!FChar::IsHexDigit(Char))
		{
			return false;
		}
	}

	return true;
}

const FCmdLineParameters& FCmdLineParameters::Get()
{
	return Instance;
}

TSharedRef<const FCmdLineParameters::FParsedCommandLine> FCmdLineParameters::GetParsedCommandLine() const
{
	const uint32 Version = FCommandLine::GetCommandLineVersion();
	{
		FReadScopeLock ReadLock(ParsedLock);
		if (Parsed.IsValid() && Parsed->Version == Version)
		{
			return Parsed.ToSharedRef();
		}
	}

	FWriteScopeLock WriteLock(ParsedLock);
	if (!Parsed.IsValid() || Parsed->Version != Version)
	{
		TSharedRef<FParsedCommandLine> NewParsed = MakeShared<FParsedCommandLine>();
		NewParsed->Version = Version;
		const TCHAR* Stream = FCommandLine::Get();
		FString NextToken;
		// Unlike FCommandLine::Parse, an empty quoted argument ("") does not end the split.
		while (FParse::Token(Stream, NextToken, false) || *Stream != TEXT('\0'))
		{
			if (NextToken.StartsWith(TEXT("-")))
			{
				NewParsed->Switches.Add(NextToken.Mid(1));
			}
			NewParsed->Tokens.Add(MoveTemp(NextToken));
		}
		Parsed = NewParsed;
	}

	return Parsed.ToSharedRef();
}

const FCmdLineParameter* FCmdLineParameters::FindDefinition(const FString& InKey) const
{
	const TSharedPtr<FCmdLineParameter>* Definition = Parameters.FindByPredicate([&InKey](const TSharedPtr<FCmdLineParameter>& InCmdParam) { return InCmdParam->Key == InKey; });
	return Definition != nullptr ? Definition->Get() : nullptr;
}

bool FCmdLineParameters::Contains(const FString& InKey) const
{
	const TSharedRef<const FParsedCommandLine> CommandLine = GetParsedCommandLine();
	const FCmdLineParameter* Definition = FindDefinition(InKey);
	const bool bAcceptsValue = Definition == nullptr || !Definition->bIsFlag;
	const FString KeyWithEquals = InKey + TEXT("=");
	return CommandLine->Switches.ContainsByPredicate([&InKey, &KeyWithEquals, bAcceptsValue](const FString& InSwitch)
	{
		return InSwitch.Equals(InKey, ESearchCase::IgnoreCase) || (bAcceptsValue && InSwitch.StartsWith(KeyWithEquals, ESearchCase::IgnoreCase));
	});
}

bool FCmdLineParameters::GetValue(const FString& InKey, FString& OutValue) const
{
	const TSharedRef<const FParsedCommandLine> CommandLine = GetParsedCommandLine();
	const FCmdLineParameter* Definition = FindDefinition(InKey);

	const FString KeyWithEquals = InKey + TEXT("=");
	for (const FString& Switch : CommandLine->Switches)
	{
		if (Switch.StartsWith(KeyWithEquals, ESearchCase::IgnoreCase))
		{
			// Everything after the first '=': values such as paths may contain '=' themselves.
			FString Value = Switch.RightChop(KeyWithEquals.Len());
			if (!Value.IsEmpty())
			{
				OutValue = MoveTemp(Value);
				if (Definition)
				{
					Definition->CustomParse(OutValue);
				}

				return true;
			}
		}
	}

	const TArray<FString>& Tokens = CommandLine->Tokens;
	for (int32 i = 0; i + 1 < Tokens.Num(); i++)
	{
		if (Definition != nullptr && Tokens[i].StartsWith(TEXT("-")) && Tokens[i].RightChop(1).Equals(InKey, ESearchCase::IgnoreCase))
		{
			if (Definition->bIsFlag)
			{
				OutValue = TEXT("true");
			}
			// A lone '-' means standard input, which only the description file reads; numeric checks accept a lone sign.
			else if (Tokens[i + 1].IsEmpty() || (Tokens[i + 1].StartsWith(TEXT("-")) && (Tokens[i + 1] != TEXT("-") || Definition->Key != FSubmitToolCmdLine::DescriptionFile)))
			{
				continue;
			}
			else
			{
				OutValue = Tokens[i + 1];
			}
			Definition->CustomParse(OutValue);
			return true;
		}
	}

	return false;
}


bool FCmdLineParameters::GetValueArray(const FString& InKey, TArray<FString>& OutValue, FString&& Delimiter) const
{
	FString StringValue;
	if (GetValue(InKey, StringValue))
	{
		StringValue.ParseIntoArray(OutValue, *Delimiter);
		return true;
	}

	return false;
}