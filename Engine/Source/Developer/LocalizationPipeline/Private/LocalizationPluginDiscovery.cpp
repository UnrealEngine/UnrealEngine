// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationPluginDiscovery.h"

#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationPluginDiscovery, Log, All);
namespace LocalizationPluginDiscoveryPrivate
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** Orders paths as UAT does: an ordinal comparison that ignores case by comparing in upper case, over paths written
	 * with backslashes. Lower case or forward slashes would put "Foo" and "FooBar", or "_" and letters, the other way. */
	static bool IsPathOrderedBefore(const FString& PathA, const FString& PathB)
	{
		auto Normalize = [](const TCHAR Char) -> uint32
		{
			return static_cast<uint32>(FChar::ToUpper(Char == TEXT('/') ? TEXT('\\') : Char));
		};

		const int32 CommonLength = FMath::Min(PathA.Len(), PathB.Len());
		for (int32 CharIndex = 0; CharIndex < CommonLength; ++CharIndex)
		{
			const uint32 CharA = Normalize(PathA[CharIndex]);
			const uint32 CharB = Normalize(PathB[CharIndex]);
			if (CharA != CharB)
			{
				return CharA < CharB;
			}
		}
		return PathA.Len() < PathB.Len();
	}

	/** The immediate subdirectories of a directory, in UAT's order, so the order does not depend on the file system. */
	static TArray<FString> GetSortedSubdirectories(const FString& Directory)
	{
		TArray<FString> Subdirectories;
		IFileManager::Get().IterateDirectory(*Directory, [&Subdirectories](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
		{
			if (bIsDirectory)
			{
				Subdirectories.Add(FilenameOrDirectory);
			}
			return true;
		});
		Subdirectories.Sort(&IsPathOrderedBefore);
		return Subdirectories;
	}

	/** The platforms this engine has, as UAT tells them: each one with a DataDrivenPlatformInfo.ini anywhere below the
	 * engine's Config, named for the directory it is in, or below a platform extension's Config, named for that
	 * platform. The Restricted folders count only through their platform extensions, as in UAT. */
	static TSet<FString> GetEnginePlatformNames(const FString& EngineDirectory)
	{
		TSet<FString> PlatformNames;
		IFileManager& FileManager = IFileManager::Get();

		TArray<FString> EngineConfigFiles;
		FileManager.FindFilesRecursive(EngineConfigFiles, *(EngineDirectory / TEXT("Config")), TEXT("DataDrivenPlatformInfo.ini"), /*Files*/true, /*Directories*/false);
		for (const FString& EngineConfigFile : EngineConfigFiles)
		{
			PlatformNames.Add(FPaths::GetCleanFilename(FPaths::GetPath(EngineConfigFile)));
		}

		TArray<FString> PlatformsDirectories = { EngineDirectory / TEXT("Platforms") };
		for (const FString& RestrictedDirectory : GetSortedSubdirectories(EngineDirectory / TEXT("Restricted")))
		{
			PlatformsDirectories.Add(RestrictedDirectory / TEXT("Platforms"));
		}

		for (const FString& PlatformsDirectory : PlatformsDirectories)
		{
			for (const FString& PlatformDirectory : GetSortedSubdirectories(PlatformsDirectory))
			{
				TArray<FString> PlatformConfigFiles;
				FileManager.FindFilesRecursive(PlatformConfigFiles, *(PlatformDirectory / TEXT("Config")), TEXT("DataDrivenPlatformInfo.ini"), /*Files*/true, /*Directories*/false);
				if (!PlatformConfigFiles.IsEmpty())
				{
					PlatformNames.Add(FPaths::GetCleanFilename(PlatformDirectory));
				}
			}
		}

		return PlatformNames;
	}

	/** BaseDirectory and its extension directories, in UAT's order. */
	static TArray<FString> GetExtensionDirectories(const FString& BaseDirectory)
	{
		TArray<FString> PlatformDirectories = GetSortedSubdirectories(BaseDirectory / TEXT("Platforms"));
		const TArray<FString> RestrictedDirectories = GetSortedSubdirectories(BaseDirectory / TEXT("Restricted"));
		for (const FString& RestrictedDirectory : RestrictedDirectories)
		{
			PlatformDirectories.Append(GetSortedSubdirectories(RestrictedDirectory / TEXT("Platforms")));
		}

		// Outside the engine, a platform the engine does not have was never synced, so its extensions are skipped. Compared
		// without a trailing slash, which EngineDir has and a path built by joining does not.
		FString EngineDirectory = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
		EngineDirectory.RemoveFromEnd(TEXT("/"));
		FString BaseDirectoryWithoutSlash = BaseDirectory;
		BaseDirectoryWithoutSlash.RemoveFromEnd(TEXT("/"));
		if (!PlatformDirectories.IsEmpty() && !FPaths::IsSamePath(BaseDirectoryWithoutSlash, EngineDirectory))
		{
			const TSet<FString> EnginePlatformNames = GetEnginePlatformNames(EngineDirectory);
			PlatformDirectories.RemoveAll([&EnginePlatformNames](const FString& PlatformDirectory)
			{
				return !EnginePlatformNames.Contains(FPaths::GetCleanFilename(PlatformDirectory));
			});
		}

		TArray<FString> ExtensionDirectories;
		ExtensionDirectories.Add(BaseDirectory);
		ExtensionDirectories.Append(MoveTemp(PlatformDirectories));
		ExtensionDirectories.Append(RestrictedDirectories);
		return ExtensionDirectories;
	}

	/** Whether a .ubtignore file hides the plugin, as it does from UBT: one in a directory between the scanned directory
	 * and the plugin's own, both excluded. UBT finds a .uplugin before it reads the .ubtignore beside it, so one in the
	 * plugin's own directory hides only what is below it, and the scanned directory's own is never read. */
	static bool IsIgnoredByUbt(const FString& PluginFilePath, const FString& PluginsDirectory)
	{
		IFileManager& FileManager = IFileManager::Get();
		FString Directory = FPaths::GetPath(FPaths::GetPath(PluginFilePath));
		while (FPaths::IsUnderDirectory(Directory, PluginsDirectory) && !FPaths::IsSamePath(Directory, PluginsDirectory))
		{
			if (FileManager.FileExists(*(Directory / TEXT(".ubtignore"))))
			{
				return true;
			}

			const FString ParentDirectory = FPaths::GetPath(Directory);
			if (ParentDirectory == Directory)
			{
				break;
			}
			Directory = ParentDirectory;
		}
		return false;
	}
}

