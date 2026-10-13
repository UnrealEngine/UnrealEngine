// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Async/Future.h"
#include "Containers/AnsiString.h"
#include "Containers/Array.h"
#include "HAL/Thread.h"
#include "Templates/UniquePtr.h"
#include "UbaBase.h"
#include "UbaCoordinator.h"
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

	// Weight of remote work that could run now and of all remote-capable work left (including work blocked on dependencies),
	// and the weight below which ready work does not ask for more helpers. Reported to Horde with the next demand report.
	UBACOORDINATORHORDE_API void SetDemandWeights(float ReadyWeight, float RemainingWeight, float QueueThreshold, uint32 HostMaxCoreCount);

	// Stop accepting work, cancel allocation requests and existing agents without joining their threads, report zero demand to Horde
	// (waiting at most FinalDemandBudgetSeconds), then cancel the remaining HTTP requests. The destructor waits for the agent threads
	// after the update loop has stopped.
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
	void ReportDemand();
	void ReportFinalDemand();
	bool SendDemandNoLock(const uba::DemandReport& Report);
	uba::DemandReport GetDemandReport();
	void ThreadAgent(FHordeAgentWrapper& Wrapper);
	void UpdateStatus(const TCHAR* Status);
	void Log(ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...);

	FString WorkingDir;
	FString BinariesPath;

	TUniquePtr<FUbaHordeMetaClient> HordeMetaClient;
	bool bHttpClientInitialized = false; // protected by BundleRefPathsLock

	// Logs in again after Horde rejects the token, off the update thread since a login can wait on the user. Joined only by the destructor.
	FThread LoginThread;
	TAtomic<bool> bLoginThreadRunning{ false };
	double NextLoginSeconds = 0; // Update thread only
	static constexpr double LoginRetrySeconds = 300.0;

	FCriticalSection BundleRefPathsLock;
	TArray<FString> BundleRefPaths;

	mutable FCriticalSection AgentsLock;
	TArray<TUniquePtr<FHordeAgentWrapper>> Agents;

	TAtomic<uint64> LastRequestFailTime;
	TAtomic<uint32> TargetCoreCount;
	TAtomic<uint32> EstimatedCoreCount;
	TAtomic<uint32> ActiveCoreCount;
	TAtomic<uint32> AgentsActive;
	TAtomic<uint32> AgentsRequesting;
	TAtomic<uint32> AgentsInProgress;
	TAtomic<bool> bAskForAgents;

	// Demand reporting
	const FString SessionId;
	TAtomic<uint32> QueuedCoreCount; // Cores on assigned agents that have not started yet
	TAtomic<uint32> ConnectedCoreCount; // Cores on agents connected to this host; a subset of ActiveCoreCount
	FCriticalSection DemandLock;
	FString DemandClusterId; // protected by DemandLock; set once a request resolves the cluster
	bool bHasDemandWeights = false; // protected by DemandLock; false until the host reports weights (older hosts never do)
	float DemandReadyWeight = 0; // protected by DemandLock
	float DemandRemainingWeight = 0; // protected by DemandLock
	float DemandQueueThreshold = 5; // protected by DemandLock
	uint32 DemandHostMaxCores = 0; // protected by DemandLock; the most cores the host will ask for, 0 if it did not say
	uba::DemandState Demand; // protected by DemandLock
	TFuture<bool> DemandInFlight; // protected by DemandLock
	TSharedPtr<class IHttpRequest, ESPMode::ThreadSafe> DemandInFlightRequest; // protected by DemandLock; cancelled if it outlasts the final wait
	int64 DemandSequence = 0; // protected by DemandLock; numbers reports so Horde ignores one that arrives after a newer one
	FCriticalSection RequestIndicesLock;
	uba::RequestIndexPool RequestIndices; // protected by RequestIndicesLock
	static constexpr double DemandReportTimeoutSeconds = 10.0; // A report still running after this is given up on, so the next can go
	static constexpr double FinalDemandBudgetSeconds = 10.0; // Longest Stop() waits on Horde for the final zero
	TAtomic<bool> bFinalDemandReported{ false };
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
