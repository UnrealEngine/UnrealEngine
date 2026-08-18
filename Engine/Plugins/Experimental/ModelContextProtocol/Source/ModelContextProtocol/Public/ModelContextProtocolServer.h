// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocolResources.h"
#include "ModelContextProtocolSession.h"

#include "Containers/Ticker.h"
#include "HttpResultCallback.h"
#include "HttpRouteHandle.h"
#include "Templates/SharedPointer.h"

class IHttpRouter;
class FJsonValue;
class FJsonObject;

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

	TArray<TSharedPtr<FModelContextProtocolSession>> Sessions;

	TSharedPtr<FModelContextProtocolSession> FindSession(const FString& SessionId) const;

	/** Cancel the tool requests active on `Session` at entry (server-initiated teardown), iterating a key snapshot so the map can safely mutate under a synchronous completion. No-op if none are active. */
	static void CancelActiveRequests(FModelContextProtocolSession& Session);

	/**
	 * Cancel the tool bound to `RequestId`, writing the parked HTTP request's terminator. Removes the entry
	 * first, so a synchronous completion re-entering `HandleToolResult` finds it gone and discards, then calls
	 * `Tool->CancelAsync`, recording the id in `Session.CancelledRequestsPendingCompletion` beforehand on the
	 * client-cancel path only (teardown has unregistered the session, so no reissue can reach it).
	 * `bWriteCancelledResponse` true (DELETE / shutdown) writes a JSON-RPC error; false
	 * (`notifications/cancelled`) writes a bodyless terminator, per the MCP spec. No-op if not active.
	 * `RequestId` is by value because removing the entry destroys the key a caller may have passed a reference to.
	 */
	static void CancelActiveRequest(FModelContextProtocolSession& Session, FModelContextProtocolToolRequestId RequestId, bool bWriteCancelledResponse = true);

	TSharedPtr<IHttpRouter> HttpRouter;
	uint32 ActivePort = 0;
	FString ActiveUrlPath;

	FHttpRouteHandle MainMcpRoute;
	FHttpRouteHandle SseMcpRoute;
	FHttpRouteHandle DeleteMcpRoute;
	FHttpRouteHandle OptionsMcpRoute;

	FTSTicker::FDelegateHandle TickerHandle;

	/** Prevent use-after-free: async tool completion lambdas capture a TWeakPtr to this; Reset() in destructor invalidates all weak references. */
	TSharedPtr<bool> AliveGuard = MakeShared<bool>(true);

	FModelContextProtocolResourceDescriptorList LastResourceDescriptorList;

	bool ProcessPostRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessGetRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessOptionsRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessDeleteRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	bool ProcessJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FString& Method, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessPingJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FHttpResultCallback& OnComplete);
	bool ProcessInitializeJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessInitializedNotificationJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
	bool ProcessNotificationCancelledJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
	bool ProcessListToolsJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
	bool ProcessToolCallJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
	bool ProcessListResourcesJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
	bool ProcessReadResourceJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete);
};
