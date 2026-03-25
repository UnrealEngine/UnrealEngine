// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocolResources.h"
#include "ModelContextProtocolSession.h"

#include "HttpResultCallback.h"
#include "HttpRouteHandle.h"
#include "Subsystems/EngineSubsystem.h"
#include "Templates/SharedPointer.h"
#include "Tickable.h"

#include "ModelContextProtocolEngineSubsystem.generated.h"

class IHttpRouter;
class FJsonValue;
class FJsonObject;

/**
 * MCP (Anthropic's Model Context Protocol) tool server. Serves MCP tools over HTTP per the https://modelcontextprotocol.io/ spec.  
 * @see https://modelcontextprotocol.io
 * @see UModelContextProtocolSettings
 */
UCLASS(MinimalAPI)
class UModelContextProtocolEngineSubsystem : public UEngineSubsystem, public FTickableGameObject
{
	GENERATED_BODY()
public:

	/**
	 * Starts the HTTP MCP server on the configured port.
	 *
	 * Called automatically on subsystem Initialize if UModelContextProtocolSettings::bAutoStartServer is enabled.
	 */
	MODELCONTEXTPROTOCOL_API void StartServer();

	/**
	 * Stops the HTTP MCP server.
	 */
	MODELCONTEXTPROTOCOL_API void StopServer();

	/** Returns true if the HTTP MCP server is currently running. */
	MODELCONTEXTPROTOCOL_API bool IsServerRunning() const;

	/** Returns the port the server is currently listening on, or 0 if not running. */
	MODELCONTEXTPROTOCOL_API uint32 GetServerPort() const;

	/** Sets the server port number in the user settings. Takes effect on next StartServer() call. */
	MODELCONTEXTPROTOCOL_API void SetServerPort(uint32 Port);

	//~ Begin USubsystem API
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem API

	//~ Begin FTickableGameObject interface
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UModelContextProtocolEngineSubsystem, STATGROUP_Tickables); }
	virtual ETickableTickType GetTickableTickType() const override { return (IsTemplate() ? ETickableTickType::Never : ETickableTickType::Always); }
	virtual bool IsTickableInEditor() const override { return true; }
	virtual void Tick(float DeltaTime) override;
	//~ End FTickableGameObject interface

protected:

	TArray<TSharedPtr<FModelContextProtocolSession>> Sessions;

	TSharedPtr<FModelContextProtocolSession> FindSession(const FString& SessionId) const;

	/** Sends notifications/tools/list_changed to all initialized sessions with active SSE streams. */
	void BroadcastToolsListChanged();

	FDelegateHandle OnRefreshToolsDelegateHandle;

	TSharedPtr<IHttpRouter> HttpRouter;
	uint32 ActiveServerPort = 0;

	FHttpRouteHandle MainMcpRoute;
	FHttpRouteHandle SseMcpRoute;
	FHttpRouteHandle DeleteMcpRoute;

	FModelContextProtocolResourceDescriptorList LastResourceDescriptorList;

	bool ProcessPostRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessGetRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);
	bool ProcessDeleteRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	bool ProcessJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FString& Method, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessPingJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FHttpResultCallback& OnComplete);
	bool ProcessInitializeJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessInitializedNotificationJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessNotificationCancelledJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessListToolsJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessToolCallJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessListResourcesJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
	bool ProcessReadResourceJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete);
};
