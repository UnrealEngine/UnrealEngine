// Copyright Epic Games, Inc. All Rights Reserved.

#include "RequiredProgramMainCPPInclude.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"
#include "IO/IoStatus.h"
#include "IoStoreChunkAssignment.h"
#include "LocalizationChunkAssignment.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "ZenStoreHttpClient.h"

#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_APPLICATION(LocResChunker, "LocResChunker");

DEFINE_LOG_CATEGORY_STATIC(LogLocResChunker, Log, All);

/**
 * Build the named pak-chunk name->id map from config, mirroring a game's AssetManager chunk-id->name override.
 *
 * The config section is supplied via -NamedPakChunkConfigSection= so this engine-level tool stays game-agnostic;
 * the invoking game passes the section that holds its chunk-id->name override (i.e. its AssetManager settings
 * section). An empty section (or a platform/flag that disables the override) yields an empty map, i.e. numeric
 * pakchunkN only.
 */
static TMap<FString, int32> BuildNamedChunkNameToId(const FString& ConfigSection, const FString& PlatformName, const FConfigFile& GameConfig)
{
	TMap<FString, int32> Result;
	if (ConfigSection.IsEmpty())
	{
		return Result;
	}

	// The chunk-id->name override is enabled by the global flag, or when this platform is listed in PlatformEnabledNamedPakChunk
	bool bEnabled = false;
	GameConfig.GetBool(*ConfigSection, TEXT("bMapChunkIdToNamedPakChunk"), bEnabled);
	if (!bEnabled && !PlatformName.IsEmpty())
	{
		TArray<FString> PlatformEnabledNamedPakChunk;
		GameConfig.GetArray(*ConfigSection, TEXT("PlatformEnabledNamedPakChunk"), PlatformEnabledNamedPakChunk);
		bEnabled = PlatformEnabledNamedPakChunk.ContainsByPredicate(
			[&PlatformName](const FString& Platform) { return Platform.Equals(PlatformName, ESearchCase::IgnoreCase); });
	}
	if (!bEnabled)
	{
		return Result;
	}

	// ChunkToNameMapping is a config array of FChunkIdToStringConfig structs, serialized as "(ChunkId=N,Name=\"..\")".
	TArray<FString> ChunkToNameMapping;
	GameConfig.GetArray(*ConfigSection, TEXT("ChunkToNameMapping"), ChunkToNameMapping);
	for (const FString& Entry : ChunkToNameMapping)
	{
		int32 ChunkId = INDEX_NONE;
		FString Name;
		if (FParse::Value(*Entry, TEXT("ChunkId="), ChunkId) && FParse::Value(*Entry, TEXT("Name="), Name))
		{
			Result.Add(Name, ChunkId);
		}
	}

	UE_LOGF(LogLocResChunker, Display, "Loaded %d named pak-chunk mapping(s) from config section '%ls'", Result.Num(), *ConfigSection);
	return Result;
}

/**
 * Add the project's plugins to the discovered plugins.
 *
 * This tool boots the engine without the .uproject. The plugin manager therefore skips its scan for project plugins.
 * FLocalizationChunkDataGenerator needs the content root of each plugin to identify text that comes from plugin assets.
 * Without those content roots, FLocalizationChunkDataGenerator treats that text as non-asset text. It then puts all of
 * that text in the catch-all chunk, and in no other chunk.
 */
static void DiscoverProjectPlugins()
{
	IPluginManager& PluginManager = IPluginManager::Get();

	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());

	// GetExtensionDirs returns only the directories that exist. If there is no directory, this project has no plugins.
	// That condition is correct, so the function returns without a warning. A directory that exists but holds no
	// plugins is different. Perforce keeps a directory after a sync removes its files, and also when a sync never
	// fetched them. That state misroutes text, so the function must warn.
	const TArray<FString> PluginDirs = FPaths::GetExtensionDirs(ProjectDir, TEXT("Plugins"));
	if (PluginDirs.IsEmpty())
	{
		UE_LOGF(LogLocResChunker, Display, "Found no plugin directories under '%ls'. This project has no plugins to discover.", *ProjectDir);
		return;
	}

	for (const FString& PluginDir : PluginDirs)
	{
		PluginManager.AddPluginSearchPath(PluginDir, /*bRefresh*/false);
	}
	PluginManager.RefreshPluginsList();

	int32 NumProjectPlugins = 0;
	for (const TSharedRef<IPlugin>& Plugin : PluginManager.GetDiscoveredPlugins())
	{
		if (FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir()), ProjectDir))
		{
			++NumProjectPlugins;
		}
	}

	UE_CLOGF(NumProjectPlugins > 0, LogLocResChunker, Display, "Discovered %d project plugins under '%ls'.", NumProjectPlugins, *ProjectDir);
	UE_CLOGF(NumProjectPlugins == 0, LogLocResChunker, Warning, "Discovered %d plugin directories under '%ls', but no project plugins found. The chunker will put all text from plugin assets in the catch-all chunk.", PluginDirs.Num(), *ProjectDir);
}

