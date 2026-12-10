// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/CommandLineStartup.h"

#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProperties.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/BootProfiling.h"

namespace UE::CommandLine
{

void AppendEnvironment()
{
	// Avoiding potential exploits by not exposing command line overrides in the shipping games.
#if !UE_BUILD_SHIPPING && WITH_EDITORONLY_DATA
	FString Env = FPlatformMisc::GetEnvironmentVariable(TEXT("UE-CmdLineArgs")).TrimStart();
	if (Env.Len())
	{
		UE_LOGF(LogInit, Log, "Inserting commandline from UE-CmdLineArgs: %ls", *Env);

		// Append the command line environment after inserting a space as we can't set it in the
		// environment.
		FCommandLine::Append(TEXT(" -EnvAfterHere "));
		FCommandLine::Append(*Env);
	}
#endif
}

#if !UE_BUILD_SHIPPING
static bool ExpandAliases(const FConfigFile& Config, TArray<FString>& PrevExpansions)
{
	bool bChanged = false;

	if (const FConfigSection* Section = Config.FindSection(TEXT("CommandLineAliases")))
	{
		TArray<FString> Tokens;
		{
			const TCHAR* Stream = FCommandLine::Get();
			FString NextToken;
			while (FParse::Token(Stream, NextToken, false))
			{
				Tokens.Add(NextToken);
			}
		}

		for (FConfigSection::TConstIterator ConfigIt(*Section); ConfigIt; ++ConfigIt)
		{
			FString Key = FString("-") + ConfigIt.Key().ToString();
			TArray<FString>::TIterator TokenIt(Tokens);
			while (TokenIt)
			{
				if (PrevExpansions.Contains(*TokenIt))
				{
					TokenIt.RemoveCurrent();
					bChanged = true;
					continue;
				}

				if (*TokenIt == Key)
				{
					PrevExpansions.Add(MoveTemp(*TokenIt));
					*TokenIt = ConfigIt.Value().GetValue();
					bChanged = true;
				}

				++TokenIt;
			}
		}

		if (bChanged)
		{
			FString NewCommandLine = FString::Join(Tokens, TEXT(" "));
			FCommandLine::Set(*NewCommandLine);
		}
	}
	return bChanged;
}

static bool ExpandFiles(TArray<FString>& PrevExpansions)
{
	bool bChanged = false;

	auto RemoveExpansion = [&bChanged]()
	{
		FString NewCommandLine = FCommandLine::Get();
		FString Left;
		FString Right;
		if (NewCommandLine.Split(TEXT("-CmdLineFile="), &Left, &Right))
		{
			FString NextToken;
			const TCHAR* Stream = *Right;
			if (FParse::Token(Stream, NextToken, /*bUseEscape=*/ false))
			{
				Right = FString(Stream);
			}

			NewCommandLine = Left + TEXT(" ") + Right;
			NewCommandLine.TrimStartAndEndInline();
			FCommandLine::Set(*NewCommandLine);
			bChanged = true;
		}
	};

	auto TryProcessFile = [&RemoveExpansion, &bChanged](const FString& InFilePath)
	{
		FString FileCmds;
		if (FFileHelper::LoadFileToString(FileCmds, *InFilePath))
		{
			UE_LOGF(LogInit, Log, "Inserting commandline from file: %ls, %ls", *InFilePath, *FileCmds);

			FileCmds = FileCmds.TrimStartAndEnd();
			if (FileCmds.Len() == 0)
			{
				RemoveExpansion();
				return true;
			}

			FString NewCommandLine = FCommandLine::Get();
			FString Left;
			FString Right;
			if (NewCommandLine.Split(TEXT("-CmdLineFile="), &Left, &Right))
			{
				FString NextToken;
				const TCHAR* Stream = *Right;
				if (FParse::Token(Stream, NextToken, /*bUseEscape=*/ false))
				{
					Right = FString(Stream);
				}

				NewCommandLine = Left + TEXT(" ") + FileCmds + TEXT(" ") + Right;
				NewCommandLine.TrimStartAndEndInline();
				FCommandLine::Set(*NewCommandLine);
				bChanged = true;
				return true;
			}
		}

		return false;
	};

	FString CmdLineFile;
	while (FParse::Value(FCommandLine::Get(), TEXT("-CmdLineFile="), CmdLineFile))
	{
		if (!CmdLineFile.EndsWith(TEXT(".txt")))
		{
			UE_LOGF(LogInit, Warning, "Can only load commandline files ending with .txt, can't load: %ls", *CmdLineFile);
			RemoveExpansion();
			continue;
		}

		if (PrevExpansions.Contains(CmdLineFile))
		{
			// If already expanded, just remove it
			RemoveExpansion();
			continue;
		}

		bool bFoundFile = TryProcessFile(CmdLineFile);
		if (!bFoundFile && FPaths::ProjectDir().Len() > 0)
		{
			const FString ProjectDir = FPaths::ProjectDir();
			bFoundFile = TryProcessFile(ProjectDir + CmdLineFile);
			if (!bFoundFile)
			{
				const FString ProjectPluginsDir = ProjectDir + TEXT("Plugins/");
				IFileManager::Get().IterateDirectory(*ProjectPluginsDir, [&](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
				{
					if (bIsDirectory && TryProcessFile(FString(FilenameOrDirectory) + TEXT("/") + CmdLineFile))
					{
						bFoundFile = true;
						return false;
					}
					return true;
				});
			}
		}

		if (!bFoundFile)
		{
			UE_LOGF(LogInit, Warning, "Failed to load commandline file '%ls'.", *CmdLineFile);
			RemoveExpansion();
			continue;
		}

		PrevExpansions.Add(MoveTemp(CmdLineFile));
	}
	return bChanged;
}
#endif // !UE_BUILD_SHIPPING

void ExpandAliasesAndFiles()
{
	// Avoiding potential exploits by not exposing command line overrides in the shipping games.
#if !UE_BUILD_SHIPPING
	SCOPED_BOOT_TIMING("Command Line Adjustments");

	FConfigFile AliasesConfigFile;
	if (FPaths::ProjectDir().Len() > 0)
	{
		// Pass EngineIntermediateDir as GeneratedConfigDir of FPaths::GeneratedConfigDir() so that saved directory is not cached before -saveddir argument can be added
		FConfigCacheIni::LoadExternalIniFile(AliasesConfigFile, TEXT("CommandLineAliases"), nullptr, *FPaths::Combine(FPaths::ProjectDir(), TEXT("Config")),
											 /*bIsBaseIniName=*/ false,
											 /*Platform=*/ nullptr,
											 /*bForceReload=*/ false,
											 /*bWriteDestIni=*/ false,
											 /*bAllowGeneratedIniWhenCooked=*/ true,
											 /*GeneratedConfigDir=*/ *FPaths::EngineIntermediateDir());
	}

	TArray<FString> PrevAliasExpansions;
	TArray<FString> PrevFileExpansions;

	for (;;)
	{
		const bool bExpandedAliases = ExpandAliases(AliasesConfigFile, PrevAliasExpansions);
		const bool bExpandedFiles = ExpandFiles(PrevFileExpansions);
		if (!bExpandedAliases && !bExpandedFiles)
		{
			break;
		}
	}
#endif
}

bool ParseProject(const TCHAR* CommandLine, FString& OutProjectFilePath, FString& OutProjectName)
{
	const TCHAR* ProjectExtension = TEXT("uproject");

	FString ProjectFilePathOption;
	const bool bHasProjectOption = FParse::Value(CommandLine, TEXT("project="), ProjectFilePathOption);
	FString FirstToken = FParse::Token(CommandLine, false);
	FirstToken.TrimStartInline();

	OutProjectFilePath.Reset();
	OutProjectName.Reset();

	if ((!FirstToken.IsEmpty() && !FirstToken.StartsWith(TEXT("-"))) || bHasProjectOption)
	{
		FString ProjectFilePath = ProjectFilePathOption.IsEmpty() ? MoveTemp(FirstToken) : MoveTemp(ProjectFilePathOption);
		if (FPaths::GetExtension(ProjectFilePath) == ProjectExtension)
		{
			OutProjectName = FPaths::GetBaseFilename(ProjectFilePath);
			OutProjectFilePath = MoveTemp(ProjectFilePath);
			return true;
		}
		if (FPaths::IsRelative(ProjectFilePath) && !FPlatformProperties::IsMonolithicBuild() && !FPlatformProperties::IsMergedModulesBuild())
		{
			OutProjectName = MoveTemp(ProjectFilePath);
			OutProjectFilePath = FPaths::Combine(FPaths::RootDir(), OutProjectName, OutProjectName + TEXT(".") + ProjectExtension);
			return true;
		}
	}
	return false;
}

TArray<FString> Tokenize(const TCHAR* CommandLine, bool bRetainQuotes)
{
	TArray<FString> Tokens;

	while (*CommandLine)
	{
		FString Token;

		// skip over whitespace to look for a quote
		while (FChar::IsWhitespace(*CommandLine))
		{
			CommandLine++;
		}

		// FParse::Token removes the quotes around a token, so put them back when they are to be kept
		if (bRetainQuotes && (*CommandLine == TEXT('"')))
		{
			FParse::Token(CommandLine, Token, 0);
			Token = FString::Printf(TEXT("\"%s\""), *Token);
		}
		else
		{
			FParse::Token(CommandLine, Token, 0);
			Token.TrimStartAndEndInline();
		}

		if (!Token.IsEmpty())
		{
			Tokens.Add(MoveTemp(Token));
		}
	}

	return Tokens;
}

} // namespace UE::CommandLine
