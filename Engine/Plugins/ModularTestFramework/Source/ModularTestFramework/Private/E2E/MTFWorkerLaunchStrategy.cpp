// Copyright Epic Games, Inc. All Rights Reserved.

#include "E2E/MTFWorkerLaunchStrategy.h"

#include "E2E/MTFEnv.h"
#include "E2E/MTFProjectSettings.h"
#include "GameFramework/GameModeBase.h"
#include "GameMapsSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/ThreadSafeCounter.h"
#include "ModularTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace UE::MTF::E2E
{
	const FName NAME_Server(TEXT("Server"));

	FName ClientRoleName(int32 ClientIndex)
	{
		return FName(*FString::Printf(TEXT("Client%d"), ClientIndex));
	}

	static FString GetCookedWorkerExeOverride(bool bServer)
	{
		const TCHAR* const OverrideKey = bServer ? TEXT("MTF.E2E.CookedServerExe=") : TEXT("MTF.E2E.CookedClientExe=");

		FString CookedExe;
		FParse::Value(FCommandLine::Get(), OverrideKey, CookedExe);
		return CookedExe;
	}

	// -basedir lets a source-tree cooked binary mount staged paks without re-cooking.
	static FString GetCookedWorkerBaseDirArg(bool bServer)
	{
		const TCHAR* const BaseDirKey = bServer ? TEXT("MTF.E2E.CookedServerBaseDir=") : TEXT("MTF.E2E.CookedClientBaseDir=");

		FString BaseDir;
		if (FParse::Value(FCommandLine::Get(), BaseDirKey, BaseDir) && !BaseDir.IsEmpty())
		{
			return FString::Printf(TEXT(" -basedir=\"%ls\""), *BaseDir);
		}

		return FString();
	}

	FString GetWorkerExecutable(FName RoleTag)
	{
		// Cooked workers are all-or-nothing: an editor (-game) client cannot reliably connect to a cooked dedicated server, and the two would run content-version-skewed. Fail fast on a half-set config.
		const bool bServerExeSet = !GetCookedWorkerExeOverride(/*bServer=*/true).IsEmpty();
		const bool bClientExeSet = !GetCookedWorkerExeOverride(/*bServer=*/false).IsEmpty();
		checkf(bServerExeSet == bClientExeSet, TEXT("MTF cooked-worker exes must be set for both roles or neither: -MTF.E2E.CookedServerExe=%ls -MTF.E2E.CookedClientExe=%ls"), bServerExeSet ? TEXT("set") : TEXT("<unset>"), bClientExeSet ? TEXT("set") : TEXT("<unset>"));

		const FString CookedExe = GetCookedWorkerExeOverride(RoleTag == NAME_Server);
		return CookedExe.IsEmpty() ? FPlatformProcess::ExecutablePath() : CookedExe;
	}

	void ParseServerMapURL(const FString& MapURL, FString& OutShortMapName, FString& OutGameModePath)
	{
		FString TargetMapName = MapURL;
		int32 QueryIndex = INDEX_NONE;
		if (TargetMapName.FindChar(TEXT('?'), QueryIndex))
		{
			TargetMapName.LeftInline(QueryIndex);
		}
		OutShortMapName = FPackageName::GetShortName(TargetMapName);

		OutGameModePath.Reset();
		const FString GameKey = TEXT("?Game=");
		const int32 GameKeyIndex = MapURL.Find(GameKey, ESearchCase::IgnoreCase);

		if (GameKeyIndex != INDEX_NONE)
		{
			OutGameModePath = MapURL.RightChop(GameKeyIndex + GameKey.Len());
			int32 NextOptionIndex = INDEX_NONE;
			if (OutGameModePath.FindChar(TEXT('?'), NextOptionIndex))
			{
				OutGameModePath.LeftInline(NextOptionIndex);
			}
		}
	}

	bool WillServerTravelForConfigure(const FMTFServerTravelPredictionInputs& Inputs, const FString& ServerMapURL)
	{
		// Empty MapURL means stay on the current map by worker contract.
		if (ServerMapURL.IsEmpty())
		{
			return false;
		}

		if (!Inputs.bHasWireSession)
		{
			return true;
		}

		if (Inputs.bSessionEmptied)
		{
			return true;
		}

		// A stale advertisement cache could under-predict and leave a client connected under a travel; workers publish every 0.5s, so anything older reads as unknown.
		constexpr double FreshAdvertisementSeconds = 2.0;
		if (Inputs.SecondsSinceAdvertisement > FreshAdvertisementSeconds)
		{
			return true;
		}

		// The worker only skips its travel when its world is live-settled; an unsettled match still travels, so predict travel and take clients out first.
		if (!Inputs.bSettled)
		{
			return true;
		}

		if (!Inputs.bHasCurrentWorld)
		{
			return true;
		}

		// Shared parse with HandleConfigure so the prediction can never under-shoot the worker's decision.
		FString TargetMapName;
		FString TargetGameModePath;
		ParseServerMapURL(ServerMapURL, TargetMapName, TargetGameModePath);

		const bool bMapMatches = Inputs.CurrentMapName.Equals(TargetMapName, ESearchCase::IgnoreCase);
		const bool bGameModeMatches = !TargetGameModePath.IsEmpty() && Inputs.CurrentGameModePath.Equals(TargetGameModePath, ESearchCase::IgnoreCase);

		return !bMapMatches || !bGameModeMatches;
	}

	FString BuildServerURL(const FMTFResolvedRoleConfig& Resolved)
	{
		checkf(!Resolved.Map.IsEmpty(), TEXT("ResolveMTFRoleConfig must never return empty Map"));
		checkf(Resolved.GameMode != nullptr, TEXT("ResolveMTFRoleConfig must never return null GameMode"));

		return FString::Printf(TEXT("%ls?listen?Game=%ls"), *Resolved.Map, *Resolved.GameMode->GetPathName());
	}

	// Per-role worker log routing. Empty when the arg is absent, preserving the engine-default single-log behavior for standalone runs.
	// A monotonic spawn index keeps the path unique per spawned process.
	// The warm pool reuses and respawns the same role tag across a run, and -abslog truncates (backing up to a timestamped copy) on reuse.
	static FString WorkerAbsLogArg(const FString& RoleName)
	{
		FString WorkerLogDir;
		if (!FParse::Value(FCommandLine::Get(), TEXT("MTF.WorkerLogDir="), WorkerLogDir) || WorkerLogDir.IsEmpty())
		{
			return FString();
		}

		static FThreadSafeCounter SpawnCounter;
		const int32 SpawnIndex = SpawnCounter.Increment();

		const FString WorkerLogPath = FPaths::ConvertRelativePathToFull(WorkerLogDir / FString::Printf(TEXT("%ls-%d.log"), *RoleName, SpawnIndex));
		return FString::Printf(TEXT(" -abslog=\"%ls\""), *WorkerLogPath);
	}

	static FString WorkerAssetRegistryArgs()
	{
		// Gather defaults to synchronous in -game/-server processes; a cold worker grinds the full scan on the game thread long enough to trip Gauntlet's no-activity abort.
		FString Args = TEXT(" -AssetGatherSync=False");

		// Forward the controller's warm AR cache read-only so the worker reads it instead of cold-gathering the full project.
		FString CacheRoot;
		if (FParse::Value(FCommandLine::Get(), TEXT("AssetRegistryCacheRootFolder="), CacheRoot) && !CacheRoot.IsEmpty())
		{
			Args += FString::Printf(TEXT(" -AssetRegistryCacheRootFolder=\"%ls\" -NoAssetRegistryCacheWrite"), *CacheRoot);
		}

		return Args;
	}

	static FString CommonWorkerArgs(const FGuid& SessionGuid, const FString& RoleName)
	{
		// -nomcp: the online stack can disconnect mid-connect.
		const FString GuidStr = SessionGuid.ToString(EGuidFormats::Digits);
		const uint32 ParentPid = FPlatformProcess::GetCurrentProcessId();

		// Propagate either the explicit scale or the suppression flag to the worker process.
		FString TimeoutArg;
		if (UE::MTF::AreTimeoutsSuppressed())
		{
			TimeoutArg = TEXT(" -MTF.NoTimeouts");
		}
		else
		{
			const double Scale = UE::MTF::GetEffectiveTimeoutScale();
			if (Scale != 1.0)
			{
				TimeoutArg = FString::Printf(TEXT(" -MTF.TimeoutScale=%.4f"), Scale);
			}
		}

		TArray<FString> Companions;
		for (const FModularTestUnresolvedPluginRef& Ref : UE::MTF::GetActiveTestCompanionPlugins())
		{
			Companions.Add(Ref.ToString());
		}
		// FParse::Value stops at unquoted commas; quoting routes through ParseQuotedString so the worker reads the full list.
		const FString CompanionsArg = Companions.IsEmpty() ? FString() : FString::Printf(TEXT(" -MTF.E2EWorker.TestCompanions=\"%ls\""), *FString::Join(Companions, TEXT(",")));

		const FString AbsLogArg = WorkerAbsLogArg(RoleName);

		return FString::Printf(TEXT("-nomcp -NoTimeouts -messaging -MTF.E2EWorker=%ls -MTF.E2EWorker.ParentPid=%u%ls%ls%ls%ls -NullRHI -NoSound -NOSPLASH -Unattended"), *GuidStr, ParentPid, *CompanionsArg, *TimeoutArg, *AbsLogArg, *WorkerAssetRegistryArgs());
	}

	static FString ServerWorkerProjectArgs()
	{
		const FString ExtraArgs = GetDefault<UModularTestFrameworkProjectSettings>()->ServerWorkerExtraArgs.TrimStartAndEnd();

		return ExtraArgs.IsEmpty() ? FString() : FString::Printf(TEXT(" %ls"), *ExtraArgs);
	}

	FString BuildServerCmdline(const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraServerArgs)
	{
		const FString CommonArgs = CommonWorkerArgs(SessionGuid, NAME_Server.ToString());

		// No project arg / -server: the cooked binary is already a dedicated server.
		if (!GetCookedWorkerExeOverride(/*bServer=*/true).IsEmpty())
		{
			// A cooked dedicated server may fake-fork by default; the fake-fork tears down the worker's message bus, so -NoFakeForking keeps it single-process.
			const FString CookedServerArgs = FString::Printf(TEXT("%ls -NoFakeForking%ls%ls %ls"), *BuildServerURL(Resolved), *GetCookedWorkerBaseDirArg(/*bServer=*/true), *ServerWorkerProjectArgs(), *CommonArgs);

			if (ExtraServerArgs.IsEmpty())
			{
				return CookedServerArgs;
			}

			return FString::Printf(TEXT("%ls %ls"), *ExtraServerArgs, *CookedServerArgs);
		}

		const FString ProjectPath = FPaths::GetProjectFilePath();
		const FString URL = BuildServerURL(Resolved);

		// -server implies IsRunningDedicatedServer, which drops the async loading thread; -AsyncLoadingThread re-enables it to match client workers.
		if (ExtraServerArgs.IsEmpty())
		{
			return FString::Printf(TEXT("\"%ls\" %ls -server -AsyncLoadingThread%ls %ls"), *ProjectPath, *URL, *ServerWorkerProjectArgs(), *CommonArgs);
		}

		// Caller args precede the config args: UE arg parsing takes the first occurrence, and per-call intent outranks project-wide config.
		return FString::Printf(TEXT("\"%ls\" %ls -server -AsyncLoadingThread %ls%ls %ls"), *ProjectPath, *URL, *ExtraServerArgs, *ServerWorkerProjectArgs(), *CommonArgs);
	}

	FString BuildClientCmdline(int32 ClientIndex, const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraClientArgs)
	{
		checkf(!Resolved.Map.IsEmpty(), TEXT("ResolveMTFRoleConfig must never return empty Map"));
		checkf(Resolved.GameMode != nullptr, TEXT("ResolveMTFRoleConfig must never return null GameMode"));

		const FString CommonArgs = CommonWorkerArgs(SessionGuid, ClientRoleName(ClientIndex).ToString());

		// No project arg / -game: the cooked binary is already a client.
		if (!GetCookedWorkerExeOverride(/*bServer=*/false).IsEmpty())
		{
			const FString CookedClientURL = FString::Printf(TEXT("%ls?Game=%ls"), *Resolved.Map, *Resolved.GameMode->GetPathName());
			const FString CookedBaseDirArg = GetCookedWorkerBaseDirArg(/*bServer=*/false);

			if (ExtraClientArgs.IsEmpty())
			{
				return FString::Printf(TEXT("%ls -MTF.E2EWorker.Index=%d%ls %ls"), *CookedClientURL, ClientIndex, *CookedBaseDirArg, *CommonArgs);
			}

			return FString::Printf(TEXT("%ls -MTF.E2EWorker.Index=%d%ls %ls %ls"), *CookedClientURL, ClientIndex, *CookedBaseDirArg, *ExtraClientArgs, *CommonArgs);
		}

		const FString ProjectPath = FPaths::GetProjectFilePath();
		const FString URL = FString::Printf(TEXT("%ls?Game=%ls"), *Resolved.Map, *Resolved.GameMode->GetPathName());

		if (ExtraClientArgs.IsEmpty())
		{
			return FString::Printf(TEXT("\"%ls\" %ls -game -MTF.E2EWorker.Index=%d %ls"), *ProjectPath, *URL, ClientIndex, *CommonArgs);
		}

		return FString::Printf(TEXT("\"%ls\" %ls -game -MTF.E2EWorker.Index=%d %ls %ls"), *ProjectPath, *URL, ClientIndex, *ExtraClientArgs, *CommonArgs);
	}

	// AllowChecksumDrift required: pre-warm spawn precedes companion mount, so FRepLayout checksums drift vs the controller's at-boot state.
	static FString BuildPreSpawnCmdline(const FString& URL, bool bServer, int32 ClientIndex, const FGuid& SessionGuid)
	{
		const FString GuidStr = SessionGuid.ToString(EGuidFormats::Digits);
		const uint32 ParentPid = FPlatformProcess::GetCurrentProcessId();

		// Propagate either the explicit scale or the suppression flag to the worker process.
		FString TimeoutArg;
		if (UE::MTF::AreTimeoutsSuppressed())
		{
			TimeoutArg = TEXT(" -MTF.NoTimeouts");
		}
		else
		{
			const double Scale = UE::MTF::GetEffectiveTimeoutScale();
			if (Scale != 1.0)
			{
				TimeoutArg = FString::Printf(TEXT(" -MTF.TimeoutScale=%.4f"), Scale);
			}
		}

		// Route each prewarmed worker to its own per-role log file; the node harvests these into the CI artifacts.
		const FString RoleName = bServer ? NAME_Server.ToString() : ClientRoleName(ClientIndex).ToString();
		const FString AbsLogArg = WorkerAbsLogArg(RoleName);

		const FString CommonArgs = FString::Printf(TEXT("-nomcp -NoTimeouts -messaging -MTF.E2EWorker=%ls -MTF.E2EWorker.WaitForConfig -MTF.E2E.AllowChecksumDrift -MTF.E2EWorker.ParentPid=%u%ls%ls%ls -NullRHI -NoSound -NOSPLASH -Unattended"), *GuidStr, ParentPid, *TimeoutArg, *AbsLogArg, *WorkerAssetRegistryArgs());

		// Cooked binary is already a dedicated server/client, so drop the project arg + -server/-game.
		if (!GetCookedWorkerExeOverride(bServer).IsEmpty())
		{
			const FString BaseDirArg = GetCookedWorkerBaseDirArg(bServer);

			if (bServer)
			{
				// -NoFakeForking: the cooked dedicated server's fake-fork tears down the worker's message bus.
				return FString::Printf(TEXT("%ls -NoFakeForking%ls%ls %ls"), *URL, *BaseDirArg, *ServerWorkerProjectArgs(), *CommonArgs);
			}

			return FString::Printf(TEXT("%ls -MTF.E2EWorker.Index=%d%ls %ls"), *URL, ClientIndex, *BaseDirArg, *CommonArgs);
		}

		const FString ProjectPath = FPaths::GetProjectFilePath();

		if (bServer)
		{
			// -server implies IsRunningDedicatedServer, which drops the async loading thread; -AsyncLoadingThread re-enables it to match client workers.
			return FString::Printf(TEXT("\"%ls\" %ls -server -AsyncLoadingThread%ls %ls"), *ProjectPath, *URL, *ServerWorkerProjectArgs(), *CommonArgs);
		}

		return FString::Printf(TEXT("\"%ls\" %ls -game -MTF.E2EWorker.Index=%d %ls"), *ProjectPath, *URL, ClientIndex, *CommonArgs);
	}

	FString BuildPreSpawnServerCmdline(const FGuid& SessionGuid)
	{
		// FrameworkDefaults boots the engine-stock map so the prewarm matches Configure-time resolution instead of forcing a travel off the project's content map.
		if (UMTFEnv::GetCmdlineDefaults().bUseFrameworkDefaults)
		{
			const FString URL = FString::Printf(TEXT("%ls?listen?Game=%ls"), GetFrameworkDefaultMap(), *GetFrameworkDefaultGameMode()->GetPathName());
			return BuildPreSpawnCmdline(URL, /*bServer=*/true, /*ClientIndex=*/0, SessionGuid);
		}

		// MTFProjectSettings DefaultMap + DefaultGameMode let HandleConfigure's same-map-skip elide post-Configure ServerTravel.
		const UModularTestFrameworkProjectSettings* MTFSettings = GetDefault<UModularTestFrameworkProjectSettings>();

		FString MapPath;
		if (!MTFSettings->DefaultMap.IsNull())
		{
			// Normalize object-path form (/Game/Foo.Foo) -> package form (/Game/Foo) so the boot URL matches what ResolveMTFRoleConfigWithInputs emits at Configure time.
			MapPath = FPackageName::ObjectPathToPackageName(MTFSettings->DefaultMap.ToString());
		}

		if (MapPath.IsEmpty())
		{
			MapPath = UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Server);
		}

		if (MapPath.IsEmpty())
		{
			MapPath = GetFrameworkDefaultMap();
		}

		FString GameModePath;
		if (!MTFSettings->DefaultGameMode.IsNull())
		{
			GameModePath = MTFSettings->DefaultGameMode.ToString();
		}

		if (GameModePath.IsEmpty())
		{
			GameModePath = GetFrameworkDefaultGameMode()->GetPathName();
		}

		const FString URL = FString::Printf(TEXT("%ls?listen?Game=%ls"), *MapPath, *GameModePath);
		return BuildPreSpawnCmdline(URL, /*bServer=*/true, /*ClientIndex=*/0, SessionGuid);
	}

	FString BuildPreSpawnClientCmdline(int32 ClientIndex, const FGuid& SessionGuid)
	{
		if (UMTFEnv::GetCmdlineDefaults().bUseFrameworkDefaults)
		{
			const FString URL = FString::Printf(TEXT("%ls?Game=%ls"), GetFrameworkDefaultMap(), *GetFrameworkDefaultGameMode()->GetPathName());
			return BuildPreSpawnCmdline(URL, /*bServer=*/false, ClientIndex, SessionGuid);
		}

		// MTF-project-default map keeps the client on the server's map (elides the post-handshake load); GameDefaultMap is the player-startup frontend and hangs teardown under mid-frontend companion mounts.
		const UModularTestFrameworkProjectSettings* MTFSettings = GetDefault<UModularTestFrameworkProjectSettings>();

		FString MapPath;
		if (!MTFSettings->DefaultMap.IsNull())
		{
			MapPath = FPackageName::ObjectPathToPackageName(MTFSettings->DefaultMap.ToString());
		}

		if (MapPath.IsEmpty())
		{
			MapPath = GetFrameworkDefaultMap();
		}

		FString GameModePath;
		if (!MTFSettings->DefaultGameMode.IsNull())
		{
			GameModePath = MTFSettings->DefaultGameMode.ToString();
		}

		if (GameModePath.IsEmpty())
		{
			GameModePath = GetFrameworkDefaultGameMode()->GetPathName();
		}

		const FString URL = FString::Printf(TEXT("%ls?Game=%ls"), *MapPath, *GameModePath);
		return BuildPreSpawnCmdline(URL, /*bServer=*/false, ClientIndex, SessionGuid);
	}

	FString BuildOnDemandClientCmdline(int32 ClientIndex, const FGuid& SessionGuid)
	{
		// Editor on-demand clients boot the lightest map and travel to the server on connect; a cooked client must boot a cooked-present stub or it crashes browsing a map absent from its cook.
		FString MapPath = GetFrameworkDefaultMap();
		FString GameModePath = GetFrameworkDefaultGameMode()->GetPathName();

		if (!GetCookedWorkerExeOverride(/*bServer=*/false).IsEmpty())
		{
			const UModularTestFrameworkProjectSettings* MTFSettings = GetDefault<UModularTestFrameworkProjectSettings>();

			if (!MTFSettings->DefaultMap.IsNull())
			{
				MapPath = FPackageName::ObjectPathToPackageName(MTFSettings->DefaultMap.ToString());
			}

			if (!MTFSettings->DefaultGameMode.IsNull())
			{
				GameModePath = MTFSettings->DefaultGameMode.ToString();
			}
		}

		const FString URL = FString::Printf(TEXT("%ls?Game=%ls"), *MapPath, *GameModePath);
		return BuildPreSpawnCmdline(URL, /*bServer=*/false, ClientIndex, SessionGuid);
	}
}
