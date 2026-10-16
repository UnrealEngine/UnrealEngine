// Copyright Epic Games, Inc. All Rights Reserved.

#include "ODSCServerCommandlet.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "Cooker/OnDemandShaderCompilation.h"
#include "CookOnTheFly.h"
#include "CookOnTheFlyNetServer.h"
#include "CookOnTheSide/CookLog.h"
#include "CoreGlobals.h"
#include "HAL/Event.h"
#include "HAL/PlatformTime.h"
#include "HAL/ThreadManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "IPAddress.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "RHIStrings.h"
#include "ShaderCompiler.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ODSCServerCommandlet)

namespace UE::Cook::ODSCServer
{

struct FODSCRecompileRequest
{
	FShaderRecompileData RecompileData;
	TFunction<void(bool bCancelled)> CompletionCallback;
};

/**
 * Hands requests from the connection worker threads to the game thread, which is the only thread that can load
 * materials and compile shaders. A worker blocks until the game thread completes or cancels its request.
 */
class FODSCRequestQueue
{
public:
	/** Returns false when the queue no longer accepts requests, in which case nothing was queued and nothing will complete it. */
	bool Enqueue(FODSCRecompileRequest&& InRequest)
	{
		FScopeLock AcceptLock(&AcceptCriticalSection);
		if (!bAccepting)
		{
			return false;
		}
		Requests.Enqueue(MoveTemp(InRequest));
		WakeupEvent->Trigger();
		return true;
	}

	/** Game thread only. */
	bool Dequeue(FODSCRecompileRequest& OutRequest)
	{
		return Requests.Dequeue(OutRequest);
	}

	/**
	 * Game thread only. Completes every queued request as cancelled so the workers blocked on them return. The lock is held
	 * across the drain so nothing is queued between the last dequeue and the flag change.
	 */
	void CancelPending(bool bInStopAccepting)
	{
		FScopeLock AcceptLock(&AcceptCriticalSection);
		if (bInStopAccepting)
		{
			bAccepting = false;
		}

		FODSCRecompileRequest Request;
		while (Requests.Dequeue(Request))
		{
			Request.CompletionCallback(/*bCancelled*/ true);
		}
	}

	void WaitForRequests(uint32 InTimeoutMs)
	{
		WakeupEvent->Wait(InTimeoutMs);
	}

private:
	FCriticalSection AcceptCriticalSection;
	bool bAccepting = true;
	TQueue<FODSCRecompileRequest, EQueueMode::Mpsc> Requests;
	FEventRef WakeupEvent;
};

/**
 * Fetches or compiles the global shader map of every targeted shader platform, one at a time. Global shader jobs of only one
 * platform and target can be in flight at once, so each is waited on before the next is submitted. Doing this at startup
 * means a client's first request does not pay for it.
 */
static void WarmGlobalShaders(TConstArrayView<ITargetPlatform*> InTargetPlatforms)
{
	if (InTargetPlatforms.IsEmpty())
	{
		UE_LOGF(LogCook, Display, "Skipping global shader warmup, no -targetplatform was given so every platform would have to be prepared");
		return;
	}

	const double StartTime = FPlatformTime::Seconds();
	for (ITargetPlatform const* TargetPlatform : InTargetPlatforms)
	{
		TArray<FName> ShaderFormats;
		TargetPlatform->GetAllTargetedShaderFormats(ShaderFormats);
		for (const FName ShaderFormat : ShaderFormats)
		{
			const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(ShaderFormat);
			UE_LOGF(LogCook, Display, "Warming global shaders for platform '%ls' (%ls)", *TargetPlatform->PlatformName(), *ShaderFormat.ToString());
			CompileGlobalShaderMap(ShaderPlatform, TargetPlatform, false);
			GShaderCompilingManager->ProcessAsyncResults(false, true);
		}
	}
	UE_LOGF(LogCook, Display, "Global shader warmup took %.2f seconds", FPlatformTime::Seconds() - StartTime);
}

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

} // namespace UE::Cook::ODSCServer