static int32 RunLocResChunker(const FString& ProjectName)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FString ProjectId, OplogId, CookDir, PlatformName;
	// The ids are read without stopping at separators: the quotes UAT puts around them do not survive the launch, and a
	// shard oplog id ends in a parenthesised shard id.
	if (!FParse::Value(CmdLine, TEXT("CookDir="), CookDir) || CookDir.IsEmpty() ||
		!FParse::Value(CmdLine, TEXT("OplogId="), OplogId, /*bShouldStopOnSeparator*/ false) || OplogId.IsEmpty() ||
		!FParse::Value(CmdLine, TEXT("ProjectId="), ProjectId, /*bShouldStopOnSeparator*/ false) || ProjectId.IsEmpty() ||
		!FParse::Value(CmdLine, TEXT("Platform="), PlatformName) || PlatformName.IsEmpty())
	{
		UE_LOGF(LogLocResChunker, Error, "");
		UE_LOGF(LogLocResChunker, Error, "LocResChunker - split a cook's localization data into per-chunk LocRes/LocMeta from the oplog chunk assignment.");
		UE_LOGF(LogLocResChunker, Error, "Run with -project=<Project.uproject> plus:");
		UE_LOGF(LogLocResChunker, Error, "    -ProjectId=<zen project id>          (Required; Zen project id for the cook platform)");
		UE_LOGF(LogLocResChunker, Error, "    -OplogId=<zen oplog id>              (Required; Zen oplog id for the cook platform)");
		UE_LOGF(LogLocResChunker, Error, "    -CookDir=<cook output dir>           (Required)");
		UE_LOGF(LogLocResChunker, Error, "    -Platform=<IniPlatformName>          (Required; the cook's target platform, e.g. Windows)");
		UE_LOGF(LogLocResChunker, Error, "    -NamedPakChunkConfigSection=<sect>   (Optional; config section holding the chunk-id->name override)");
		UE_LOGF(LogLocResChunker, Error, "    -COOKCULTURES=en+fr+de+...           (Optional; overrides CulturesToStage)");
		return 1;
	}

	FString NamedPakChunkConfigSection;
	FParse::Value(CmdLine, TEXT("NamedPakChunkConfigSection="), NamedPakChunkConfigSection);

	FConfigFile GameConfig;
	FConfigContext Context = FConfigContext::ReadIntoLocalFile(GameConfig, PlatformName);
	if (!Context.Load(TEXT("Game")))
	{
		UE_LOGF(LogLocResChunker, Error, "Failed to load the Game config hierarchy for platform '%ls' from '%ls'.", *PlatformName, *Context.ProjectConfigDir);
		return 1;
	}

	// The cook's ue.projectstore names the zenserver holding the oplog; the command line ids say which oplog.
	UE::FZenProjectStoreInfo ProjectStoreInfo;
	TUniquePtr<UE::FZenStoreHttpClient> ZenStoreClient =
		UE::FZenProjectStoreInfo::Load(*FPaths::Combine(CookDir, TEXT("ue.projectstore")), ProjectStoreInfo)
		? ProjectStoreInfo.CreateClient()
		: MakeUnique<UE::FZenStoreHttpClient>();

	TIoStatusOr<UE::IoStore::Private::FChunkAssignment> AssignmentStatus = UE::IoStore::Private::FChunkAssignment::FromOplog(*ZenStoreClient, ProjectId, OplogId);
	if (!AssignmentStatus.IsOk())
	{
		UE_LOGF(LogLocResChunker, Error, "Failed to read chunk assignment from oplog %ls.%ls: %ls", *ProjectId, *OplogId, *AssignmentStatus.Status().ToString());
		return 1;
	}

	const TMap<FString, TArray<FName>> ChunkPackages = AssignmentStatus.ConsumeValueOrDie().ToChunkPackageMap();
	if (ChunkPackages.IsEmpty())
	{
		UE_LOGF(LogLocResChunker, Warning, "No chunk assignments found in oplog %ls.%ls", *ProjectId, *OplogId);
		return 0;
	}

	const TMap<FString, int32> NamedChunkNameToId = BuildNamedChunkNameToId(NamedPakChunkConfigSection, PlatformName, GameConfig);

	return UE::LocalizationChunking::GenerateLocalizationByChunk(CookDir, ProjectName, ChunkPackages, NamedChunkNameToId, GameConfig);
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	// A Program's FPaths::ProjectDir() defaults to Engine/Programs/<App>, but the localization gather data
	// (Content/Localization/<Target>) and per-target config live under the -project=.
	// Point the engine at the -project's directory before PreInit (before ProjectDir() is first cached) so that paths correctly resolved.
	const FString CmdLine = FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr);
	FString ProjectPath;
	if (!FParse::Value(*CmdLine, TEXT("project="), ProjectPath) || ProjectPath.IsEmpty())
	{
		UE_LOGF(LogLocResChunker, Error, "No project set; pass -project=<Project.uproject> so its DefaultGame.ini can be read.");
		return 1;
	}

	const FString ProjectFileDir = FPaths::GetPath(ProjectPath);
	if (!ProjectFileDir.IsEmpty())
	{
		FPlatformMisc::SetOverrideProjectDir(FPaths::CreateStandardFilename(ProjectFileDir) / TEXT(""));
	}

	// Derive the project name from the arg directly rather than FPaths::GetProjectFilePath(): we deliberately do
	// NOT set the project file path (see below), so GetProjectFilePath() would be empty.
	const FString ProjectName = FPaths::GetBaseFilename(ProjectPath);

	// Boot the engine WITHOUT handing it the .uproject. Setting the project *file* path (which -project does) makes
	// PreInit load the project descriptor (LaunchEngineLoop LoadProjectFile), and the PluginManager then hard-requires
	// every plugin the project enables to exist on disk as a loose .uplugin
	FString PreInitCmdLine;
	for (int32 ArgIndex = 1; ArgIndex < ArgC; ++ArgIndex)
	{
		const FString Arg = ArgV[ArgIndex];
		if (Arg.StartsWith(TEXT("-project="), ESearchCase::IgnoreCase))
		{
			continue;
		}
		if (!PreInitCmdLine.IsEmpty())
		{
			PreInitCmdLine += TEXT(" ");
		}
		int32 EqualsIndex = INDEX_NONE;
		if (Arg.Contains(TEXT(" ")) && Arg.FindChar(TEXT('='), EqualsIndex))
		{
			// Re-quote the value of key=value args that contain spaces (OS argv splitting already stripped quotes).
			PreInitCmdLine += FString::Printf(TEXT("%s=\"%s\""), *Arg.Left(EqualsIndex), *Arg.RightChop(EqualsIndex + 1));
		}
		else if (Arg.Contains(TEXT(" ")))
		{
			PreInitCmdLine += FString::Printf(TEXT("\"%s\""), *Arg);
		}
		else
		{
			PreInitCmdLine += Arg;
		}
	}

	// Load config (UProjectPackagingSettings + named-chunk section), discover engine plugins and initialize ICU
	if (int32 PreInitResult = GEngineLoop.PreInit(*PreInitCmdLine))
	{
		return PreInitResult;
	}

	DiscoverProjectPlugins();

	// Ensure the modules whose symbols/CDOs we use are loaded and their UObjects processed
	FModuleManager& ModuleManager = FModuleManager::Get();
	ModuleManager.LoadModule(TEXT("IoStoreUtilities"));
	ModuleManager.LoadModule(TEXT("Localization"));
	ModuleManager.LoadModule(TEXT("DeveloperToolSettings"));

	const int32 Result = RunLocResChunker(ProjectName);

	GLog->Flush();
	RequestEngineExit(TEXT("LocResChunker Exiting"));
	FEngineLoop::AppPreExit();
	ModuleManager.UnloadModulesAtShutdown();
	FEngineLoop::AppExit();

	return Result;
}
