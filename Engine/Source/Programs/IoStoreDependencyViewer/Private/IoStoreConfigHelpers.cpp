// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreConfigHelpers.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"

DEFINE_LOG_CATEGORY_STATIC(LogIoStoreConfig, Log, All);

namespace IoStoreConfig
{
	bool FindZenExePath(FString& OutPath)
	{
		// Priority 1: Config setting (Engine.ini [IoStoreDependencyViewer] ZenExePath)
		FString CustomZenPath;
		if (GConfig && GConfig->GetString(TEXT("IoStoreDependencyViewer"), TEXT("ZenExePath"), CustomZenPath, GEngineIni))
		{
			OutPath = FPaths::ConvertRelativePathToFull(CustomZenPath);
			UE_LOG(LogIoStoreConfig, Log, TEXT("Using zen.exe path from config: %s"), *OutPath);
			return true;
		}

		// Priority 2: Same directory as executable
		FString ExeDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
		OutPath = FPaths::Combine(ExeDir, TEXT("zen.exe"));

		if (!FPaths::FileExists(OutPath))
		{
			// Priority 3: Check -projectdir= command line argument
			FString ProjectDir;
			if (FParse::Value(FCommandLine::Get(), TEXT("projectdir="), ProjectDir))
			{
				ProjectDir = FPaths::ConvertRelativePathToFull(ProjectDir);
				OutPath = FPaths::Combine(ProjectDir, TEXT("Engine"), TEXT("Binaries"), TEXT("Win64"), TEXT("zen.exe"));
				UE_LOG(LogIoStoreConfig, Log, TEXT("Checking for zen.exe using -projectdir: %s"), *OutPath);
			}
		}

		return true;
	}

	bool FindOidcTokenExePath(FString& OutPath, const FString& ZenExePath)
	{
		// Priority 1: Config setting (Engine.ini [IoStoreDependencyViewer] OidcTokenExePath)
		FString CustomOidcPath;
		if (GConfig && GConfig->GetString(TEXT("IoStoreDependencyViewer"), TEXT("OidcTokenExePath"), CustomOidcPath, GEngineIni))
		{
			OutPath = FPaths::ConvertRelativePathToFull(CustomOidcPath);
			UE_LOG(LogIoStoreConfig, Log, TEXT("Using OidcToken.exe path from config: %s"), *OutPath);
			return true;
		}

		// Priority 2: Standard Unreal Engine location relative to executable
		OutPath = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPlatformProcess::BaseDir(), TEXT(".."), TEXT("DotNET"), TEXT("OidcToken"), TEXT("win-x64"), TEXT("OidcToken.exe")));

		if (!FPaths::FileExists(OutPath))
		{
			// Priority 3: Check -projectdir= for OidcToken.exe
			FString ProjectDir;
			bool bCheckedProjectDir = FParse::Value(FCommandLine::Get(), TEXT("projectdir="), ProjectDir);
			if (bCheckedProjectDir)
			{
				ProjectDir = FPaths::ConvertRelativePathToFull(ProjectDir);
				OutPath = FPaths::Combine(ProjectDir, TEXT("Engine"), TEXT("Binaries"), TEXT("DotNET"), TEXT("OidcToken"), TEXT("win-x64"), TEXT("OidcToken.exe"));
				UE_LOG(LogIoStoreConfig, Log, TEXT("OidcToken.exe not found in standard location, checking -projectdir: %s"), *OutPath);
			}

			if (!FPaths::FileExists(OutPath))
			{
				// Priority 4: Same directory as zen.exe (only if zen.exe path provided and exists)
				if (!ZenExePath.IsEmpty() && FPaths::FileExists(ZenExePath))
				{
					FString ZenDir = FPaths::GetPath(ZenExePath);
					OutPath = FPaths::Combine(ZenDir, TEXT("OidcToken.exe"));
					if (bCheckedProjectDir)
					{
						UE_LOG(LogIoStoreConfig, Log, TEXT("OidcToken.exe not found in project directory, checking zen.exe directory: %s"), *OutPath);
					}
					else
					{
						UE_LOG(LogIoStoreConfig, Log, TEXT("OidcToken.exe not found in standard location, checking zen.exe directory: %s"), *OutPath);
					}
				}
			}
		}

		return true;
	}

	bool ValidateZenExe(const FString& ZenExePath, bool bShowDialog)
	{
		if (FPaths::FileExists(ZenExePath))
		{
			return true;
		}

		// zen.exe not found
		UE_LOG(LogIoStoreConfig, Error, TEXT("zen.exe not found at: %s"), *ZenExePath);
		UE_LOG(LogIoStoreConfig, Error, TEXT("Cannot proceed without zen.exe. Please:"));
		UE_LOG(LogIoStoreConfig, Error, TEXT("  1. Place zen.exe in %s, or"), *FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir()));
		UE_LOG(LogIoStoreConfig, Error, TEXT("  2. Set ZenExePath in Engine.ini [IoStoreDependencyViewer] section"));

		if (bShowDialog)
		{
			FMessageDialog::Open(EAppMsgType::Ok,
				FText::FromString(FString::Printf(
					TEXT("zen.exe not found at:\n%s\n\nCannot proceed without zen.exe.\n\nPlease place zen.exe in the application directory or configure ZenExePath in Engine.ini."),
					*ZenExePath)));
		}

		return false;
	}

	bool ValidateOidcTokenExe(const FString& OidcExePath, bool bShowWarning)
	{
		if (FPaths::FileExists(OidcExePath))
		{
			return true;
		}

		// OidcToken.exe not found - warning only (not fatal)
		if (bShowWarning)
		{
			UE_LOG(LogIoStoreConfig, Warning, TEXT("OidcToken.exe not found at: %s"), *OidcExePath);
			UE_LOG(LogIoStoreConfig, Warning, TEXT("Cloud authentication may fail without OidcToken.exe"));
			UE_LOG(LogIoStoreConfig, Warning, TEXT("Continuing anyway - zen.exe may handle authentication internally"));
		}

		return false;
	}

	FString EscapeCommandLineArgument(const FString& Argument)
	{
		FString Result;
		Result.Reserve(Argument.Len() * 2);

		for (int32 i = 0; i < Argument.Len(); ++i)
		{
			int32 NumBackslashes = 0;

			// Count consecutive backslashes
			while (i < Argument.Len() && Argument[i] == TEXT('\\'))
			{
				++NumBackslashes;
				++i;
			}

			if (i == Argument.Len())
			{
				// Trailing backslashes before the closing quote - must be doubled
				for (int32 j = 0; j < NumBackslashes * 2; ++j)
				{
					Result.AppendChar(TEXT('\\'));
				}
				break;
			}
			else if (Argument[i] == TEXT('"'))
			{
				// Backslashes before a quote - double them and escape the quote
				// (numBackslashes * 2 + 1) backslashes, then the quote
				for (int32 j = 0; j < NumBackslashes * 2 + 1; ++j)
				{
					Result.AppendChar(TEXT('\\'));
				}
				Result.AppendChar(TEXT('"'));
			}
			else
			{
				// Normal character - backslashes are literal
				for (int32 j = 0; j < NumBackslashes; ++j)
				{
					Result.AppendChar(TEXT('\\'));
				}
				Result.AppendChar(Argument[i]);
			}
		}

		return Result;
	}
}
