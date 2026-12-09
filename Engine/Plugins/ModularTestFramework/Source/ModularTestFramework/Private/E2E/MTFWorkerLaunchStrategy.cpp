// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFWorkerLaunchStrategy.h"

#include "E2E/MTFE2ELog.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFProjectSettings.h"
#include "E2E/MTFWorkerEmulationArgs.h"
#include "E2E/MTFWorkerLaunchTestHook.h"
#include "GameFramework/GameModeBase.h"
#include "GameMapsSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/ThreadSafeCounter.h"
#include "ModularTest.h"
#include "MTFResolutionPreference.h"
#include "MTFTimeoutSettings.h"
#include "MTFTimeoutTypes.h"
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

	bool IsVisibleClientRequested()
	{
		return FParse::Param(FCommandLine::Get(), TEXT("MTF.E2E.VisibleClient")) || !GetVisibleClientArgs().IsEmpty();
	}

	FString GetVisibleClientArgs()
	{
		FString Args;
		FParse::Value(FCommandLine::Get(), TEXT("MTF.E2E.VisibleClientArgs="), Args, /*bShouldStopOnSeparator=*/ false);
		return Args;
	}

	FGuid FoldVisibleClientIntoConfigGuid(const FGuid& ConfigGuid)
	{
		return FGuid::NewDeterministicGuid(FString::Printf(TEXT("%ls|visibleclient=%ls"), *ConfigGuid.ToString(EGuidFormats::DigitsWithHyphens), *GetVisibleClientArgs()));
	}

	int32 GetPrewarmClientCount()
	{
		FString Value;
		if (!FParse::Value(FCommandLine::Get(), TEXT("MTF.E2E.PrewarmClients="), Value))
		{
			return 1;
		}

		return ParsePrewarmClientCount(Value, UMTFTimeoutSettings::Get()->MaxConcurrentWarmAdditionalClients);
	}

	static FString GetCookedWorkerExeOverride(bool bServer)
	{
		const TCHAR* const OverrideKey = bServer ? TEXT("MTF.E2E.CookedServerExe=") : TEXT("MTF.E2E.CookedClientExe=");

		FString CookedExe;
		FParse::Value(FCommandLine::Get(), OverrideKey, CookedExe);
		return CookedExe;
	}

	// A role spec carries binaries an in-editor run can reach; the cmdline override supplies roles that declare none.
	static FString ResolveStandaloneWorkerExe(const FMTFResolvedRoleConfig& Resolved, bool bServer)
	{
		if (!Resolved.WorkerExecutable.IsEmpty())
		{
			return Resolved.WorkerExecutable;
		}

		return GetCookedWorkerExeOverride(bServer);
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

	static FString ResolveWorkerBaseDirArg(const FMTFResolvedRoleConfig& Resolved, bool bServer)
	{
		if (!Resolved.WorkerBaseDir.IsEmpty())
		{
			return FString::Printf(TEXT(" -basedir=\"%ls\""), *Resolved.WorkerBaseDir);
		}

		return GetCookedWorkerBaseDirArg(bServer);
	}

	FString GetWorkerExecutable(FName RoleTag)
	{
		// Spec-less contexts take the cmdline pair all-or-nothing: an editor (-game) client cannot reliably connect to a cooked dedicated server, and the two would run content-version-skewed. A spec-declared mix is a deliberate per-role choice and is not checked here.
		const bool bServerExeSet = !GetCookedWorkerExeOverride(/*bServer=*/true).IsEmpty();
		const bool bClientExeSet = !GetCookedWorkerExeOverride(/*bServer=*/false).IsEmpty();
		checkf(bServerExeSet == bClientExeSet, TEXT("MTF cooked-worker exes must be set for both roles or neither: -MTF.E2E.CookedServerExe=%ls -MTF.E2E.CookedClientExe=%ls"), bServerExeSet ? TEXT("set") : TEXT("<unset>"), bClientExeSet ? TEXT("set") : TEXT("<unset>"));

		return GetWorkerExecutable(RoleTag, FMTFResolvedRoleConfig());
	}

	FString GetWorkerExecutable(FName RoleTag, const FMTFResolvedRoleConfig& Resolved)
	{
		const FString StandaloneExe = ResolveStandaloneWorkerExe(Resolved, RoleTag == NAME_Server);
		return StandaloneExe.IsEmpty() ? FPlatformProcess::ExecutablePath() : StandaloneExe;
	}


	// The one encoding of a role's spec-declared launch state; the claim identity folds this string, so equal identity means equal spawn intent. Process-wide cmdline overrides are deliberately not folded: they cannot differ between slots, and folding them would orphan the default pre-spawn pair. The exception, -MTF.E2E.VisibleClient, folds in ComputeSuiteClaimIdentity and stamps the pre-spawn slots the same way.
	static FString BuildRoleLaunchSignature(const FMTFResolvedRoleConfig& Resolved)
	{
		const bool bExternalSession = Resolved.SessionAuthority == EMTFSessionAuthority::External;

		if (!bExternalSession && !Resolved.bOnlineServices && !Resolved.bRendering && Resolved.WorkerExecutable.IsEmpty() && Resolved.WorkerBaseDir.IsEmpty())
		{
			return FString();
		}

		return FString::Printf(TEXT("|ext=%d,online=%d,render=%d,exe=%ls,basedir=%ls"), bExternalSession ? 1 : 0, Resolved.bOnlineServices ? 1 : 0, Resolved.bRendering ? 1 : 0, *Resolved.WorkerExecutable, *Resolved.WorkerBaseDir);
	}

	FGuid FoldRoleLaunchStateIntoConfigGuid(const FGuid& ConfigGuid, const FMTFResolvedRoleConfig& ResolvedServer, const TArray<const FMTFResolvedRoleConfig*>& ResolvedClients)
	{
		const FString ServerLaunchSignature = BuildRoleLaunchSignature(ResolvedServer);
		FString RoleLaunchSignature = ServerLaunchSignature.IsEmpty() ? FString() : FString::Printf(TEXT("|s%ls"), *ServerLaunchSignature);

		for (int32 ClientIndex = 0; ClientIndex < ResolvedClients.Num(); ++ClientIndex)
		{
			const FMTFResolvedRoleConfig* ResolvedClient = ResolvedClients[ClientIndex];
			if (ResolvedClient == nullptr)
			{
				continue;
			}

			const FString ClientLaunchSignature = BuildRoleLaunchSignature(*ResolvedClient);
			if (!ClientLaunchSignature.IsEmpty())
			{
				// The index rides the signature so a topology that moves the external role between slots cannot fold to the same identity as one that does not.
				RoleLaunchSignature += FString::Printf(TEXT("|c%d%ls"), ClientIndex, *ClientLaunchSignature);
			}
		}

		if (RoleLaunchSignature.IsEmpty())
		{
			return ConfigGuid;
		}

		return FGuid::NewDeterministicGuid(FString::Printf(TEXT("%ls%ls"), *ConfigGuid.ToString(EGuidFormats::DigitsWithHyphens), *RoleLaunchSignature));
	}

	FGuid FoldExtraWorkerArgsIntoConfigGuid(const FGuid& ConfigGuid, const FString& ExtraServerArgs, const TArray<FString>& ExtraClientArgs)
	{
		FString ExtraArgsSignature = ExtraServerArgs.IsEmpty() ? FString() : FString::Printf(TEXT("|sx=%ls"), *ExtraServerArgs);

		for (int32 ClientIndex = 0; ClientIndex < ExtraClientArgs.Num(); ++ClientIndex)
		{
			if (!ExtraClientArgs[ClientIndex].IsEmpty())
			{
				ExtraArgsSignature += FString::Printf(TEXT("|cx%d=%ls"), ClientIndex, *ExtraClientArgs[ClientIndex]);
			}
		}

		if (ExtraArgsSignature.IsEmpty())
		{
			return ConfigGuid;
		}

		return FGuid::NewDeterministicGuid(FString::Printf(TEXT("%ls%ls"), *ConfigGuid.ToString(EGuidFormats::DigitsWithHyphens), *ExtraArgsSignature));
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

		// A recycle always travels: the reset's ResetLevel destroyed player pawns and only a travel restores them.
		if (Inputs.bRecycleSessionInPlace)
		{
			return true;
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
		// External sessions own travel: no URL at boot, and the empty Configure MapURL holds the worker's current world.
		if (Resolved.SessionAuthority == EMTFSessionAuthority::External)
		{
			return FString();
		}

		checkf(!Resolved.Map.IsEmpty(), TEXT("ResolveMTFRoleConfig must never return empty Map for framework-owned sessions"));
		checkf(Resolved.GameMode != nullptr, TEXT("ResolveMTFRoleConfig must never return null GameMode for framework-owned sessions"));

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

	// A rendering worker still runs headless: -RenderOffScreen keeps a real RHI but draws to a window the OS never shows.
	static const TCHAR* WorkerRHIArg(bool bRendering)
	{
		return bRendering && HostAllowsWorkerRendering() ? TEXT("-RenderOffScreen") : TEXT("-NullRHI");
	}

	static FString CommonWorkerArgs(const FGuid& SessionGuid, const FString& RoleName, bool bOnlineServices, bool bRendering, bool bVisibleClient = false)
	{
		// -nomcp: the online stack can disconnect mid-connect.
		const TCHAR* const OnlineStackArg = bOnlineServices ? TEXT("") : TEXT("-nomcp ");

		const FString GuidStr = SessionGuid.ToString(EGuidFormats::Digits);
		const uint32 ParentPid = FPlatformProcess::GetCurrentProcessId();

		const FString TimeoutArg = UE::MTF::BuildWorkerTimeoutArgs();

		TArray<FString> Companions;
		for (const FModularTestUnresolvedPluginRef& Ref : UE::MTF::GetActiveTestCompanionPlugins())
		{
			Companions.Add(Ref.ToString());
		}
		// FParse::Value stops at unquoted commas; quoting routes through ParseQuotedString so the worker reads the full list.
		const FString CompanionsArg = Companions.IsEmpty() ? FString() : FString::Printf(TEXT(" -MTF.E2EWorker.TestCompanions=\"%ls\""), *FString::Join(Companions, TEXT(",")));

		const TOptional<EModularTestResolutionPreference> ResolutionPreference = UE::MTF::GetRequestedResolutionPreference();
		const FString ResolutionPreferenceArg = ResolutionPreference.IsSet()
			? FString::Printf(TEXT(" -MTF.ResolutionPreference=%ls"), LexToString(ResolutionPreference.GetValue()))
			: FString();

		const FString AbsLogArg = WorkerAbsLogArg(RoleName);

		// A visible client keeps the default RHI; BuildClientCmdline puts its -MTF.E2E.VisibleClientArgs ahead of the suite's args
		const FString RHIArgs = bVisibleClient ? FString() : FString(WorkerRHIArg(bRendering));

		const bool bServerRole = RoleName == NAME_Server.ToString();
		const FString EmulationArgs = BuildWorkerEmulationArgs(bServerRole, FCommandLine::Get());

		return FString::Printf(TEXT("%ls-NoTimeouts -messaging%ls%ls -MTF.E2EWorker=%ls -MTF.E2EWorker.ParentPid=%u%ls%ls%ls%ls%ls %ls -NoSound -NOSPLASH -Unattended"), OnlineStackArg, *BuildForwardedMessagingArgs(FCommandLine::Get()), *EmulationArgs, *GuidStr, ParentPid, *CompanionsArg, *ResolutionPreferenceArg, *TimeoutArg, *AbsLogArg, *WorkerAssetRegistryArgs(), *RHIArgs);
	}

	static FString WorkerProjectArgs(const FString& AdditionalArgs, const FString& ProjectArgs);

	static FString ServerWorkerProjectArgs()
	{
		const UModularTestFrameworkProjectSettings* MTFSettings = GetDefault<UModularTestFrameworkProjectSettings>();
		return WorkerProjectArgs(MTFSettings->AdditionalServerWorkerExtraArgs, MTFSettings->ServerWorkerExtraArgs);
	}

	static FString ClientWorkerProjectArgs()
	{
		const UModularTestFrameworkProjectSettings* MTFSettings = GetDefault<UModularTestFrameworkProjectSettings>();
		return WorkerProjectArgs(MTFSettings->AdditionalClientWorkerExtraArgs, MTFSettings->ClientWorkerExtraArgs);
	}

	FString BuildServerCmdline(const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraServerArgs)
	{
		const FString CommonArgs = CommonWorkerArgs(SessionGuid, NAME_Server.ToString(), Resolved.bOnlineServices, Resolved.bRendering);
		const FString ServerURL = BuildServerURL(Resolved);
		const FString URLSegment = ServerURL.IsEmpty() ? FString() : FString::Printf(TEXT("%ls "), *ServerURL);

		// No project arg / -server: the cooked binary is already a dedicated server.
		if (!ResolveStandaloneWorkerExe(Resolved, /*bServer=*/true).IsEmpty())
		{
			// A cooked dedicated server may fake-fork by default; the fake-fork tears down the worker's message bus, so -NoFakeForking keeps it single-process.
			const FString CookedServerArgs = FString::Printf(TEXT("%ls-NoFakeForking%ls%ls %ls"), *URLSegment, *ResolveWorkerBaseDirArg(Resolved, /*bServer=*/true), *ServerWorkerProjectArgs(), *CommonArgs);

			if (ExtraServerArgs.IsEmpty())
			{
				return CookedServerArgs;
			}

			return FString::Printf(TEXT("%ls %ls"), *ExtraServerArgs, *CookedServerArgs);
		}

		const FString ProjectPath = FPaths::GetProjectFilePath();

		// -server implies IsRunningDedicatedServer, which drops the async loading thread; -AsyncLoadingThread re-enables it to match client workers.
		if (ExtraServerArgs.IsEmpty())
		{
			return FString::Printf(TEXT("\"%ls\" %ls-server -AsyncLoadingThread%ls %ls"), *ProjectPath, *URLSegment, *ServerWorkerProjectArgs(), *CommonArgs);
		}

		// Caller args precede the config args: UE arg parsing takes the first occurrence, and per-call intent outranks project-wide config.
		return FString::Printf(TEXT("\"%ls\" %ls-server -AsyncLoadingThread %ls%ls %ls"), *ProjectPath, *URLSegment, *ExtraServerArgs, *ServerWorkerProjectArgs(), *CommonArgs);
	}

	FString BuildClientCmdline(int32 ClientIndex, const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraClientArgs)
	{
		const bool bExternalSession = Resolved.SessionAuthority == EMTFSessionAuthority::External;

		checkf(bExternalSession || !Resolved.Map.IsEmpty(), TEXT("ResolveMTFRoleConfig must never return empty Map for framework-owned sessions"));
		checkf(bExternalSession || Resolved.GameMode != nullptr, TEXT("ResolveMTFRoleConfig must never return null GameMode for framework-owned sessions"));

		const bool bVisibleClient = IsVisibleClientRequested();
		const FString CommonArgs = CommonWorkerArgs(SessionGuid, ClientRoleName(ClientIndex).ToString(), Resolved.bOnlineServices, Resolved.bRendering, bVisibleClient);

		// A visible client's -MTF.E2E.VisibleClientArgs come first, so they win over the suite's for values (FParse::Value takes the first
		// occurrence, e.g. -ResX=). Switches such as -windowed and a suite's -fullscreen follow the engine's own precedence.
		const FString ClientArgs = bVisibleClient ? FString::Printf(TEXT("%ls %ls"), *GetVisibleClientArgs(), *ExtraClientArgs).TrimStartAndEnd() : ExtraClientArgs;

		// External sessions boot the binary's default flow (frontend for a client); the session owner drives the join.
		const FString URLSegment = bExternalSession ? FString() : FString::Printf(TEXT("%ls?Game=%ls "), *Resolved.Map, *Resolved.GameMode->GetPathName());

		// No project arg / -game: the cooked binary is already a client.
		if (!ResolveStandaloneWorkerExe(Resolved, /*bServer=*/false).IsEmpty())
		{
			const FString CookedBaseDirArg = ResolveWorkerBaseDirArg(Resolved, /*bServer=*/false);

			if (ClientArgs.IsEmpty())
			{
				return FString::Printf(TEXT("%ls-MTF.E2EWorker.Index=%d%ls%ls %ls"), *URLSegment, ClientIndex, *CookedBaseDirArg, *ClientWorkerProjectArgs(), *CommonArgs);
			}

			return FString::Printf(TEXT("%ls-MTF.E2EWorker.Index=%d%ls %ls%ls %ls"), *URLSegment, ClientIndex, *CookedBaseDirArg, *ClientArgs, *ClientWorkerProjectArgs(), *CommonArgs);
		}

		const FString ProjectPath = FPaths::GetProjectFilePath();

		if (ClientArgs.IsEmpty())
		{
			return FString::Printf(TEXT("\"%ls\" %ls-game -MTF.E2EWorker.Index=%d%ls %ls"), *ProjectPath, *URLSegment, ClientIndex, *ClientWorkerProjectArgs(), *CommonArgs);
		}

		return FString::Printf(TEXT("\"%ls\" %ls-game -MTF.E2EWorker.Index=%d %ls%ls %ls"), *ProjectPath, *URLSegment, ClientIndex, *ClientArgs, *ClientWorkerProjectArgs(), *CommonArgs);
	}

	// AllowChecksumDrift required: pre-warm spawn precedes companion mount, so FRepLayout checksums drift vs the controller's at-boot state.
	static FString BuildPreSpawnCmdline(const FString& URL, bool bServer, int32 ClientIndex, const FGuid& SessionGuid, bool bVisibleClient = false, bool bRenderingClient = false)
	{
		const FString GuidStr = SessionGuid.ToString(EGuidFormats::Digits);
		const uint32 ParentPid = FPlatformProcess::GetCurrentProcessId();

		const FString TimeoutArg = UE::MTF::BuildWorkerTimeoutArgs();

		// Route each prewarmed worker to its own per-role log file; the node harvests these into the CI artifacts.
		const FString RoleName = bServer ? NAME_Server.ToString() : ClientRoleName(ClientIndex).ToString();
		const FString AbsLogArg = WorkerAbsLogArg(RoleName);

		// A visible client's args go ahead of the project args instead, so they win for values as on the direct launch (FParse takes the first occurrence)
		const FString RHIArgs = bVisibleClient ? FString() : FString(WorkerRHIArg(bRenderingClient));
		const FString VisibleClientArgs = bVisibleClient ? FString::Printf(TEXT(" %ls"), *GetVisibleClientArgs()) : FString();

		const FString EmulationArgs = BuildWorkerEmulationArgs(bServer, FCommandLine::Get());

		const FString CommonArgs = FString::Printf(TEXT("-nomcp -NoTimeouts -messaging%ls%ls -MTF.E2EWorker=%ls -MTF.E2EWorker.WaitForConfig -MTF.E2E.AllowChecksumDrift -MTF.E2EWorker.ParentPid=%u%ls%ls%ls %ls -NoSound -NOSPLASH -Unattended"), *BuildForwardedMessagingArgs(FCommandLine::Get()), *EmulationArgs, *GuidStr, ParentPid, *TimeoutArg, *AbsLogArg, *WorkerAssetRegistryArgs(), *RHIArgs);

		// Cooked binary is already a dedicated server/client, so drop the project arg + -server/-game.
		if (!GetCookedWorkerExeOverride(bServer).IsEmpty())
		{
			const FString BaseDirArg = GetCookedWorkerBaseDirArg(bServer);

			if (bServer)
			{
				// -NoFakeForking: the cooked dedicated server's fake-fork tears down the worker's message bus.
				return FString::Printf(TEXT("%ls -NoFakeForking%ls%ls %ls"), *URL, *BaseDirArg, *ServerWorkerProjectArgs(), *CommonArgs);
			}

			return FString::Printf(TEXT("%ls -MTF.E2EWorker.Index=%d%ls%ls%ls %ls"), *URL, ClientIndex, *BaseDirArg, *VisibleClientArgs, *ClientWorkerProjectArgs(), *CommonArgs);
		}

		const FString ProjectPath = FPaths::GetProjectFilePath();

		if (bServer)
		{
			// -server implies IsRunningDedicatedServer, which drops the async loading thread; -AsyncLoadingThread re-enables it to match client workers.
			return FString::Printf(TEXT("\"%ls\" %ls -server -AsyncLoadingThread%ls %ls"), *ProjectPath, *URL, *ServerWorkerProjectArgs(), *CommonArgs);
		}

		return FString::Printf(TEXT("\"%ls\" %ls -game -MTF.E2EWorker.Index=%d%ls%ls %ls"), *ProjectPath, *URL, ClientIndex, *VisibleClientArgs, *ClientWorkerProjectArgs(), *CommonArgs);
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
		const bool bRenderingClient = GetPrewarmRenderingClients().Contains(ClientIndex);

		if (UMTFEnv::GetCmdlineDefaults().bUseFrameworkDefaults)
		{
			const FString URL = FString::Printf(TEXT("%ls?Game=%ls"), GetFrameworkDefaultMap(), *GetFrameworkDefaultGameMode()->GetPathName());
			return BuildPreSpawnCmdline(URL, /*bServer=*/false, ClientIndex, SessionGuid, IsVisibleClientRequested(), bRenderingClient);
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
		return BuildPreSpawnCmdline(URL, /*bServer=*/false, ClientIndex, SessionGuid, IsVisibleClientRequested(), bRenderingClient);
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
		return BuildPreSpawnCmdline(URL, /*bServer=*/false, ClientIndex, SessionGuid, IsVisibleClientRequested());
	}

	static FString WorkerProjectArgs(const FString& AdditionalArgs, const FString& ProjectArgs)
	{
		const FString ExtraArgs = FString::Printf(TEXT("%ls %ls"), *AdditionalArgs, *ProjectArgs).TrimStartAndEnd();

		return ExtraArgs.IsEmpty() ? FString() : FString::Printf(TEXT(" %ls"), *ExtraArgs);
	}

	const TArray<int32>& GetPrewarmRenderingClients()
	{
		static const TArray<int32> RenderingClients = []()
		{
			TArray<int32> Parsed;

			FString Value;
			if (!FParse::Value(FCommandLine::Get(), TEXT("MTF.E2E.PrewarmRenderingClients="), Value, /*bShouldStopOnSeparator=*/ false))
			{
				return Parsed;
			}

			if (!HostAllowsWorkerRendering())
			{
				UE_LOGF(LogMTFE2EProc, Warning, "-MTF.E2E.PrewarmRenderingClients=%ls ignored: this host has no renderer (see -MTF.E2E.WorkerRendering=)", *Value);
				return Parsed;
			}

			TArray<FString> Entries;
			Value.ParseIntoArray(Entries, TEXT(","));

			// A typo such as 1000000000 would size a dense per-client array.
			constexpr int32 MaxRenderingClientIndex = 63;
			for (const FString& Entry : Entries)
			{
				const int32 ClientIndex = FCString::Atoi(*Entry);
				if (FString::FromInt(ClientIndex) != Entry || ClientIndex < 0 || ClientIndex > MaxRenderingClientIndex)
				{
					UE_LOGF(LogMTFE2EProc, Warning, "-MTF.E2E.PrewarmRenderingClients: '%ls' isn't a client index from 0 to %d; skipped", *Entry, MaxRenderingClientIndex);
					continue;
				}

				Parsed.AddUnique(ClientIndex);
			}

			Parsed.Sort();
			return Parsed;
		}();

		return RenderingClients;
	}

	int32 ParsePrewarmClientCount(const FString& Value, int32 MaxAdditionalClients)
	{
		// A whole number only: IsNumeric and Atoi would take 2.5 or +3
		const int32 Count = FCString::Atoi(*Value);
		if (FString::FromInt(Count) != Value || Count < 0)
		{
			UE_LOGF(LogMTFE2EProc, Warning, "-MTF.E2E.PrewarmClients=%ls isn't a whole number from 0; prewarming 1 client", *Value);
			return 1;
		}

		// Client0 plus the warm additional clients' cap: more editor boots at once can starve their liveness threads past the silent limit
		const int32 MaxPrewarmClients = 1 + FMath::Max(0, MaxAdditionalClients);
		if (Count > MaxPrewarmClients)
		{
			UE_LOGF(LogMTFE2EProc, Warning, "-MTF.E2E.PrewarmClients=%d is over the cap of %d (1 + MaxConcurrentWarmAdditionalClients); prewarming %d clients", Count, MaxPrewarmClients, MaxPrewarmClients);
			return MaxPrewarmClients;
		}
		return Count;
	}

	FString BuildForwardedMessagingArgs(const TCHAR* CommandLine)
	{
		bool bForward = true;
		FParse::Bool(CommandLine, TEXT("MTF.E2E.ForwardMessagingArgs="), bForward);
		if (!bForward)
		{
			return FString();
		}

		// FParse::Value skips blanks after '=', so an empty value reads the next arg.
		FString MulticastEndpoint;
		const bool bHasEndpoint = FParse::Value(CommandLine, TEXT("-UDPMESSAGING_TRANSPORT_MULTICAST="), MulticastEndpoint) && !MulticastEndpoint.IsEmpty() && !MulticastEndpoint.StartsWith(TEXT("-"));
		if (!bHasEndpoint)
		{
			return FString();
		}

		return FString::Printf(TEXT(" -UDPMESSAGING_TRANSPORT_MULTICAST=\"%ls\""), *MulticastEndpoint);
	}

#if !UE_BUILD_SHIPPING
	bool IsVisibleClientRequestedForTest()
	{
		return IsVisibleClientRequested();
	}

	FString BuildCommonWorkerArgsForTest(const FGuid& SessionGuid, const FString& RoleName)
	{
		return CommonWorkerArgs(SessionGuid, RoleName, /*bOnlineServices=*/false, /*bRendering=*/false);
	}

	FString BuildPreSpawnServerCmdlineForTest(const FGuid& SessionGuid)
	{
		return BuildPreSpawnServerCmdline(SessionGuid);
	}

	FString BuildPreSpawnClientCmdlineForTest(int32 ClientIndex, const FGuid& SessionGuid)
	{
		return BuildPreSpawnClientCmdline(ClientIndex, SessionGuid);
	}

	int32 ParsePrewarmClientCountForTest(const FString& Value, int32 MaxAdditionalClients)
	{
		return ParsePrewarmClientCount(Value, MaxAdditionalClients);
	}

	FString BuildForwardedMessagingArgsForTest(const FString& CommandLine)
	{
		return BuildForwardedMessagingArgs(*CommandLine);
	}

	static FMTFResolvedRoleConfig MakeResolvedRoleConfigForTest(const FWorkerLaunchSpecForTest& Spec)
	{
		FMTFResolvedRoleConfig Resolved;
		Resolved.Map = Spec.Map;
		Resolved.GameMode = GetFrameworkDefaultGameMode();
		Resolved.SessionAuthority = Spec.bExternalSession ? EMTFSessionAuthority::External : EMTFSessionAuthority::Framework;
		Resolved.bOnlineServices = Spec.bOnlineServices;
		Resolved.bRendering = Spec.bRendering;
		Resolved.WorkerExecutable = Spec.WorkerExecutable;
		Resolved.WorkerBaseDir = Spec.WorkerBaseDir;
		return Resolved;
	}

	FString BuildServerCmdlineForTest(const FGuid& SessionGuid, const FWorkerLaunchSpecForTest& Spec, const FString& ExtraServerArgs)
	{
		return BuildServerCmdline(SessionGuid, MakeResolvedRoleConfigForTest(Spec), ExtraServerArgs);
	}

	FString BuildClientCmdlineForTest(int32 ClientIndex, const FGuid& SessionGuid, const FWorkerLaunchSpecForTest& Spec, const FString& ExtraClientArgs)
	{
		return BuildClientCmdline(ClientIndex, SessionGuid, MakeResolvedRoleConfigForTest(Spec), ExtraClientArgs);
	}

	FString BuildOnDemandClientCmdlineForTest(int32 ClientIndex, const FGuid& SessionGuid)
	{
		return BuildOnDemandClientCmdline(ClientIndex, SessionGuid);
	}
#endif
}