UODSCServerCommandlet::UODSCServerCommandlet(FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{
	LogToConsole = false;
}

int32 UODSCServerCommandlet::Main(FString const& InParams)
{
	using namespace UE::Cook;
	using namespace UE::Cook::ODSCServer;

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
	float HeartbeatSeconds = 30.0f;
	FParse::Value(*InParams, TEXT("heartbeat="), HeartbeatSeconds);

	FCookOnTheFlyNetworkServerOptions NetworkServerOptions;
	NetworkServerOptions.Protocol = FParse::Param(*InParams, TEXT("PlatformProtocol")) ? ECookOnTheFlyNetworkServerProtocol::Platform : ECookOnTheFlyNetworkServerProtocol::Tcp;
	FParse::Value(*InParams, TEXT("port="), NetworkServerOptions.Port);
	NetworkServerOptions.TargetPlatforms = TargetPlatforms.IsEmpty() ? TargetPlatformManager.GetTargetPlatforms() : TargetPlatforms;

	GShaderCompilingManager->SkipShaderCompilation(false);
	GShaderCompilingManager->SetAllowForIncompleteShaderMaps(true);

	ICookOnTheFlyNetworkServerModule& NetworkServerModule = FModuleManager::LoadModuleChecked<ICookOnTheFlyNetworkServerModule>(TEXT("CookOnTheFlyNetServer"));
	TSharedPtr<ICookOnTheFlyNetworkServer> NetworkServer = NetworkServerModule.CreateServer(NetworkServerOptions);
	if (!NetworkServer.IsValid())
	{
		UE_LOGF(LogCook, Error, "Failed to create the ODSC network server");
		return 1;
	}

	FODSCRequestQueue RequestQueue;
	TUniquePtr<FODSCClientData> ClientData = MakeUnique<FODSCClientData>();
	FODSCClientData* const ClientDataPtr = ClientData.Get();

	NetworkServer->OnClientConnected().AddLambda([ClientDataPtr](ICookOnTheFlyClientConnection& Connection)
		{
			ClientDataPtr->OnClientConnected(&Connection);
		});
	NetworkServer->OnClientDisconnected().AddLambda([ClientDataPtr](ICookOnTheFlyClientConnection& Connection)
		{
			ClientDataPtr->OnClientDisconnected(&Connection);
		});

	// Runs on a connection worker thread. It blocks until the game thread has run or cancelled the request.
	NetworkServer->OnRequest(ECookOnTheFlyMessage::RecompileShaders).BindLambda(
		[&RequestQueue, ClientDataPtr](ICookOnTheFlyClientConnection& Connection, FCookOnTheFlyRequest const& Request)
		{
			FCookOnTheFlyResponse Response(Request);
			ITargetPlatform const* TargetPlatform = Connection.GetTargetPlatform();
			if (TargetPlatform == nullptr)
			{
				UE_LOGF(LogCook, Warning, "RecompileShaders request from a client that has no target platform");
				Response.SetStatus(ECookOnTheFlyMessageStatus::Error);
				return Connection.SendMessage(Response);
			}

			TArray<FString> ModifiedFiles;
			TArray<uint8> MeshMaterialMaps;
			TArray<uint8> GlobalShaderMap;
			TArray<TStrongObjectPtr<UMaterialInterface>> LoadedMaterials;

			FODSCRecompileRequest QueuedRequest;
			QueuedRequest.RecompileData = FShaderRecompileData(TargetPlatform->PlatformName(), &ModifiedFiles, &MeshMaterialMaps, &GlobalShaderMap);
			{
				TUniquePtr<FArchive> Ar = Request.ReadBody();
				*Ar << QueuedRequest.RecompileData;
			}
			QueuedRequest.RecompileData.LoadedMaterialsToRecompile = &LoadedMaterials;
			QueuedRequest.RecompileData.ODSCCustomLoadMaterial = &FODSCClientData::FindMaterial;

			FEventRef CompletedEvent;
			bool bCancelled = false;
			const void* const ConnectionKey = &Connection;
			const ODSCRecompileCommand CommandType = QueuedRequest.RecompileData.CommandType;
			QueuedRequest.CompletionCallback = [&CompletedEvent, &bCancelled, &LoadedMaterials, ConnectionKey, ClientDataPtr, CommandType](bool bInCancelled)
				{
					bCancelled = bInCancelled;
					if (!bInCancelled)
					{
						if (CommandType == ODSCRecompileCommand::ResetMaterialCache)
						{
							ClientDataPtr->FlushClientPersistentData(ConnectionKey);
						}
						else
						{
							ClientDataPtr->KeepClientPersistentData(ConnectionKey, LoadedMaterials);
						}
					}
					LoadedMaterials.Empty();
					CompletedEvent->Trigger();
				};

			// The callback captures this thread's stack, so the request must either be queued and waited on or never queued.
			if (RequestQueue.Enqueue(MoveTemp(QueuedRequest)))
			{
				CompletedEvent->Wait();
			}
			else
			{
				bCancelled = true;
			}

			if (bCancelled)
			{
				UE_LOGF(LogCook, Display, "RecompileShaders request cancelled because the ODSC server is shutting down");
				Response.SetStatus(ECookOnTheFlyMessageStatus::Error);
			}
			else
			{
				TUniquePtr<FArchive> Ar = Response.WriteBody();
				*Ar << MeshMaterialMaps;
				*Ar << GlobalShaderMap;
			}
			return Connection.SendMessage(Response);
		});

	// Workers blocked on queued requests are released first, so destroying the server can join them. The server has to be
	// gone before the request queue and client data its handlers point at, which the declaration order and this guard ensure.
	ON_SCOPE_EXIT
	{
		// The wording starts the same as the cook based server's line, which tools wait for.
		UE_LOGF(LogCook, Display, "Shutting down cook on the fly server (ODSC server commandlet)");
		RequestQueue.CancelPending(/*bInStopAccepting*/ true);
		NetworkServer.Reset();
	};

	WarmGlobalShaders(TargetPlatforms);
	WaitForAssetRegistry();

	if (!NetworkServer->Start())
	{
		UE_LOGF(LogCook, Error, "Failed starting the ODSC network server");
		return 1;
	}

	TArray<TSharedPtr<FInternetAddr>> ListenAddresses;
	if (!NetworkServer->GetAddressList(ListenAddresses) || ListenAddresses.IsEmpty())
	{
		UE_LOGF(LogCook, Error, "Unable to get any listen address for the ODSC network server");
		return 1;
	}
	UE_LOGF(LogCook, Display, "Unreal Network File Server is ready for client connections on %ls!", *ListenAddresses[0]->ToString(true));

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

		FODSCRecompileRequest Request;
		if (RequestQueue.Dequeue(Request))
		{
			const bool bIsReset = Request.RecompileData.CommandType == ODSCRecompileCommand::ResetMaterialCache;
			if (!bIsReset)
			{
				FODSCClientData::ReloadChangedPackages();
				RecompileShadersForRemote(Request.RecompileData, FString());
			}
			Request.CompletionCallback(/*bCancelled*/ false);

			LastRequestTime = FPlatformTime::Seconds();
			if (bIsReset)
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
		const int32 NumConnections = NetworkServer->NumConnections();
		const bool bConnectionsChanged = NumConnections != LastLoggedConnections;
		if (bConnectionsChanged || (HeartbeatSeconds > 0.0f && HeartbeatNow - LastHeartbeatTime >= HeartbeatSeconds))
		{
			UE_LOGF(LogCook, Display, "ODSC server is ready for connections on %ls, %d client(s) connected", *ListenAddresses[0]->ToString(true), NumConnections);
			LastHeartbeatTime = HeartbeatNow;
			LastLoggedConnections = NumConnections;
		}

		if (bForceClose)
		{
			if (NetworkServer->NumConnections() > 0)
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

		RequestQueue.WaitForRequests(100);
	}

	return 0;
}
