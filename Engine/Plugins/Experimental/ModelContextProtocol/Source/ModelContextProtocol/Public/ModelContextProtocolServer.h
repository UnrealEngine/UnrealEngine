// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocolResources.h"
#include "ModelContextProtocolSession.h"

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "HttpResultCallback.h"
#include "HttpRouteHandle.h"
#include "Templates/SharedPointer.h"

class IHttpRouter;
class FJsonValue;
class FJsonObject;
struct IModelContextProtocolTool;

namespace UE::ModelContextProtocol
{
	class FServerAccessor;
}

/**
 * MCP (Anthropic's Model Context Protocol) tool server. Serves MCP tools over HTTP per the https://modelcontextprotocol.io/ spec.
 * @see https://modelcontextprotocol.io
 * @see UModelContextProtocolSettings
 */
class FModelContextProtocolServer
{
	// Expose this class to a test accessor object.
	friend class UE::ModelContextProtocol::FServerAccessor;

public:

	FModelContextProtocolServer() = default;
	MODELCONTEXTPROTOCOL_API ~FModelContextProtocolServer();

	FModelContextProtocolServer(const FModelContextProtocolServer&) = delete;
	FModelContextProtocolServer& operator=(const FModelContextProtocolServer&) = delete;

	/**
	 * Starts the HTTP MCP server on the specified port and URL path.
	 */
	MODELCONTEXTPROTOCOL_API void Start(uint32 Port, const FString& UrlPath);

	/**
	 * Stops the HTTP MCP server.
	 */
	MODELCONTEXTPROTOCOL_API void Stop();

	/** Returns true if the HTTP MCP server is currently running. */
	MODELCONTEXTPROTOCOL_API bool IsRunning() const;

	/** Returns the port the server is currently listening on (e.g. 8000), or 0 if not running. */
	MODELCONTEXTPROTOCOL_API uint32 GetPort() const;

	/** Returns the URL path the server is currently serving from (e.g. "/mcp"), or an empty string if not running. */
	MODELCONTEXTPROTOCOL_API const FString& GetUrlPath() const;

	/** Returns the full base URL the server is currently serving from (e.g. "http://127.0.0.1:8000/mcp"), or an empty string if not running. */
	MODELCONTEXTPROTOCOL_API FString GetUrl() const;

	/** Schedules a notifications/tools/list_changed broadcast to all initialized sessions with active SSE streams on the next Tick. */
	MODELCONTEXTPROTOCOL_API void ScheduleToolsListChangedBroadcast();

	/**
	 * Keeps the server responsive while a modal loop stalls the core ticker.
	 * While execution is blocked, requests that would run tool or resource-provider code are refused with a retryable error.
	 */
	MODELCONTEXTPROTOCOL_API void TickDuringModalLoop(float DeltaTime);

	UE_DEPRECATED(6.0, "Use Start() instead.")
	void StartServer(uint32 Port, const FString& UrlPath) { Start(Port, UrlPath); }

	UE_DEPRECATED(6.0, "Use Stop() instead.")
	void StopServer() { Stop(); }

	UE_DEPRECATED(6.0, "Use IsRunning() instead.")
	bool IsServerRunning() const { return IsRunning(); }

	UE_DEPRECATED(6.0, "Use GetPort() instead.")
	uint32 GetServerPort() const { return GetPort(); }

private:

	void Tick(float DeltaTime);

	/** Set by ScheduleToolsListChangedBroadcast; drained on the next Tick. */
	bool bToolsListChangedBroadcastScheduled = false;

	/** Set while TickDuringModalLoop runs. Static so it can be reset after a handler destroys the server. */
	static bool bIsTickingDuringModalLoop;

	/** Tool and resource callbacks can observe partially updated editor state during a slow task, even without a dialog or modal tick. */
	static bool IsExecutionBlockedByModalOrSlowTask();

	/** A CancelAsync postponed by a modal loop or slow task. */
	struct FDeferredToolCancellation
	{
		TSharedPtr<IModelContextProtocolTool> Tool;
		FModelContextProtocolToolRequestId RequestId;
	};

	/** Drained by the next Tick or by Stop. */
	TArray<FDeferredToolCancellation> DeferredToolCancellations;

	TArray<TSharedPtr<FModelContextProtocolSession>> Sessions;
	FModelContextProtocolRequestState RequestState;
	bool bStopping = false;

	TSharedPtr<FModelContextProtocolSession> FindSession(const FString& SessionId) const;

	/** Cancel the tool requests active on `Session` at entry (server-initiated teardown), iterating a key snapshot so the map can safely mutate under a synchronous completion. No-op if none are active. */
	static void CancelActiveRequests(FModelContextProtocolSession& Session, TArray<FDeferredToolCancellation>* OutDeferredToolCancellations = nullptr);

	/** Supply OutDeferredToolCancellations to postpone CancelAsync. RequestId is copied because removing the entry invalidates its key. */
	static void CancelActiveRequest(FModelContextProtocolRequestState& InRequestState, FModelContextProtocolToolRequestId RequestId, const FString& SessionId, bool bWriteCancelledResponse = true, TArray<FDeferredToolCancellation>* OutDeferredToolCancellations = nullptr);

	/** Owns the queue because CancelAsync can re-enter or destroy the server. */
	static void DrainDeferredToolCancellations(TArray<FDeferredToolCancellation> Cancellations);

	/** Runs outside the progress gate because calls without progress can also lose their connections. */
	void SweepDisconnectedRequests();

	TSharedPtr<IHttpRouter> HttpRouter;
	uint32 ActivePort = 0;
	FString ActiveUrlPath;

	FHttpRouteHandle MainMcpRoute;
	FHttpRouteHandle SseMcpRoute;
	FHttpRouteHandle DeleteMcpRoute;
	FHttpRouteHandle OptionsMcpRoute;

	FTSTicker::FDelegateHandle TickerHandle;

	/** Late async completions can outlive the server. */
	TSharedPtr<bool> ServerLifetimeToken = MakeShared<bool>(true);

	FModelContextProtocolResourceDescriptorList LastResourceDescriptorList;

	bool ValidateRequestHeaders(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete) const;

	bool ProcessPostRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessGetRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessOptionsRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessDeleteRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	bool ProcessJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FString& Method, const TSharedPtr<FJsonObject>& Params, TOptional<UE::ModelContextProtocol::EProtocolVersion> Version, const FHttpResultCallback& OnComplete);
	bool ProcessPingJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FHttpResultCallback& OnComplete);
	bool ProcessInitializeJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessInitializedNotificationJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
	bool ProcessNotificationCancelledJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
	bool ProcessListToolsJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete);
	bool ProcessGetExecutionStateJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FModelContextProtocolSession>& Session, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete);
	bool ProcessToolCallJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FModelContextProtocolSession>& Session, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete);
	bool ProcessListResourcesJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete);
	bool ProcessReadResourceJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete);
};
