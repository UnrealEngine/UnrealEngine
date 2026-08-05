// Copyright Epic Games, Inc. All Rights Reserved.

#include "RequiredProgramMainCPPInclude.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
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
#include "UObject/NameTypes.h"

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

// A Program's FPaths::ProjectDir() resolves to Engine/Programs/<App>, so the -project's own config is not loaded
// by default. Point a Game config hierarchy explicitly at the -project's Config/ directory and read it into
// OutGameConfig. Returns false when no -project was supplied or the load failed.
static bool LoadProjectConfig(const FString& PlatformName, FConfigFile& OutGameConfig)
{
	const FString ProjectFilePath = FPaths::GetProjectFilePath();
	if (ProjectFilePath.IsEmpty())
	{
		UE_LOGF(LogLocResChunker, Error, "No project set; pass -project=<Project.uproject> so its DefaultGame.ini can be read.");
		return false;
	}

	const FString ProjectDir = FPaths::GetPath(ProjectFilePath);
	FConfigContext Context = FConfigContext::ReadIntoLocalFile(OutGameConfig, PlatformName);
	Context.ProjectRootDir   = ProjectDir / TEXT("");
	Context.ProjectConfigDir = ProjectDir / TEXT("Config/");
	return Context.Load(TEXT("Game"));
}

static int32 RunLocResChunker()
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FString ProjectId, OplogId, CookDir, PlatformName;
	if (!FParse::Value(CmdLine, TEXT("CookDir="), CookDir) || CookDir.IsEmpty() ||
		!FParse::Value(CmdLine, TEXT("OplogId="), OplogId) || OplogId.IsEmpty() ||
		!FParse::Value(CmdLine, TEXT("ProjectId="), ProjectId) || ProjectId.IsEmpty() ||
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
	if (!LoadProjectConfig(PlatformName, GameConfig))
	{
		return 1;
	}

	TIoStatusOr<UE::IoStore::Private::FChunkAssignment> AssignmentStatus = UE::IoStore::Private::FChunkAssignment::FromOplog(ProjectId, OplogId);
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

	const FString ProjectName = FPaths::GetBaseFilename(FPaths::GetProjectFilePath());
	return UE::LocalizationChunking::GenerateLocalizationByChunk(CookDir, ProjectName, ChunkPackages, NamedChunkNameToId, GameConfig);
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	// Mount -project, load its config (UProjectPackagingSettings + named-chunk section), discover plugins (needed by FLocalizationChunkDataGenerator) and initialize ICU
	if (int32 PreInitResult = GEngineLoop.PreInit(ArgC, ArgV))
	{
		return PreInitResult;
	}

	// Ensure the modules whose symbols/CDOs we use are loaded and their UObjects processed
	FModuleManager& ModuleManager = FModuleManager::Get();
	ModuleManager.LoadModule(TEXT("IoStoreUtilities"));
	ModuleManager.LoadModule(TEXT("Localization"));
	ModuleManager.LoadModule(TEXT("DeveloperToolSettings"));

	const int32 Result = RunLocResChunker();

	GLog->Flush();
	RequestEngineExit(TEXT("LocResChunker Exiting"));
	FEngineLoop::AppPreExit();
	ModuleManager.UnloadModulesAtShutdown();
	FEngineLoop::AppExit();

	return Result;
}
