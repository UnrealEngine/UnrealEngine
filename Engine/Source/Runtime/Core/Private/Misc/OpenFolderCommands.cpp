// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

// FPlatformProcess::ExploreFolder is only implemented on desktop platforms and is fatal elsewhere.
#if PLATFORM_DESKTOP && !UE_BUILD_SHIPPING

#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogMacros.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"

static void OpenFolderInFileExplorer(const FString& Dir)
{
	const FString AbsoluteDir = IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*Dir);
	if (IFileManager::Get().DirectoryExists(*AbsoluteDir))
	{
		FPlatformProcess::ExploreFolder(*AbsoluteDir);
	}
	else
	{
		UE_LOGF(LogCore, Warning, "Cannot open folder in file explorer, directory does not exist: %ls", *AbsoluteDir);
	}
}

static FAutoConsoleCommand GOpenLogFolderCmd(
	TEXT("OpenFolder.Log"),
	TEXT("Opens the current log file's location in the platform file explorer, selecting the log file if it exists on disk."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		// Flush so the lazily-created log file exists on disk before probing for it.
		GLog->Flush();

		const FString LogFile = IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*FPlatformOutputDevices::GetAbsoluteLogFilename());
		if (IFileManager::Get().FileSize(*LogFile) != INDEX_NONE)
		{
			FPlatformProcess::ExploreFolder(*LogFile);
		}
		else
		{
			OpenFolderInFileExplorer(FPaths::GetPath(LogFile));
		}
	}));

static FAutoConsoleCommand GOpenConfigFolderCmd(
	TEXT("OpenFolder.Config"),
	TEXT("Opens the project's Config folder in the platform file explorer."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		OpenFolderInFileExplorer(FPaths::ProjectConfigDir());
	}));

static FAutoConsoleCommand GOpenSavedFolderCmd(
	TEXT("OpenFolder.Saved"),
	TEXT("Opens the project's Saved folder in the platform file explorer."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		OpenFolderInFileExplorer(FPaths::ProjectSavedDir());
	}));

static FAutoConsoleCommand GOpenSourceFolderCmd(
	TEXT("OpenFolder.Source"),
	TEXT("Opens the project's Source folder in the platform file explorer."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		OpenFolderInFileExplorer(FPaths::GameSourceDir());
	}));

static FAutoConsoleCommand GOpenProjectFolderCmd(
	TEXT("OpenFolder.Project"),
	TEXT("Opens the project's root folder in the platform file explorer."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		OpenFolderInFileExplorer(FPaths::ProjectDir());
	}));

static FAutoConsoleCommand GOpenProfilingFolderCmd(
	TEXT("OpenFolder.Profiling"),
	TEXT("Opens the project's profiling output folder (Saved/Profiling) in the platform file explorer."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		OpenFolderInFileExplorer(FPaths::ProfilingDir());
	}));

static FAutoConsoleCommand GOpenScreenshotsFolderCmd(
	TEXT("OpenFolder.Screenshots"),
	TEXT("Opens the current platform's screenshot output folder (Saved/Screenshots/<Platform>) in the platform file explorer."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		OpenFolderInFileExplorer(FPaths::ScreenShotDir());
	}));

static FAutoConsoleCommand GOpenCrashesFolderCmd(
	TEXT("OpenFolder.Crashes"),
	TEXT("Opens the project's crash report folder (Saved/Crashes) in the platform file explorer."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
#if PLATFORM_MAC
		// Mac's crash handler writes reports under the engine's Saved dir rather than the project's (see MacPlatformMisc).
		OpenFolderInFileExplorer(FPaths::GameAgnosticSavedDir() / TEXT("Crashes"));
#else
		OpenFolderInFileExplorer(FPaths::ProjectSavedDir() / TEXT("Crashes"));
#endif
	}));

#endif // PLATFORM_DESKTOP && !UE_BUILD_SHIPPING