bool DiscoverPlugins(const FString& BaseDirectory, const FString& SubDirectory, TArray<FDiscoveredPlugin>& OutPlugins)
{
	OutPlugins.Reset();

	IFileManager& FileManager = IFileManager::Get();
	bool bSucceeded = true;


	for (const FString& ExtensionDirectory : Private::GetExtensionDirectories(FPaths::ConvertRelativePathToFull(BaseDirectory)))
	{
		const FString PluginsDirectory = ExtensionDirectory / SubDirectory;
		if (!FileManager.DirectoryExists(*PluginsDirectory))
		{
			continue;
		}

		// Found in parallel, so sorted to give the same order on every run. The plugin manager's walk also skips folders
		// named Content, which UAT's does not; no plugin keeps its descriptor in one.
		TArray<FString> PluginFilePaths;
		IPluginManager::Get().FindPluginsUnderDirectory(PluginsDirectory, PluginFilePaths);
		PluginFilePaths.Sort(&Private::IsPathOrderedBefore);

		for (const FString& PluginFilePath : PluginFilePaths)
		{
			// Before reading it, so an ignored descriptor that does not parse cannot fail the run
			if (Private::IsIgnoredByUbt(PluginFilePath, PluginsDirectory))
			{
				continue;
			}

			FDiscoveredPlugin Plugin;
			FText FailReason;
			if (!Plugin.Descriptor.Load(PluginFilePath, FailReason))
			{
				UE_LOGFMT(LogLocalizationPluginDiscovery, Error, "Could not read the plugin descriptor '{pluginFile}': {reason}",
					("pluginFile", PluginFilePath),
					("reason", FailReason.ToString()),
					("id", LocalizationPluginDiscoveryPrivate::LocalizationLogIdentifier)
				);
				bSucceeded = false;
				continue;
			}

			// Part of its parent, found on its own. One with no parent at all is left out quietly, where UBT would stop:
			// it has no localization of its own to lose.
			if (Plugin.Descriptor.bIsPluginExtension)
			{
				continue;
			}

			// Every plugin, a second of one name included, as UAT lists them: mimicking UAT for now rather than doing better.
			// Each then gets a batch, while a name resolves to the first of it (see FGeneratedConfigFiles), in both paths.
			Plugin.Name = FPaths::GetBaseFilename(PluginFilePath);

			Plugin.FilePath = PluginFilePath;
			OutPlugins.Add(MoveTemp(Plugin));
		}
	}

	return bSucceeded;
}

}
