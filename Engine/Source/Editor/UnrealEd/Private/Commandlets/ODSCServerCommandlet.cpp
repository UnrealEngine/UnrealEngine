// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ODSCServerCommandlet.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "CookOnTheSide/CookLog.h"
#include "Cooker/ODSCServer.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "HAL/ThreadManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ODSCServerCommandlet)

namespace UE::Cook::ODSCServerCommandlet
{

/** The asset registry has to be complete before the first request, because finding the materials a client names depends on it. */
static void WaitForAssetRegistry()
{
	UE_LOGF(LogCook, Display, "Waiting for Asset Registry");

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TArray<FString> ScanPaths;
	GConfig->GetArray(TEXT("AssetRegistry"), TEXT("PathsToScanForCook"), ScanPaths, GEngineIni);
	AssetRegistry.ScanPathsSynchronous(ScanPaths);
	if (AssetRegistry.IsSearchAsync() && AssetRegistry.IsSearchAllAssets())
	{
		AssetRegistry.WaitForCompletion();
	}
	else
	{
		AssetRegistry.SearchAllAssets(/*bSynchronousSearch*/ true);
	}
	AssetRegistry.ClearGathererCache();
}

static void CollectOdscGarbage()
{
	FAssetRegistryModule::TickAssetRegistry(-1.0f);
	CollectGarbage(RF_NoFlags);
}

} // namespace UE::Cook::ODSCServerCommandlet

