// Copyright Epic Games, Inc. All Rights Reserved.

#include "CommandLine/CmdLineParameters.h"
#include "Logging/SubmitToolLog.h"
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

const TCHAR* FCmdLineParameters::InitializeParameters() const
{
	UE_LOGF(LogSubmitTool, Log, "Original command line: %ls", FCommandLine::Get());
	ConfigurePerforce();
	ConfigureCoreLimit();
	ConfigureTrace();
	UE_LOGF(LogSubmitTool, Log, "Modified command line: %ls", FCommandLine::Get());
	return FCommandLine::Get();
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

void FCmdLineParameters::ConfigurePerforce() const
{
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
	for (const FString& P4ConfigFilename : ConfigFilenames)
	{
		FString P4ConfigFilePath = FPaths::RootDir() / P4ConfigFilename;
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
	if (ServerAndPort.IsEmpty())
	{
		ServerAndPort = FPlatformMisc::GetEnvironmentVariable(TEXT("P4PORT"));
		FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4Server, " ", ServerAndPort));
	}
	if (UserName.IsEmpty())
	{
		UserName = FPlatformMisc::GetEnvironmentVariable(TEXT("P4USER"));
		FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4User, " ", UserName));
	}
	if (ClientName.IsEmpty())
	{
		ClientName = FPlatformMisc::GetEnvironmentVariable(TEXT("P4CLIENT"));;
		FCommandLine::Append(*WriteToString<128>(" -", FSubmitToolCmdLine::P4Client, " ", ClientName));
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

	bool bIsValid = true;
	for (const TSharedPtr<FCmdLineParameter>& Parameter : Parameters)
	{
		// ConfigurePerforce may have appended these empty.
		if (bHasJiraLogin
			&& (Parameter->Key == FSubmitToolCmdLine::P4Server || Parameter->Key == FSubmitToolCmdLine::P4Client || Parameter->Key == FSubmitToolCmdLine::P4User))
		{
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

	FString HeadlessOnlyValue;
	if (!bHasValidate && GetValue(FSubmitToolCmdLine::AcceptFailed, HeadlessOnlyValue))
	{
		UE_LOGF(LogSubmitTool, Error, "'-%ls' requires '-%ls'.", *FSubmitToolCmdLine::AcceptFailed, *FSubmitToolCmdLine::Validate);
		bIsValid = false;
	}

	if (!bHasValidate && GetValue(FSubmitToolCmdLine::AcceptIncompatibleFiles, HeadlessOnlyValue))
	{
		UE_LOGF(LogSubmitTool, Error, "'-%ls' requires '-%ls'.", *FSubmitToolCmdLine::AcceptIncompatibleFiles, *FSubmitToolCmdLine::Validate);
		bIsValid = false;
	}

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
			else if (Tokens[i + 1].IsEmpty() || Tokens[i + 1].StartsWith(TEXT("-")))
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