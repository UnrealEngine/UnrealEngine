// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/AnsiString.h"
#include "Containers/Array.h"
#include "HAL/Thread.h"
#include "Templates/UniquePtr.h"
#include "UbaBase.h"
#include "UbaHordeConfig.h"

class FEvent;
class FUbaHordeAgent;
class FUbaHordeMetaClient;
namespace uba { class NetworkServer; }

class FUbaHordeAgentManager
{
public:
	UBACOORDINATORHORDE_API FUbaHordeAgentManager(const FString& InWorkingDir, const FString& BinariesPath);
	UBACOORDINATORHORDE_API ~FUbaHordeAgentManager();

	UBACOORDINATORHORDE_API void SetTargetCoreCount(uint32 Count);

	// Stop accepting work and cancel HTTP requests and existing agents without joining
	// their threads. The destructor waits for them after the update loop has stopped.
	UBACOORDINATORHORDE_API void Stop();

	using FAddClientCallback = bool(void* UserData, const uba::tchar* Ip, uint16 Port, const uba::tchar* Crypto16Characters);
	UBACOORDINATORHORDE_API void SetAddClientCallback(FAddClientCallback* Callback, void* UserData);

	using FUpdateStatusCallback = void(void* UserData, const TCHAR* Status);
	UBACOORDINATORHORDE_API void SetUpdateStatusCallback(FUpdateStatusCallback* Callback, void* UserData);

	using FLogCallback = void(void* UserData, ELogVerbosity::Type verbosity, const TCHAR* text);
	UBACOORDINATORHORDE_API void SetLogCallback(FLogCallback* Callback, void* UserData);

	// Returns the number of agents currently handled by this agent manager.
	UBACOORDINATORHORDE_API int32 GetAgentCount() const;

	// Returns the active number of cores allocated across all agents.
	UBACOORDINATORHORDE_API uint32 GetActiveCoreCount() const;

	// Requests a UBA cache server from Horde. Returns true if a cache server was assigned.
	// OutCacheEndpoint will be in "ip:port" format. OutCacheSessionKey is the AES encryption key.
	UBACOORDINATORHORDE_API bool RequestCacheServer(FString& OutCacheEndpoint, FString& OutCacheSessionKey, bool& bOutWriteAccess);

private:
	struct FHordeAgentWrapper
	{
		FThread Thread;
		FEvent* ShouldExit;
		uint32 AgentId = 0;
		FCriticalSection AgentLock;
		FUbaHordeAgent* Agent = nullptr; // raw, lifetime owned by ThreadAgent's local; protected by AgentLock
	};

	void RequestAgent();
	void ThreadAgent(FHordeAgentWrapper& Wrapper);
	void UpdateStatus(const TCHAR* Status);
	void Log(ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...);

	FString WorkingDir;
	FString BinariesPath;

	TUniquePtr<FUbaHordeMetaClient> HordeMetaClient;
	bool bHttpClientInitialized = false; // protected by BundleRefPathsLock

	FCriticalSection BundleRefPathsLock;
	TArray<FString> BundleRefPaths;

	mutable FCriticalSection AgentsLock;
	TArray<TUniquePtr<FHordeAgentWrapper>> Agents;

	TAtomic<uint64> LastRequestFailTime;
	uint64 LastConnectFailTime = 0; // protected by BundleRefPathsLock
	TAtomic<uint32> TargetCoreCount;
	TAtomic<uint32> EstimatedCoreCount;
	TAtomic<uint32> ActiveCoreCount;
	TAtomic<uint32> AgentsActive;
	TAtomic<uint32> AgentsRequesting;
	TAtomic<uint32> AgentsInProgress;
	TAtomic<bool> bAskForAgents;
	TAtomic<bool> bStopping; // Set by Stop(). Once set, ShouldExit no longer means the agent thread has finished
	uint32 NextAgentId = 0; // protected by AgentsLock

	FAddClientCallback* AddClientCallback = nullptr;
	void* AddClientUserData = nullptr;

	FCriticalSection UpdateStatusLock;
	FString UpdateStatusText;
	uint32 UpdateStatusTargetCoreCount = 0;
	uint32 UpdateStatusEstimatedCoreCount = 0;
	uint32 UpdateStatusAgentsInProgress = 0;
	uint32 UpdateStatusAgentsActive = 0;
	uint32 UpdateStatusAgentsRequesting = 0;
	bool UpdateHadFailTime = false;
	FUpdateStatusCallback* UpdateStatusCallback = nullptr;
	void* UpdateStatusUserData = nullptr;
	FLogCallback* LogCallback = nullptr;
	void* LogUserData = nullptr;

	FUbaHordeAgentManager(const FUbaHordeAgentManager&) = delete;
	void operator=(const FUbaHordeAgentManager&) = delete;
};
