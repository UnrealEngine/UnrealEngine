// Copyright Epic Games, Inc. All Rights Reserved.

#include "CmdLineParameters.h"
#include "Logging/SubmitToolLog.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"

const FCmdLineParameters FCmdLineParameters::Instance = FCmdLineParameters();

FCmdLineParameters::FCmdLineParameters()
	: Parameters(FSubmitToolCmdLine::SubmitToolCmdLineArgs)
{
}

const TCHAR* FCmdLineParameters::InitializeParameters() const
{
	UE_LOG(LogSubmitTool, Log, TEXT("Original command line: %s"), FCommandLine::Get());
	ConfigureCoreLimit();
	ConfigureTrace();
	UE_LOG(LogSubmitTool, Log, TEXT("Modified command line: %s"), FCommandLine::Get());
	return FCommandLine::Get();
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
		FString TraceArgs = FString::Printf(TEXT(" -trace=cpu,log,bookmark,region,tasks -tracefile=\"%s\""), *TraceFile);
		FCommandLine::Append(*TraceArgs);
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

bool FCmdLineParameters::ValidateParameters() const
{
	const TCHAR* CommandLine = FCommandLine::Get();

	bool bIsValid = true;
	for (const TSharedPtr<FCmdLineParameter>& Parameter : Parameters)
	{
		if (Parameter->bIsRequired)
		{
			FString Key = Parameter->Key;
			if(!Key.EndsWith(TEXT(" ")))
			{
				Key += TEXT(" ");
			}

			FString Val;
			if (FParse::Value(CommandLine, *Key, Val))
			{
				if (Val.IsEmpty())
				{
					UE_LOG(LogSubmitTool, Error, TEXT("Command Line argument '-%s' has no value."), *Parameter->Key);
					bIsValid = false;
				}
				else if(!Parameter->IsValid(Val))
				{
					UE_LOG(LogSubmitTool, Error, TEXT("Command Line argument '-%s' value '%s' is invalid."), *Parameter->Key, *Val);
					bIsValid = false;
				}
			}
			else
			{
				UE_LOG(LogSubmitTool, Error, TEXT("Command Line missing '-%s' argument."), *Parameter->Key);
				bIsValid = false;
			}
		}
		else
		{
			// optional parameters must contain a value if they are present in the command line
			FString Val;
			if (!Parameter->bIsFlag && FParse::Value(CommandLine, *Parameter->Key, Val))
			{
				if (Val.IsEmpty())
				{
					UE_LOG(LogSubmitTool, Error, TEXT("Command Line argument '-%s' has no value."), *Parameter->Key);
					bIsValid = false;
				}
			}
		}
	}

	return bIsValid;
}

void FCmdLineParameters::LogParameters() const
{
	for (const TSharedPtr<FCmdLineParameter>& Parameter : Parameters)
	{
		UE_LOG(LogSubmitTool, Warning, TEXT("-%s\t%s"), *Parameter->Key, *Parameter->Description);
	}
}

const FCmdLineParameters& FCmdLineParameters::Get()
{
	return Instance;
}

bool FCmdLineParameters::Contains(const FString& InKey) const
{
	return FParse::Param(FCommandLine::Get(), *InKey);
}

bool FCmdLineParameters::GetValue(const FString& InKey, FString& OutValue) const
{
	const TCHAR* CommandLine = FCommandLine::Get();

	TArray<FString> Tokens;
	TArray<FString> Switches;
	FCommandLine::Parse(CommandLine, Tokens, Switches);
	const TSharedPtr<FCmdLineParameter>* Definition = Parameters.FindByPredicate([InKey](const TSharedPtr<FCmdLineParameter>& InCmdParam) { return InCmdParam->Key == InKey; });

	for (int i = 0; i < Switches.Num(); i++)
	{
		FString Switch = Switches[i];

		if (Switch.StartsWith(InKey, ESearchCase::IgnoreCase))
		{
			TArray<FString> SplitSwitch;
			if (2 == Switch.ParseIntoArray(SplitSwitch, TEXT("="), true))
			{
				OutValue = SplitSwitch[1];
				if (Definition)
				{
					(*Definition)->CustomParse(OutValue);
				}

				return true;
			}
		}
	}

	for(int i = 0; i < Tokens.Num(); i++)
	{
		if(Tokens[i].Equals(InKey, ESearchCase::IgnoreCase) && i + 1 < Tokens.Num())
		{
			OutValue = (*Definition)->bIsFlag ? TEXT("true") : Tokens[i + 1];
			if(Definition)
			{
				(*Definition)->CustomParse(OutValue);
			}
			return true;
		}
	}



	return false;
}
