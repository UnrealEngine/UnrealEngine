// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ODSCServer.h"

#include "Containers/Queue.h"
#include "CookOnTheFly.h"
#include "CookOnTheFlyNetServer.h"
#include "CookOnTheSide/CookLog.h"
#include "Cooker/ODSCClientData.h"
#include "GlobalShader.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "IPAddress.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "RHIStrings.h"
#include "ShaderCompiler.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Cook
{

struct FODSCRecompileRequest
{
	FShaderRecompileData RecompileData;
	TFunction<void(bool bCancelled)> CompletionCallback;

	/** When the connection thread queued it, to tell how long it waited for the game thread. */
	double EnqueueTime = 0.0;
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

FODSCServer::FODSCServer(FODSCServerOptions InOptions)
	: Options(MoveTemp(InOptions))
	, RequestQueue(MakeUnique<FODSCRequestQueue>())
	, ClientData(MakeUnique<FODSCClientData>())
{
}

FODSCServer::~FODSCServer()
{
	Stop();
}

// Global shader jobs of only one platform and target can be in flight at once, so each is waited on before the next is submitted.
void FODSCServer::WarmGlobalShaders(TConstArrayView<ITargetPlatform*> InTargetPlatforms)
{
	const double StartTime = FPlatformTime::Seconds();
	bool bWarmedAny = false;
	for (ITargetPlatform const* TargetPlatform : InTargetPlatforms)
	{
		bool bAlreadyWarmed = false;
		WarmedPlatformNames.Add(TargetPlatform->PlatformName(), &bAlreadyWarmed);
		if (bAlreadyWarmed)
		{
			continue;
		}
		bWarmedAny = true;

		TArray<FName> ShaderFormats;
		TargetPlatform->GetAllTargetedShaderFormats(ShaderFormats);
		for (const FName ShaderFormat : ShaderFormats)
		{
			const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(ShaderFormat);
			if (Options.bHostedInEditor && GGlobalShaderMap[ShaderPlatform] != nullptr)
			{
				UE_LOGF(LogCook, Display, "Keeping the existing global shaders for platform '%ls' (%ls)", *TargetPlatform->PlatformName(), *ShaderFormat.ToString());
				continue;
			}
			UE_LOGF(LogCook, Display, "Warming global shaders for platform '%ls' (%ls)", *TargetPlatform->PlatformName(), *ShaderFormat.ToString());
			CompileGlobalShaderMap(ShaderPlatform, TargetPlatform, false);
			GShaderCompilingManager->ProcessAsyncResults(false, true);
		}
	}
	UE_CLOGF(bWarmedAny, LogCook, Display, "Global shader warmup took %.2f seconds", FPlatformTime::Seconds() - StartTime);
}

bool FODSCServer::Start()
{
	FCookOnTheFlyNetworkServerOptions NetworkServerOptions;
	NetworkServerOptions.Protocol = Options.Protocol;
	NetworkServerOptions.Port = Options.Port;
	NetworkServerOptions.TargetPlatforms = Options.TargetPlatforms.IsEmpty() ? GetTargetPlatformManagerRef().GetTargetPlatforms() : Options.TargetPlatforms;

	ICookOnTheFlyNetworkServerModule& NetworkServerModule = FModuleManager::LoadModuleChecked<ICookOnTheFlyNetworkServerModule>(TEXT("CookOnTheFlyNetServer"));
	NetworkServer = NetworkServerModule.CreateServer(NetworkServerOptions);
	if (!NetworkServer.IsValid())
	{
		UE_LOGF(LogCook, Error, "Failed to create the ODSC network server");
		return false;
	}

	FODSCClientData* const ClientDataPtr = ClientData.Get();
	FODSCRequestQueue* const RequestQueuePtr = RequestQueue.Get();
	const bool bHostedInEditor = Options.bHostedInEditor;

	NetworkServer->OnClientConnected().AddLambda([this, ClientDataPtr](ICookOnTheFlyClientConnection& Connection)
		{
			{
				FScopeLock Lock(&ConnectionsLock);
				if (!Connections.ContainsByPredicate([&Connection](FConnectionEntry const& Entry) { return Entry.Connection == &Connection; }))
				{
					Connections.AddDefaulted_GetRef().Connection = &Connection;
				}
			}
			ClientDataPtr->OnClientConnected(&Connection);
		});
	NetworkServer->OnClientDisconnected().AddLambda([this, ClientDataPtr](ICookOnTheFlyClientConnection& Connection)
		{
			{
				FScopeLock Lock(&ConnectionsLock);
				Connections.RemoveAll([&Connection](FConnectionEntry const& Entry) { return Entry.Connection == &Connection; });
			}
			ClientDataPtr->OnClientDisconnected(&Connection);
		});

	// Runs on a connection worker thread. It blocks until the game thread has run or cancelled the request.
	NetworkServer->OnRequest(ECookOnTheFlyMessage::RecompileShaders).BindLambda(
		[this, RequestQueuePtr, ClientDataPtr, bHostedInEditor](ICookOnTheFlyClientConnection& Connection, FCookOnTheFlyRequest const& Request)
		{
			FCookOnTheFlyResponse Response(Request);
			ITargetPlatform const* TargetPlatform = Connection.GetTargetPlatform();
			if (TargetPlatform == nullptr)
			{
				UE_LOGF(LogCook, Warning, "RecompileShaders request from a client that has no target platform");
				Response.SetStatus(ECookOnTheFlyMessageStatus::Error);
				return SendLocked(Connection, Response);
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
			QueuedRequest.RecompileData.bPreserveLoadedState = bHostedInEditor;

			FEventRef CompletedEvent;
			bool bCancelled = false;
			const void* const ConnectionKey = &Connection;
			const ODSCRecompileCommand CommandType = QueuedRequest.RecompileData.CommandType;
			QueuedRequest.CompletionCallback = [&CompletedEvent, &bCancelled, &LoadedMaterials, ConnectionKey, ClientDataPtr, CommandType, bHostedInEditor](bool bInCancelled)
				{
					bCancelled = bInCancelled;
					if (!bInCancelled)
					{
						if (CommandType == ODSCRecompileCommand::ResetMaterialCache)
						{
							ClientDataPtr->FlushClientPersistentData(ConnectionKey, !bHostedInEditor);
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
			QueuedRequest.EnqueueTime = FPlatformTime::Seconds();
			if (RequestQueuePtr->Enqueue(MoveTemp(QueuedRequest)))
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
			return SendLocked(Connection, Response);
		});

	if (!NetworkServer->Start())
	{
		UE_LOGF(LogCook, Error, "Failed starting the ODSC network server");
		Stop();
		return false;
	}

	TArray<TSharedPtr<FInternetAddr>> ListenAddresses;
	if (!NetworkServer->GetAddressList(ListenAddresses) || ListenAddresses.IsEmpty())
	{
		UE_LOGF(LogCook, Error, "Unable to get any listen address for the ODSC network server");
		Stop();
		return false;
	}

	ListenAddress = ListenAddresses[0]->ToString(true);
	UE_LOGF(LogCook, Display, "Unreal Network File Server is ready for client connections on %ls!", *ListenAddress);
	return true;
}

void FODSCServer::Stop()
{
	// Workers blocked on queued requests are released first, so destroying the network server can join them.
	RequestQueue->CancelPending(/*bInStopAccepting*/ true);
	NetworkServer.Reset();
	ListenAddress.Empty();
}

bool FODSCServer::IsRunning() const
{
	return NetworkServer.IsValid() && !ListenAddress.IsEmpty();
}

EODSCServerRequestResult FODSCServer::ProcessPendingRequest()
{
	FODSCRecompileRequest Request;
	if (!RequestQueue->Dequeue(Request))
	{
		return EODSCServerRequestResult::None;
	}

	const bool bIsReset = Request.RecompileData.CommandType == ODSCRecompileCommand::ResetMaterialCache;
	if (!bIsReset)
	{
		// Covers a platform nobody asked to warm, the client waits for this answer anyway.
		if (ITargetPlatform* const RequestedPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(Request.RecompileData.PlatformName))
		{
			WarmGlobalShaders(MakeArrayView(&RequestedPlatform, 1));
		}

		bool bPreviousAllowIncompleteShaderMaps = false;
		if (Options.bHostedInEditor)
		{
			// A request compiles only the shader types a client asked for, which leaves the shader maps incomplete. The editor's own materials must not inherit that.
			bPreviousAllowIncompleteShaderMaps = GShaderCompilingManager->AllowForIncompleteShaderMaps();
			GShaderCompilingManager->SetAllowForIncompleteShaderMaps(true);
		}
		else
		{
			FODSCClientData::ReloadChangedPackages();
		}

		const double StartTime = FPlatformTime::Seconds();
		const int32 NumOutstandingJobs = GShaderCompilingManager->GetNumOutstandingJobs();
		const uint32 NumCompiledBefore = GShaderCompilerStats->GetTotalShadersCompiled();

		RecompileShadersForRemote(Request.RecompileData, FString());

		// The game thread was busy for all of this time. In an editor that is a hitch the user feels.
		UE_LOGF(LogCook, Display, "ODSC %ls request for %ls took %.2f s on the game thread (waited %.2f s in the queue): %d permutation(s) requested, %u shader(s) compiled, %d shader job(s) were already outstanding",
			ODSCCmdEnumToString(Request.RecompileData.CommandType), *Request.RecompileData.PlatformName, FPlatformTime::Seconds() - StartTime, StartTime - Request.EnqueueTime,
			Request.RecompileData.ShadersToRecompile.Num(), GShaderCompilerStats->GetTotalShadersCompiled() - NumCompiledBefore, NumOutstandingJobs);

		if (Options.bHostedInEditor)
		{
			GShaderCompilingManager->SetAllowForIncompleteShaderMaps(bPreviousAllowIncompleteShaderMaps);
		}
	}
	Request.CompletionCallback(/*bCancelled*/ false);

	return bIsReset ? EODSCServerRequestResult::CacheReset : EODSCServerRequestResult::Recompiled;
}

void FODSCServer::WaitForRequests(uint32 InTimeoutMs)
{
	RequestQueue->WaitForRequests(InTimeoutMs);
}

int32 FODSCServer::NumConnections() const
{
	return NetworkServer.IsValid() ? NetworkServer->NumConnections() : 0;
}

int32 FODSCServer::BroadcastShadersChanged(FString const& InCommand, TConstArrayView<FString> InObjectPaths)
{
	if (InCommand.IsEmpty() && InObjectPaths.IsEmpty())
	{
		return 0;
	}

	FCookOnTheFlyMessage Message(ECookOnTheFlyMessage::ODSCShadersChanged);
	{
		FString Command = InCommand;
		TArray<FString> ObjectPaths(InObjectPaths);
		TUniquePtr<FArchive> Ar = Message.WriteBody();
		*Ar << Command;
		*Ar << ObjectPaths;
	}

	int32 NumSent = 0;
	FScopeLock Lock(&ConnectionsLock);
	for (FConnectionEntry const& Entry : Connections)
	{
		FScopeLock SendScope(&Entry.SendLock.Get());
		if (Entry.Connection->SendMessage(Message))
		{
			++NumSent;
		}
	}
	return NumSent;
}

bool FODSCServer::SendLocked(ICookOnTheFlyClientConnection& InConnection, FCookOnTheFlyMessage const& InMessage)
{
	TSharedPtr<FCriticalSection> SendLock;
	{
		FScopeLock Lock(&ConnectionsLock);
		if (FConnectionEntry const* Entry = Connections.FindByPredicate([&InConnection](FConnectionEntry const& InEntry) { return InEntry.Connection == &InConnection; }))
		{
			SendLock = Entry->SendLock;
		}
	}

	// The connection is the caller's own, see the declaration. A connection that is not tracked yet has no other sender to race.
	if (!SendLock.IsValid())
	{
		return InConnection.SendMessage(InMessage);
	}

	FScopeLock SendScope(SendLock.Get());
	return InConnection.SendMessage(InMessage);
}

}