UODSCServerCommandlet::UODSCServerCommandlet(FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{
	LogToConsole = false;
}

int32 UODSCServerCommandlet::Main(FString const& InParams)
{
	using namespace UE::Cook;
	using namespace UE::Cook::ODSCServerCommandlet;

	ITargetPlatformManagerModule& TargetPlatformManager = GetTargetPlatformManagerRef();

	// Without -targetplatform every platform is allowed to connect, but none is prepared up front.
	// GetActiveTargetPlatforms would default to the running platform, so it is only consulted when the argument is present.
	TArray<ITargetPlatform*> TargetPlatforms;
	FString UnusedValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("TARGETPLATFORM="), UnusedValue))
	{
		TargetPlatforms = TargetPlatformManager.GetActiveTargetPlatforms();
	}

	if (!IsRunningCookCommandlet())
	{
		UE_LOGF(LogCook, Warning, "ODSCServer started without -RunAsCookCommandlet, so the engine is set up like an editor session rather than a cook. Adding -RunAsCookCommandlet will use the more efficient cook time behaviors.");
	}

	const bool bForceClose = FParse::Param(*InParams, TEXT("FORCECLOSE"));

	// Same default as the cooker's cook-on-the-fly idle timeout. Only -forceclose servers use it, a plain server waits forever.
	int32 IdleTimeoutSeconds = 180;
	FParse::Value(*InParams, TEXT("timeout="), IdleTimeoutSeconds);

	// How often the server logs that it is listening and how many clients are connected. Zero turns the periodic line off.
	// The same argument name that clients and the editor server use.
	float HeartbeatSeconds = 30.0f;
	FParse::Value(*InParams, TEXT("odscheartbeat="), HeartbeatSeconds);

	FODSCServerOptions ServerOptions;
	ServerOptions.Protocol = FParse::Param(*InParams, TEXT("PlatformProtocol")) ? ECookOnTheFlyNetworkServerProtocol::Platform : ECookOnTheFlyNetworkServerProtocol::Tcp;
	FParse::Value(*InParams, TEXT("port="), ServerOptions.Port);
	ServerOptions.TargetPlatforms = TargetPlatforms.IsEmpty() ? TargetPlatformManager.GetTargetPlatforms() : TargetPlatforms;

	GShaderCompilingManager->SkipShaderCompilation(false);
	GShaderCompilingManager->SetAllowForIncompleteShaderMaps(true);

	FODSCServer Server(MoveTemp(ServerOptions));

	ON_SCOPE_EXIT
	{
		// The wording starts the same as the cook based server's line, which tools wait for.
		UE_LOGF(LogCook, Display, "Shutting down cook on the fly server (ODSC server commandlet)");
		Server.Stop();
	};

	Server.WarmGlobalShaders(TargetPlatforms);
	WaitForAssetRegistry();

	if (!Server.Start())
	{
		return 1;
	}

	// A reset is the point where the client has changed content, so the materials it kept alive are released and then collected.
	// Collecting after every other request would only evict materials the next request of the same command loads again, so
	// those are collected once the clients go quiet.
	constexpr double IdleSecondsBeforeCollect = 0.5;
	bool bCollectWhenIdle = false;
	double LastRequestTime = FPlatformTime::Seconds();
	bool bHadConnection = false;
	double LastConnectionTime = FPlatformTime::Seconds();
	double LastTickTime = FPlatformTime::Seconds();
	double LastHeartbeatTime = FPlatformTime::Seconds();
	int32 LastLoggedConnections = 0;

	// Commandlets never reach FEngineLoop::Init, which is where GIsRunning is normally set.
	// The platform error output devices clear it on a fatal error, so a crash handled on another thread ends this loop instead of leaving
	// it spinning, and the crash context then treats the exit as a real one rather than an exit purge. FileServerCommandlet does the same.
	GIsRunning = true;
	while (GIsRunning && !IsEngineExitRequested())
	{
		const double TickTime = FPlatformTime::Seconds();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FTSTicker::GetCoreTicker().Tick(static_cast<float>(TickTime - LastTickTime));
		LastTickTime = TickTime;

		// Loading materials starts asynchronous package loads that nothing else completes in a commandlet.
		// Left alone they pile up and engine exit then spends seconds draining them.
		ProcessAsyncLoading(/*bUseTimeLimit*/ false, /*bUseFullTimeLimit*/ false, 0.0);
		FThreadManager::Get().Tick();

		const EODSCServerRequestResult RequestResult = Server.ProcessPendingRequest();
		if (RequestResult != EODSCServerRequestResult::None)
		{
			LastRequestTime = FPlatformTime::Seconds();
			if (RequestResult == EODSCServerRequestResult::CacheReset)
			{
				CollectOdscGarbage();
				bCollectWhenIdle = false;
			}
			else
			{
				bCollectWhenIdle = true;
			}
			continue;
		}

		if (bCollectWhenIdle && FPlatformTime::Seconds() - LastRequestTime > IdleSecondsBeforeCollect)
		{
			CollectOdscGarbage();
			bCollectWhenIdle = false;
		}

		// The ready line is logged once and scrolls away, so repeat it with the client count, and log at once when the count changes.
		const double HeartbeatNow = FPlatformTime::Seconds();
		const int32 NumConnections = Server.NumConnections();
		const bool bConnectionsChanged = NumConnections != LastLoggedConnections;
		if (bConnectionsChanged || (HeartbeatSeconds > 0.0f && HeartbeatNow - LastHeartbeatTime >= HeartbeatSeconds))
		{
			UE_LOGF(LogCook, Display, "ODSC server is ready for connections on %ls, %d client(s) connected", *Server.GetListenAddress(), NumConnections);
			LastHeartbeatTime = HeartbeatNow;
			LastLoggedConnections = NumConnections;
		}

		if (bForceClose)
		{
			if (NumConnections > 0)
			{
				bHadConnection = true;
				LastConnectionTime = FPlatformTime::Seconds();
			}
			else if (bHadConnection)
			{
				RequestEngineExit(TEXT("ODSC server lost its last connection"));
			}
			else if (FPlatformTime::Seconds() - LastConnectionTime > IdleTimeoutSeconds)
			{
				UE_LOGF(LogCook, Display, "No client connected within %d seconds, exiting (-forceclose, -timeout=%d)", IdleTimeoutSeconds, IdleTimeoutSeconds);
				RequestEngineExit(TEXT("ODSC server idle"));
			}
		}

		Server.WaitForRequests(100);
	}

	return 0;
}
