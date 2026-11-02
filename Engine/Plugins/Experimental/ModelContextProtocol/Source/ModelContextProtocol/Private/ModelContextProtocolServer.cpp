// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolUE59.h" // UE59 (MCP-11, MCP-14)
#include "ModelContextProtocolJobs.h" // UE59 (MCP-10)
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolResourceProvider.h"
#include "IModelContextProtocolTool.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolAnalytics.h"
#include "ModelContextProtocolResources.h"
#include "ModelContextProtocolVersion.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolToolResults.h"
#include "ModelContextProtocolUtils.h"

#include "Async/Async.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Misc/CoreMisc.h"
#include "Misc/SlowTask.h"
#include "Misc/EngineVersion.h"
#include "Misc/ScopeExit.h"
#include "HttpServerModule.h"
#include "HttpServerResponse.h"
#include "IHttpRouter.h"
#include "JsonDomBuilder.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/GCObject.h"

#if WITH_TESTS
#include "Tests/ModelContextProtocolServerAccessor.h"
#endif

namespace UE::ModelContextProtocol::Private
{
	static int32 NumUnfinishedToolInvocations = 0;

	// Slow tasks outside the interactive editor (commandlets, -game) never service the transport, so they need no refusal.
	static bool IsInInteractiveEditorSlowTask()
	{
		return GIsEditor && !IsRunningCommandlet() && FSlowTask::IsInSlowTask();
	}

	// Tool registration can change while an invocation still owns UObject references.
	class FToolInvocation : public FGCObject
	{
	public:
		explicit FToolInvocation(const TSharedPtr<IModelContextProtocolTool>& InTool) : Tool(InTool)
		{
			check(IsInGameThread());
			++NumUnfinishedToolInvocations;
		}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			Tool->AddReferencedObjects(Collector);
		}

		virtual FString GetReferencerName() const override { return TEXT("MCP tool invocation"); }

		void Complete()
		{
			if (!Tool.IsValid())
			{
				return;
			}
			check(IsInGameThread());
			// Retained callback copies can be destroyed on workers, where unregistering during GC is unsafe.
			UnregisterGCObject();
			Tool.Reset();
			--NumUnfinishedToolInvocations;
		}

	private:
		TSharedPtr<IModelContextProtocolTool> Tool;
	};

	// Slow or absent tool completion can otherwise leave a session with an unbounded number of cancelled request IDs.
	static constexpr int32 MaxCancelledRequestsPendingCompletionPerSession = 1024;

	EProtocolVersion GetConfiguredMaximumProtocolVersion()
	{
		return GetDefault<UModelContextProtocolSettings>()->MaximumProtocolVersion;
	}

	// Unknown initialization-form methods must fail before asking the client for a session.
	const TArray<FString>& GetPostInitMethods()
	{
		static const TArray<FString> MethodNames = {
			Methods::NotificationsInitialized,
			Methods::NotificationsCancelled,
			Methods::ToolsList,
			Methods::ToolsCall,
			Methods::ResourcesList,
			Methods::ResourcesRead,
			Methods::ExecutionStateGet,
		};
		return MethodNames;
	}

	/**
	 * Post-initialize methods served while a modal dialog or slow task blocks execution. The rest run tool or resource-provider code, so they are refused with a retryable error.
	 * ping and initialize are routed before this check and always served, so a client with a stale session can reinitialize while execution is blocked.
	 */
	bool IsServedDuringModalLoop(const FString& Method)
	{
		return Method == Methods::NotificationsInitialized
			|| Method == Methods::NotificationsCancelled
			|| Method == Methods::ExecutionStateGet;
	}

	void CompleteWithResponseCode(const FHttpResultCallback& OnComplete, EHttpServerResponseCodes ResponseCode);

	bool IsOriginAllowed(const FString& Origin)
	{
		// Browsers send the opaque "null" origin for sandboxed iframes and cross-origin redirects as well as for file:// pages, so it cannot be granted to the local-file case alone.
		if (Origin.Equals(TEXT("null"), ESearchCase::IgnoreCase))
		{
			return false;
		}

		// An Origin a browser could not have sent is forged, so it must not reach the allow-list either.
		FString Host;
		FString NormalizedOrigin;
		if (!TryParseBareOrigin(Origin, Host, NormalizedOrigin))
		{
			return false;
		}

		// Host names are case-insensitive per RFC 3986, so `http://LOCALHOST:3000` names the same host as `http://localhost:3000`.
		if (Host.Equals(TEXT("localhost"), ESearchCase::IgnoreCase) || Host.Equals(TEXT("127.0.0.1"), ESearchCase::IgnoreCase) || Host.Equals(TEXT("[::1]"), ESearchCase::IgnoreCase))
		{
			return true;
		}

		for (const FString& AdditionalAllowedOrigin : GetAdditionalAllowedOrigins())
		{
			FString AdditionalAllowedHost;
			FString NormalizedAdditionalAllowedOrigin;
			if (TryParseBareOrigin(TrimOriginForConfiguration(AdditionalAllowedOrigin), AdditionalAllowedHost, NormalizedAdditionalAllowedOrigin) && NormalizedOrigin == NormalizedAdditionalAllowedOrigin)
			{
				return true;
			}
		}

		return false;
	}

	/**
	 * Wrapping is what spares every response construction site from adding the CORS headers itself, and it is the only thing that reaches the SSE stream-opening write, which no factory owns.
	 * Headers is a TMap, so a response that sets one of these itself would be overwritten here.
	 */
	FHttpResultCallback MakeCorsResultCallback(const FHttpResultCallback& OnComplete, const FString& AllowedOrigin)
	{
		return [OnComplete, AllowedOrigin](TUniquePtr<FHttpServerResponse>&& Response)
		{
			// A response whose headers are never serialized cannot carry these, and stamping it would only churn the map.
			if (Response.IsValid() && !EnumHasAnyFlags(Response->Flags, EHttpServerResponseFlags::SkipHeaderWrite))
			{
				if (AllowedOrigin.IsEmpty())
				{
					AddVaryOriginHeader(*Response);
				}
				else
				{
					AddCorsHeaders(*Response, AllowedOrigin);
				}
			}
			OnComplete(MoveTemp(Response));
		};
	}

	/**
	 * Validates the Origin header to prevent DNS rebinding attacks per MCP spec.
	 * Allows requests with no Origin (non-browser clients), or Origin accepted by IsOriginAllowed.
	 * Returns true if the request is allowed, false if it was rejected (and OnComplete was called).
	 * OutAllowedOrigin receives the accepted Origin so the response can echo it, and stays empty when the request carried none.
	 */
	bool ValidateOriginHeader(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete, FString& OutAllowedOrigin)
	{
		OutAllowedOrigin.Reset();

		const TArray<FString>* OriginHeaders = Request.Headers.Find(OriginHeader);
		if (!OriginHeaders)
		{
			// No Origin header: non-browser client, allow
			return true;
		}

		if (OriginHeaders->Num() != 1)
		{
			CompleteWithResponseCode(MakeCorsResultCallback(OnComplete, FString()), EHttpServerResponseCodes::Forbidden);
			return false;
		}

		const FString& Origin = (*OriginHeaders)[0];
		if (!IsOriginAllowed(Origin))
		{
			// Counts the configured entries rather than listing them, because any page can drive this path at request rate and the list would size the output.
			UE_LOGF(LogModelContextProtocol, Warning, "Rejected request with disallowed Origin: %ls. Allowed are localhost, 127.0.0.1, [::1] and %d configured entries.", *EscapeControlCharactersForLog(Origin), GetAdditionalAllowedOrigins().Num());
			CompleteWithResponseCode(MakeCorsResultCallback(OnComplete, FString()), EHttpServerResponseCodes::Forbidden);
			return false;
		}

		UE_LOGF(LogModelContextProtocol, Verbose, "Accepted request with Origin: %ls", *EscapeControlCharactersForLog(Origin));

		OutAllowedOrigin = Origin;
		return true;
	}

	// A slow task can also hold a modal; the slow task takes precedence because it is what the client waits on.
	void CompleteWithExecutionBlockedRejection(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, bool bSlowTaskInProgress)
	{
		const FString ErrorMessage = bSlowTaskInProgress
			? TEXT("The editor is running a slow task; retry when it finishes.")
			: TEXT("An editor modal dialog is open; retry when it closes.");
		UE_LOGF(LogModelContextProtocol, Verbose, "%ls", *ErrorMessage);

		const TSharedRef<FJsonObject> ErrorData = MakeShared<FJsonObject>();
		ErrorData->SetStringField(TEXT("reason"), bSlowTaskInProgress ? TEXT("slowTaskInProgress") : TEXT("modalDialogOpen"));
		OnComplete(CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(EJsonRpcErrorCode::InternalError), ErrorMessage, EHttpServerResponseCodes::BadRequest, ErrorData));
	}

	void CompleteWithError(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode ErrorCode, const FString& ErrorMessage, EHttpServerResponseCodes ResponseCode = EHttpServerResponseCodes::BadRequest)
	{
		UE_LOGF(LogModelContextProtocol, Error, "%ls", *EscapeControlCharactersForLog(ErrorMessage));
		OnComplete(CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(ErrorCode), ErrorMessage, ResponseCode));
	}

	// A rejection the client alone provokes and can retry: the JSON-RPC error carries the reason, so logging it at Error would let a client replaying request ids flood the log.
	void CompleteWithClientRejection(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode ErrorCode, const FString& ErrorMessage)
	{
		UE_LOGF(LogModelContextProtocol, Verbose, "%ls", *EscapeControlCharactersForLog(ErrorMessage));
		OnComplete(CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(ErrorCode), ErrorMessage, EHttpServerResponseCodes::BadRequest));
	}


	bool SelectRequestProtocolVersion(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FString& Method, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete, TOptional<EProtocolVersion>& OutVersion)
	{
		OutVersion.Reset();
		const TSharedPtr<FJsonObject>* MetadataObject = nullptr;
		if (Params.IsValid())
		{
			Params->TryGetObjectField(TEXT("_meta"), MetadataObject);
		}
		const TSharedPtr<FJsonObject> Metadata = MetadataObject ? *MetadataObject : nullptr;
		if (!UsesRequestMetadata(Request, Method, Metadata))
		{
			return true;
		}

		if (!Metadata.IsValid() || !Metadata->HasTypedField<EJson::String>(ProtocolVersionMetadata) || !Metadata->HasTypedField<EJson::Object>(ClientCapabilitiesMetadata))
		{
			CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, TEXT("Expected protocolVersion string and clientCapabilities object in params._meta"));
			return false;
		}
		if (const TSharedPtr<FJsonValue> ClientInfo = Metadata->TryGetField(ClientInfoMetadata))
		{
			if (ClientInfo->Type != EJson::Object || !ClientInfo->AsObject()->HasTypedField<EJson::String>(TEXT("name")) || !ClientInfo->AsObject()->HasTypedField<EJson::String>(TEXT("version")))
			{
				CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, TEXT("Expected clientInfo with string name and version"));
				return false;
			}
		}
		if (const TSharedPtr<FJsonValue> LogLevel = Metadata->TryGetField(LogLevelMetadata))
		{
			static const TArray<FString> LogLevels = {TEXT("alert"), TEXT("critical"), TEXT("debug"), TEXT("emergency"), TEXT("error"), TEXT("info"), TEXT("notice"), TEXT("warning")};
			if (LogLevel->Type != EJson::String || !LogLevels.ContainsByPredicate([&LogLevel](const FString& Candidate) { return LogLevel->AsString().Equals(Candidate, ESearchCase::CaseSensitive); }))
			{
				CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, TEXT("Expected a valid logLevel string"));
				return false;
			}
		}

		const FString RequestedVersion = Metadata->GetStringField(ProtocolVersionMetadata);
		if (!DoesHeaderMatch(Request, McpProtocolVersionHeader, RequestedVersion) || !DoesHeaderMatch(Request, McpMethodHeader, Method))
		{
			CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::HeaderMismatch, TEXT("Missing, malformed, or conflicting MCP-Protocol-Version or Mcp-Method header"));
			return false;
		}
		const TCHAR* NameField = Method.Equals(Methods::ToolsCall, ESearchCase::CaseSensitive) || Method.Equals(TEXT("prompts/get"), ESearchCase::CaseSensitive) ? TEXT("name") : Method.Equals(Methods::ResourcesRead, ESearchCase::CaseSensitive) ? TEXT("uri") : nullptr;
		if (NameField)
		{
			if (!Params->HasTypedField<EJson::String>(NameField))
			{
				CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, TEXT("Expected a string name or uri parameter"));
				return false;
			}
			if (!DoesHeaderMatch(Request, McpNameHeader, Params->GetStringField(NameField)))
			{
				CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::HeaderMismatch, TEXT("Missing, malformed, or conflicting Mcp-Name header"));
				return false;
			}
		}

		const TOptional<EProtocolVersion> Version = ParseProtocolVersion(RequestedVersion);
		const EProtocolVersion MaximumProtocolVersion = GetConfiguredMaximumProtocolVersion();
		if (Version.IsSet())
		{
			if (!IsObjectMetadataValid(*Params, Version.GetValue()))
			{
				CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, TEXT("Invalid request metadata for the requested protocol version"));
				return false;
			}
			const TSharedPtr<FJsonObject>* ClientInfo = nullptr;
			Metadata->TryGetObjectField(ClientInfoMetadata, ClientInfo);
			if (!AreClientCapabilitiesValid(*Metadata->GetObjectField(ClientCapabilitiesMetadata), Version.GetValue()) || (ClientInfo && !IsClientInfoValid(**ClientInfo, Version.GetValue())))
			{
				CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, TEXT("Invalid client capabilities or clientInfo for the requested protocol version"));
				return false;
			}
		}
		if (!Version.IsSet() || !IsProtocolVersionSupported(Version.GetValue(), MaximumProtocolVersion))
		{
			FJsonDomBuilder::FArray SupportedVersions;
			for (const FString& SupportedVersion : GetEnabledProtocolVersions(MaximumProtocolVersion))
			{
				SupportedVersions.Add(SupportedVersion);
			}
			FJsonDomBuilder::FObject Data;
			Data.Set(TEXT("supported"), SupportedVersions);
			Data.Set(TEXT("requested"), RequestedVersion);
			OnComplete(CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(EJsonRpcErrorCode::UnsupportedProtocolVersion), TEXT("Unsupported protocol version"), EHttpServerResponseCodes::BadRequest, Data.AsJsonObject()));
			return false;
		}
		for (const FProtocolVersionInfo& Entry : GetProtocolVersions())
		{
			if (Entry.Version == Version.GetValue() && Entry.Selection != EProtocolVersionSelection::RequestMetadata)
			{
				CompleteWithClientRejection(OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, TEXT("The requested protocol version uses initialization, not per-request metadata"));
				return false;
			}
		}
		OutVersion = Version;
		return true;
	}

	void CompleteWithResult(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonValue>& Result, EProtocolVersion Version, const FString& Method, const FString* SessionId = nullptr)
	{
		OnComplete(CreateJsonRpcResultResponse(RequestId, Result, Version, Method, SessionId));
	}

	void CompleteWithResult(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, const FJsonDomBuilder::FObject& Result, EProtocolVersion Version, const FString& Method, const FString* SessionId = nullptr)
	{
		OnComplete(CreateJsonRpcResultResponse(RequestId, Result.AsJsonValue(), Version, Method, SessionId));
	}

	template <typename ResultType>
	void CompleteWithResult(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, const ResultType& Result, EProtocolVersion Version, const FString& Method, const FString* SessionId = nullptr)
	{
		TSharedPtr<FJsonObject> JsonResult = FJsonObjectConverter::UStructToJsonObject<ResultType>(Result);
		if (!ensure(JsonResult.IsValid()))
		{
			CompleteWithError(OnComplete, RequestId, EJsonRpcErrorCode::InternalError, FString::Printf(TEXT("Error forming response")));
			return;
		}

		TSharedPtr<FJsonValue> JsonResultValue = MakeShared<FJsonValueObject>(JsonResult);
		CompleteWithResult(OnComplete, RequestId, JsonResultValue, Version, Method, SessionId);
	}

	// Refuses a known tool's tools/call with a tool error the model can read, with ToolCallRefusalMetadata proof that it never started.
	static void CompleteWithExecutionBlockedToolError(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, EProtocolVersion Version, const FString& ToolName, const FString* SessionId, bool bSlowTaskInProgress)
	{
		const FModelContextProtocolToolResult ErrorResult = MakeErrorResult(bSlowTaskInProgress
			? TEXT("Not run: the Unreal Editor is running a slow task, which blocks editor tools. This call made no changes. "
				"The task must finish before this call can run, so wait for it to finish, then retry. Retrying while it runs returns this message again.")
			: TEXT("Not run: the Unreal Editor is showing a modal dialog, which blocks editor tools. This call made no changes. "
				"The dialog must close before this call can run, so ask the user to close it, then retry. Retrying while it is open returns this message again."));
		const TSharedRef<FJsonObject> Proof = MakeShared<FJsonObject>();
		Proof->SetNumberField(TEXT("version"), 1);
		const TSharedRef<FJsonObject> Metadata = MakeShared<FJsonObject>();
		Metadata->SetObjectField(ToolCallRefusalMetadata, Proof);
		ErrorResult.JsonObject->SetObjectField(TEXT("_meta"), Metadata);
		UE_LOGF(LogModelContextProtocol, Verbose, "Refused tool '%ls' because a modal dialog or slow task blocks execution", *EscapeControlCharactersForLog(ToolName));
		const TSharedPtr<FJsonValue> ResultValue = MakeShared<FJsonValueObject>(ErrorResult.JsonObject);
		CompleteWithResult(OnComplete, RequestId, ResultValue, Version, Methods::ToolsCall, SessionId);
	}

	void CompleteWithResponseCode(const FHttpResultCallback& OnComplete, EHttpServerResponseCodes ResponseCode)
	{
		TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
		Response->Code = ResponseCode;
		OnComplete(MoveTemp(Response));
	}

	void SendProgressUpdate(const FHttpResultCallback& ResponseCallback, const TSharedRef<FJsonValue>& ProgressToken, int32 Progress)
	{
		ResponseCallback(CreateJsonRpcProgressResponse(ProgressToken, Progress));
	}

}

bool FModelContextProtocolServer::bIsTickingDuringModalLoop = false;

#if WITH_TESTS
namespace UE::ModelContextProtocol
{
	int32 FServerAccessor::GetUnfinishedToolInvocationCount()
	{
		check(IsInGameThread());
		return Private::NumUnfinishedToolInvocations;
	}

	TUniquePtr<FHttpServerResponse> FServerAccessor::CreateResultResponse(const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonValue>& Result, EProtocolVersion Version, const FString& Method, const FString* SessionId)
	{
		return Private::CreateJsonRpcResultResponse(RequestId, Result, Version, Method, SessionId);
	}

	TUniquePtr<FHttpServerResponse> FServerAccessor::CreateErrorResponse(const TSharedPtr<FJsonValue>& RequestId, int32 ErrorCode, const FString& ErrorMessage)
	{
		return Private::CreateJsonRpcErrorResponse(RequestId, ErrorCode, ErrorMessage);
	}
}
#endif

bool FModelContextProtocolServer::IsExecutionBlockedByModalOrSlowTask()
{
	return bIsTickingDuringModalLoop || UE::ModelContextProtocol::Private::IsInInteractiveEditorSlowTask();
}

FModelContextProtocolServer::~FModelContextProtocolServer()
{
	// Resetting ServerLifetimeToken makes any late async completion bail before touching the destroyed server; Stop()'s own cancellation writes stay safe because CancelActiveRequest is static and the callbacks belong to the HTTP server module.
	ServerLifetimeToken.Reset();
	Stop();
}

TSharedPtr<FModelContextProtocolSession> FModelContextProtocolServer::FindSession(const FString& SessionId) const
{
	const TSharedPtr<FModelContextProtocolSession>* SessionPtr = Sessions.FindByPredicate([&SessionId](const TSharedPtr<FModelContextProtocolSession>& Session)
		{
			return Session.IsValid() && Session->ID == SessionId;
		});
	return SessionPtr ? *SessionPtr : nullptr;
}

void FModelContextProtocolServer::CancelActiveRequests(FModelContextProtocolSession& Session, TArray<FDeferredToolCancellation>* OutDeferredToolCancellations)
{
	if (Session.RequestState.ActiveRequests.IsEmpty())
	{
		return;
	}

	UE_LOGF(LogModelContextProtocol, Log, "Session '%ls' teardown: cancelling %d active tool requests.",
		*UE::ModelContextProtocol::EscapeControlCharactersForLog(Session.ID), Session.RequestState.ActiveRequests.Num());

	// Snapshot the keys: each `CancelActiveRequest` removes its own entry, so iterating the live map would invalidate the iterator.
	TArray<FModelContextProtocolToolRequestId> RequestIds;
	Session.RequestState.ActiveRequests.GenerateKeyArray(RequestIds);
	for (const FModelContextProtocolToolRequestId& RequestId : RequestIds)
	{
		CancelActiveRequest(Session.RequestState, RequestId, Session.ID, /*bWriteCancelledResponse*/true, OutDeferredToolCancellations);
	}
}

void FModelContextProtocolServer::CancelActiveRequest(FModelContextProtocolRequestState& InRequestState, FModelContextProtocolToolRequestId RequestId, const FString& SessionId, bool bWriteCancelledResponse, TArray<FDeferredToolCancellation>* OutDeferredToolCancellations)
{
	// Remove the entry before `CancelAsync` so a tool completing synchronously from inside it re-enters `HandleToolResult`, finds nothing, and bails; this primitive then owns the single terminating write.
	FModelContextProtocolToolContext Context;
	if (!InRequestState.ActiveRequests.RemoveAndCopyValue(RequestId, Context))
	{
		return;
	}

	if (Context.Tool.IsValid())
	{
		// Keep request ids reserved while cancelled work drains, with a cap for tools that never complete; invocation serials isolate any reissue admitted past the cap.
		if (!RequestId.InvocationId.IsValid() && !bWriteCancelledResponse && InRequestState.CancelledRequestsPendingCompletion.Num() < UE::ModelContextProtocol::Private::MaxCancelledRequestsPendingCompletionPerSession)
		{
			InRequestState.CancelledRequestsPendingCompletion.Add(RequestId, Context.InvocationSerial);
		}
		FModelContextProtocolToolRequestId InvocationRequestId = RequestId;
		InvocationRequestId.SessionId = SessionId;
		InvocationRequestId.InvocationSerial = Context.InvocationSerial;
		if (OutDeferredToolCancellations)
		{
			// The entry is already gone, so a completion before the drain is discarded like a completion after an ordinary cancellation.
			OutDeferredToolCancellations->Add({Context.Tool, InvocationRequestId});
		}
		else
		{
			Context.Tool->CancelAsync(InvocationRequestId);
		}
	}

	// InternalError (-32603) rather than a -32000..-32099 code: the SDKs assign ConnectionClosed/RequestTimeout in that range, so a client could misread a cancellation as a timeout.
	if (Context.EventStreamWrite.IsSet())
	{
		Context.EventStreamWrite(bWriteCancelledResponse
			? UE::ModelContextProtocol::Private::CreateJsonRpcErrorSSEFrame(
				RequestId.GetRequestId(),
				static_cast<int32>(UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InternalError),
				TEXT("Tool request cancelled by the server."))
			: UE::ModelContextProtocol::Private::CreateEmptySSETerminator());
	}
	else if (Context.OnComplete.IsSet())
	{
		Context.OnComplete(bWriteCancelledResponse
			? UE::ModelContextProtocol::Private::CreateJsonRpcErrorResponse(
				RequestId.GetRequestId(),
				static_cast<int32>(UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InternalError),
				TEXT("Tool request cancelled by the server."),
				EHttpServerResponseCodes::Ok)
			: UE::ModelContextProtocol::Private::CreateJsonRpcNoContentResponse());
	}
}

void FModelContextProtocolServer::DrainDeferredToolCancellations(TArray<FDeferredToolCancellation> Cancellations)
{
	for (const FDeferredToolCancellation& Cancellation : Cancellations)
	{
		Cancellation.Tool->CancelAsync(Cancellation.RequestId);
	}
}

void FModelContextProtocolServer::Start(uint32 Port, const FString& UrlPath)
{
	if (bStopping)
	{
		UE_LOGF(LogModelContextProtocol, Warning, "MCP server start was ignored because the server is stopping.");
		return;
	}
	const FHttpPath McpServerPath = UrlPath;
	if (!McpServerPath.IsValidPath())
	{
		UE_LOGF(LogModelContextProtocol, Error, "Invalid MCP server URL path '%ls' configured; server will not start. Set a valid path (e.g. '/mcp') in Project Settings -> Plugins -> Model Context Protocol.", *UrlPath);
		return;
	}

	// GetHttpRouter only attempts StartListening while listeners are already enabled, so a router requested before this point comes back valid whatever the port's state and bFailOnBindFailure has nothing to report.
	FHttpServerModule::Get().StartAllListeners();

	// Acquire before tearing anything down. Stop() cancels every in-flight tool call and ends every session, so a running server must not be given up until the requested listener is active. Requesting a different port leaves the current listener alone, and requesting the same one hands back the listener already serving it.
	UE::ModelContextProtocol::UE59::PinListenerBindAddress(Port); // UE59 (MCP-14): loopback only, whatever the ini's default
	TSharedPtr<IHttpRouter> AcquiredRouter = FHttpServerModule::Get().GetHttpRouter(Port, /*bFailOnBindFailure=*/true);
	// UE59 (MCP-11): with -ModelContextProtocolPort=auto, another process can take the probed port before the bind: try the next ones.
	for (int32 Attempt = 0; !AcquiredRouter.IsValid() && Attempt < 16; ++Attempt)
	{
		const TOptional<uint32> NextPort = UE::ModelContextProtocol::UE59::NextAutoPort(Port);
		if (!NextPort.IsSet())
		{
			break;
		}
		Port = NextPort.GetValue();
		UE::ModelContextProtocol::UE59::PinListenerBindAddress(Port); // UE59 (MCP-14)
		AcquiredRouter = FHttpServerModule::Get().GetHttpRouter(Port, /*bFailOnBindFailure=*/true);
	}
	if (!AcquiredRouter.IsValid())
	{
		// A refused restart is a different outcome from a refused start, and the operator has to know which one they got: nothing is serving, or the old endpoint still is and clients aimed at the new port will find nothing.
		if (HttpRouter.IsValid())
		{
			UE_LOGF(LogModelContextProtocol, Error, "MCP server listener could not start on port %u, so it keeps serving port %u. The preceding LogHttpListener error gives the reason.", Port, ActivePort);
		}
		else
		{
			UE_LOGF(LogModelContextProtocol, Error, "MCP server listener could not start on port %u. The preceding LogHttpListener error gives the reason. Set a different port in Editor Preferences -> Plugins -> Model Context Protocol, or pass -ModelContextProtocolPort=N.", Port);
		}
		return;
	}

	if (HttpRouter.IsValid())
	{
		UE_LOGF(LogModelContextProtocol, Warning, "MCP server is already running on port %u, stopping first.", ActivePort);
		// Tool cancellation code can destroy this server; if it did, the lifetime token has expired.
		const TWeakPtr<bool> WeakServerLifetimeToken = ServerLifetimeToken;
		Stop();
		if (!WeakServerLifetimeToken.IsValid())
		{
			return;
		}
	}

	HttpRouter = MoveTemp(AcquiredRouter);
	ActivePort = Port;
	ActiveUrlPath = UrlPath;

	// POST handlers opt into losing half-closed responses so disconnected tool calls can be cancelled.
	FHttpRouteOptions PostRouteOptions;
	PostRouteOptions.bDetectClientDisconnect = true;

	MainMcpRoute = HttpRouter->BindRoute(McpServerPath, EHttpServerRequestVerbs::VERB_POST, FHttpRequestHandler::CreateRaw(this, &FModelContextProtocolServer::ProcessPostRequest), PostRouteOptions);

	SseMcpRoute = HttpRouter->BindRoute(McpServerPath, EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateRaw(this, &FModelContextProtocolServer::ProcessGetRequest));

	DeleteMcpRoute = HttpRouter->BindRoute(McpServerPath, EHttpServerRequestVerbs::VERB_DELETE,
		FHttpRequestHandler::CreateRaw(this, &FModelContextProtocolServer::ProcessDeleteRequest));

	OptionsMcpRoute = HttpRouter->BindRoute(McpServerPath, EHttpServerRequestVerbs::VERB_OPTIONS,
		FHttpRequestHandler::CreateRaw(this, &FModelContextProtocolServer::ProcessOptionsRequest));
	if (!MainMcpRoute.IsValid() || !SseMcpRoute.IsValid() || !DeleteMcpRoute.IsValid() || !OptionsMcpRoute.IsValid())
	{
		UE_LOGF(LogModelContextProtocol, Error, "MCP server could not bind all routes on port %u at URL path '%ls'.", ActivePort, *ActiveUrlPath);
		Stop();
		return;
	}

	UE_LOGF(LogModelContextProtocol, Log, "Starting MCP server on port %u at URL path '%ls' (override with -ModelContextProtocolPort=N).", ActivePort, *ActiveUrlPath);
	UE_LOGF(LogModelContextProtocol, Warning, "Data transmitted via this plugin to your connected LLM service is Licensed Technology under the UE EULA. You are responsible for ensuring your LLM provider does not use it as training input. See Section 6(e) of the UE EULA for full terms.");

	// UE59 (MCP-11, MCP-14): instance record; say when requests need the bearer token.
	UE::ModelContextProtocol::UE59::WriteInstanceRecord(ActivePort, ActiveUrlPath);
	if (UE::ModelContextProtocol::UE59::IsTokenRequired(ActivePort))
	{
		UE::ModelContextProtocol::UE59::GetOrCreateToken();
		UE_LOGF(LogModelContextProtocol, Log, "MCP requests need 'Authorization: Bearer <token>'; the token is in '%ls'.", *UE::ModelContextProtocol::UE59::GetTokenFilePath());
	}

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("ModelContextProtocolServer"), 0.0f, [this](float DeltaTime)
	{
		Tick(DeltaTime);
		return true;
	});
}

void FModelContextProtocolServer::Stop()
{
	UE::ModelContextProtocol::UE59::CancelAllJobs(); // UE59 (MCP-10): no job, wait or tool reference outlives the server
	if (bStopping)
	{
		return;
	}
	bStopping = true;
	const TWeakPtr<bool> WeakServerLifetimeToken = ServerLifetimeToken;
	ON_SCOPE_EXIT { if (WeakServerLifetimeToken.IsValid()) { bStopping = false; } };
	FModelContextProtocolRequestState RequestsToEnd = MoveTemp(RequestState);
	RequestState = {};
	TArray<FDeferredToolCancellation> Cancellations = MoveTemp(DeferredToolCancellations);

	// Remove session routing before cancellation so synchronous completions cannot reply through a stopped session.
	TArray<TSharedPtr<FModelContextProtocolSession>> SessionsToEnd = MoveTemp(Sessions);
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	if (HttpRouter.IsValid())
	{
		if (MainMcpRoute.IsValid())
		{
			HttpRouter->UnbindRoute(MainMcpRoute);
		}

		if (SseMcpRoute.IsValid())
		{
			HttpRouter->UnbindRoute(SseMcpRoute);
		}

		if (DeleteMcpRoute.IsValid())
		{
			HttpRouter->UnbindRoute(DeleteMcpRoute);
		}

		if (OptionsMcpRoute.IsValid())
		{
			HttpRouter->UnbindRoute(OptionsMcpRoute);
		}
	}

	MainMcpRoute.Reset();
	SseMcpRoute.Reset();
	DeleteMcpRoute.Reset();
	OptionsMcpRoute.Reset();
	HttpRouter.Reset();
	if (ActivePort != 0)
	{
		UE::ModelContextProtocol::UE59::RemoveInstanceRecord(); // UE59 (MCP-11)
	}
	ActivePort = 0;
	ActiveUrlPath.Reset();

	for (const TSharedPtr<FModelContextProtocolSession>& Session : SessionsToEnd)
	{
		if (!Session.IsValid())
		{
			continue;
		}

		CancelActiveRequests(*Session);

		// Only emit SessionEnd for sessions that reached Initialized; SessionStart is emitted from
		// ProcessInitializedNotificationJsonRpcCall, so an Initializing session has no paired Start.
		if (Session->Status == EModelContextProtocolSessionStatus::Initialized)
		{
			UE::ModelContextProtocol::Analytics::RecordSessionEndEvent(Session->ID);
		}
	}

	TArray<FModelContextProtocolToolRequestId> RequestIds;
	RequestsToEnd.ActiveRequests.GenerateKeyArray(RequestIds);
	for (const FModelContextProtocolToolRequestId& RequestId : RequestIds)
	{
		CancelActiveRequest(RequestsToEnd, RequestId, FString());
	}

	// Drained inside the modal loop because no ordinary tick follows a stopped server.
	DrainDeferredToolCancellations(MoveTemp(Cancellations));
}

bool FModelContextProtocolServer::IsRunning() const
{
	return HttpRouter.IsValid() && MainMcpRoute.IsValid() && SseMcpRoute.IsValid() && DeleteMcpRoute.IsValid() && OptionsMcpRoute.IsValid();
}

uint32 FModelContextProtocolServer::GetPort() const
{
	return ActivePort;
}

const FString& FModelContextProtocolServer::GetUrlPath() const
{
	return ActiveUrlPath;
}

FString FModelContextProtocolServer::GetUrl() const
{
	if (!IsRunning())
	{
		return FString();
	}
	return UE::ModelContextProtocol::FormatServerUrl(GetPort(), GetUrlPath());
}

void FModelContextProtocolServer::ScheduleToolsListChangedBroadcast()
{
	// Defer the actual SSE write until the next Tick. Without this hop, a caller running on the
	// stack of an in-flight tool handler (e.g. `FLoadToolsetTool::Run` invoking `RegisterToolset`)
	// would reenter the HTTP connection state machine mid-write and trip the
	// `AwaitingProcessing == State` assertion in `FHttpConnection::CompleteRead`.
	// A modal opened by that handler still runs `Tick` on its stack, but `TickDuringModalLoop` ticks the listener first, so writes drain as in an ordinary tick.
	bToolsListChangedBroadcastScheduled = true;
}

bool FModelContextProtocolServer::ValidateRequestHeaders(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete) const
{
	if (const TArray<FString>* SessionHeaders = Request.Headers.Find(UE::ModelContextProtocol::Private::McpSessionIdHeader); SessionHeaders && SessionHeaders->Num() != 1)
	{
		UE::ModelContextProtocol::Private::CompleteWithResponseCode(OnComplete, EHttpServerResponseCodes::BadRequest);
		return false;
	}

	FString SessionId;
	TSharedPtr<FModelContextProtocolSession> Session;
	if (UE::ModelContextProtocol::Private::GetSessionIdFromRequestHeaders(Request, SessionId))
	{
		Session = FindSession(SessionId);
		if (!Session.IsValid())
		{
			UE::ModelContextProtocol::Private::CompleteWithResponseCode(OnComplete, EHttpServerResponseCodes::NotFound);
			return false;
		}
	}

	FString HeaderProtocolVersion;
	if (UE::ModelContextProtocol::Private::GetProtocolVersionFromRequestHeaders(Request, HeaderProtocolVersion))
	{
		const TOptional<UE::ModelContextProtocol::EProtocolVersion> Version = UE::ModelContextProtocol::ParseProtocolVersion(HeaderProtocolVersion);
		if (!Version.IsSet() || (Session.IsValid() ? Version.GetValue() != Session->NegotiatedProtocolVersion : !UE::ModelContextProtocol::IsProtocolVersionSupported(Version.GetValue(), UE::ModelContextProtocol::Private::GetConfiguredMaximumProtocolVersion())))
		{
			UE::ModelContextProtocol::Private::CompleteWithResponseCode(OnComplete, EHttpServerResponseCodes::BadRequest);
			return false;
		}
	}
	return true;
}

void FModelContextProtocolServer::TickDuringModalLoop(float DeltaTime)
{
	check(IsInGameThread());

	if (!IsRunning())
	{
		return;
	}

	checkf(!bIsTickingDuringModalLoop, TEXT("TickDuringModalLoop must not be re-entered; the modal dialog pump's re-entry guard prevents this."));
	TGuardValue<bool> ModalLoopGuard(bIsTickingDuringModalLoop, true);
	const TWeakPtr<bool> WeakServerLifetimeToken = ServerLifetimeToken;

	// Only this server's listener: ticking every listener would run other modules' route handlers inside the modal.
	FHttpServerModule::Get().TickListener(ActivePort, DeltaTime);

	// Another route handler on this port can destroy the server.
	if (!WeakServerLifetimeToken.IsValid())
	{
		return;
	}

	Tick(DeltaTime);
}

bool FModelContextProtocolServer::ProcessPostRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	FString AllowedOrigin;
	if (!UE::ModelContextProtocol::Private::ValidateOriginHeader(Request, OnComplete, AllowedOrigin))
	{
		return true;
	}

	// The wrapped callback is what travels onward, so the SSE stream-opening write that ProcessJsonRpcCall reaches carries the CORS headers too.
	const FHttpResultCallback CorsOnComplete = UE::ModelContextProtocol::Private::MakeCorsResultCallback(OnComplete, AllowedOrigin);
	if (!UE::ModelContextProtocol::UE59::AuthorizeRequest(ActivePort, Request, CorsOnComplete)) // UE59 (MCP-14)
	{
		return true;
	}

	TSharedPtr<FJsonObject> RequestBodyObject;
	const UE::ModelContextProtocol::EJsonValidationResult ValidationResult = UE::ModelContextProtocol::Private::ParseJsonRequestBody(Request.Body, RequestBodyObject);
	if (ValidationResult == UE::ModelContextProtocol::EJsonValidationResult::DepthLimitExceeded)
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, UE::ModelContextProtocol::Private::GetUnknownRequestIdForError(Request, nullptr), UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("JSON body exceeds the maximum JSON container depth of %d."), UE::ModelContextProtocol::MaximumJsonContainerDepth));
		return true;
	}
	if (ValidationResult != UE::ModelContextProtocol::EJsonValidationResult::Valid)
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, UE::ModelContextProtocol::Private::GetUnknownRequestIdForError(Request, nullptr), UE::ModelContextProtocol::Private::EJsonRpcErrorCode::ParseError, TEXT("Invalid JSON body"));
		return true;
	}
	if (!RequestBodyObject.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, UE::ModelContextProtocol::Private::GetUnknownRequestIdForError(Request, nullptr), UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("Expected a JSON-RPC request object"));
		return true;
	}

	// jsonrpc
	FString RequestJsonRpcVersion;
	if (!RequestBodyObject->HasTypedField<EJson::String>(TEXT("jsonrpc")) || !RequestBodyObject->TryGetStringField(TEXT("jsonrpc"), RequestJsonRpcVersion) || RequestJsonRpcVersion != UE::ModelContextProtocol::JsonRpcVersion)
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, UE::ModelContextProtocol::Private::GetUnknownRequestIdForError(Request, RequestBodyObject), UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Unexpected jsonrpc version %s. Must be %s"), *RequestJsonRpcVersion, UE::ModelContextProtocol::JsonRpcVersion));
		return true;
	}

	const TSharedPtr<FJsonValue> RequestId = RequestBodyObject->TryGetField(TEXT("id"));
	if (RequestId.IsValid() && !FModelContextProtocolToolRequestId(RequestId).IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, UE::ModelContextProtocol::Private::GetUnknownRequestIdForError(Request, RequestBodyObject), UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("Request id must be a string or integer"));
		return true;
	}

	// method
	FString Method;
	if (!RequestBodyObject->HasTypedField<EJson::String>(TEXT("method")) || !RequestBodyObject->TryGetStringField(TEXT("method"), Method))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, UE::ModelContextProtocol::Private::GetUnknownRequestIdForError(Request, RequestBodyObject), UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("Missing required field \"method\""));
		return true;
	}

	// params
	if (RequestBodyObject->HasField(TEXT("params")) && !RequestBodyObject->HasTypedField<EJson::Object>(TEXT("params")))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected object 'params' in JSON-RPC request"));
		return true;
	}
	const TSharedPtr<FJsonObject>* ParamsObject = nullptr;
	RequestBodyObject->TryGetObjectField(TEXT("params"), ParamsObject);

	const TSharedPtr<FJsonObject> Params = ParamsObject ? *ParamsObject : nullptr;
	if (Params.IsValid() && Params->HasField(TEXT("_meta")))
	{
		if (!Params->HasTypedField<EJson::Object>(TEXT("_meta")))
		{
			UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected object '_meta' in JSON-RPC params"));
			return true;
		}
		const TSharedPtr<FJsonValue> ProgressToken = Params->GetObjectField(TEXT("_meta"))->TryGetField(TEXT("progressToken"));
		if (RequestId.IsValid() && ProgressToken.IsValid() && !FModelContextProtocolToolRequestId(ProgressToken).IsValid())
		{
			UE::ModelContextProtocol::Private::CompleteWithClientRejection(CorsOnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected string or integer 'progressToken' in request metadata"));
			return true;
		}
	}
	TOptional<UE::ModelContextProtocol::EProtocolVersion> Version;
	const bool bIsInitialization = Method.Equals(UE::ModelContextProtocol::Private::Methods::Initialize, ESearchCase::CaseSensitive);
	if (!bIsInitialization && !UE::ModelContextProtocol::Private::SelectRequestProtocolVersion(Request, RequestId, Method, Params, CorsOnComplete, Version))
	{
		return true;
	}
	if (bIsInitialization)
	{
		FString HeaderProtocolVersion;
		if (UE::ModelContextProtocol::Private::GetProtocolVersionFromRequestHeaders(Request, HeaderProtocolVersion))
		{
			const TOptional<UE::ModelContextProtocol::EProtocolVersion> HeaderVersion = UE::ModelContextProtocol::ParseProtocolVersion(HeaderProtocolVersion);
			if (!HeaderVersion.IsSet() || !UE::ModelContextProtocol::IsProtocolVersionSupported(HeaderVersion.GetValue(), UE::ModelContextProtocol::Private::GetConfiguredMaximumProtocolVersion()))
			{
				UE::ModelContextProtocol::Private::CompleteWithResponseCode(CorsOnComplete, EHttpServerResponseCodes::BadRequest);
				return true;
			}
		}
	}
	if (!Version.IsSet() && !bIsInitialization && !ValidateRequestHeaders(Request, CorsOnComplete))
	{
		return true;
	}
	return ProcessJsonRpcCall(Request, RequestId, Method, Params, Version, CorsOnComplete);
}

bool FModelContextProtocolServer::ProcessJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FString& Method, const TSharedPtr<FJsonObject>& Params, TOptional<UE::ModelContextProtocol::EProtocolVersion> Version, const FHttpResultCallback& OnComplete)
{
	if (bStopping)
	{
		OnComplete(UE::ModelContextProtocol::Private::CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InternalError), TEXT("Server is stopping"), EHttpServerResponseCodes::ServiceUnavail));
		return true;
	}
	TSharedPtr<FModelContextProtocolSession> Session;
	if (!Version.IsSet())
	{
		if (!RequestId.IsValid() && !Method.Equals(UE::ModelContextProtocol::Private::Methods::NotificationsInitialized, ESearchCase::CaseSensitive) && !Method.Equals(UE::ModelContextProtocol::Private::Methods::NotificationsCancelled, ESearchCase::CaseSensitive))
		{
			UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::MethodNotFound, TEXT("Unsupported notification method"));
			return true;
		}

		// Bootstrap methods need no session, but supplied headers have already passed validation.
		if (Method.Equals(UE::ModelContextProtocol::Private::Methods::Ping, ESearchCase::CaseSensitive))
		{
			return ProcessPingJsonRpcCall(Request, RequestId, OnComplete);
		}
		if (Method.Equals(UE::ModelContextProtocol::Private::Methods::Initialize, ESearchCase::CaseSensitive))
		{
			return ProcessInitializeJsonRpcCall(Request, RequestId, Params, OnComplete);
		}
		if (!UE::ModelContextProtocol::Private::GetPostInitMethods().ContainsByPredicate([&Method](const FString& Candidate) { return Method.Equals(Candidate, ESearchCase::CaseSensitive); }))
		{
			UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::MethodNotFound, FString::Printf(TEXT("Call to unknown method \"%s\""), *Method));
			return true;
		}
		FString SessionId;
		if (!UE::ModelContextProtocol::Private::GetSessionIdFromRequestHeaders(Request, SessionId))
		{
			UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Missing required Mcp-Session-Id header for '%s'"), *Method));
			return true;
		}
		Session = FindSession(SessionId);
		if (!Session.IsValid())
		{
			UE::ModelContextProtocol::Private::CompleteWithResponseCode(OnComplete, EHttpServerResponseCodes::NotFound);
			return true;
		}
		Version = Session->NegotiatedProtocolVersion;
		if (Params.IsValid() && !UE::ModelContextProtocol::Private::IsObjectMetadataValid(*Params, Version.GetValue()))
		{
			UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Invalid request metadata for the negotiated protocol version"));
			return true;
		}
	}
	else
	{
		if (Version.GetValue() != UE::ModelContextProtocol::EProtocolVersion::Version2026_07_28 || !RequestId.IsValid() || (!Method.Equals(UE::ModelContextProtocol::Private::Methods::ServerDiscover, ESearchCase::CaseSensitive) && !Method.Equals(UE::ModelContextProtocol::Private::Methods::ToolsList, ESearchCase::CaseSensitive) && !Method.Equals(UE::ModelContextProtocol::Private::Methods::ToolsCall, ESearchCase::CaseSensitive) && !Method.Equals(UE::ModelContextProtocol::Private::Methods::ResourcesList, ESearchCase::CaseSensitive) && !Method.Equals(UE::ModelContextProtocol::Private::Methods::ResourcesRead, ESearchCase::CaseSensitive) && !Method.Equals(UE::ModelContextProtocol::Private::Methods::ExecutionStateGet, ESearchCase::CaseSensitive)))
		{
			OnComplete(UE::ModelContextProtocol::Private::CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(UE::ModelContextProtocol::Private::EJsonRpcErrorCode::MethodNotFound), TEXT("Method is not available for the selected protocol version"), EHttpServerResponseCodes::NotFound));
			return true;
		}
		if (Method.Equals(UE::ModelContextProtocol::Private::Methods::ServerDiscover, ESearchCase::CaseSensitive))
		{
			FJsonDomBuilder::FArray SupportedVersions;
			for (const FString& SupportedVersion : UE::ModelContextProtocol::GetEnabledProtocolVersions(UE::ModelContextProtocol::Private::GetConfiguredMaximumProtocolVersion()))
			{
				SupportedVersions.Add(SupportedVersion);
			}
			FJsonDomBuilder::FObject Capabilities;
			Capabilities.Set(TEXT("resources"), FJsonDomBuilder::FObject());
			Capabilities.Set(TEXT("tools"), FJsonDomBuilder::FObject());
			FJsonDomBuilder::FObject Result;
			Result.Set(TEXT("supportedVersions"), SupportedVersions);
			Result.Set(TEXT("capabilities"), Capabilities);
			UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, Result, Version.GetValue(), Method);
			return true;
		}
	}

	// Run this check after session validation so a stale session gets 404 and can reinitialize during a modal or slow task.
	// tools/call is refused in ProcessToolCallJsonRpcCall instead, after its params, tool lookup and duplicate-id checks, so those errors still win.
	if (IsExecutionBlockedByModalOrSlowTask() && !UE::ModelContextProtocol::Private::IsServedDuringModalLoop(Method)
		&& !Method.Equals(UE::ModelContextProtocol::Private::Methods::ToolsCall, ESearchCase::CaseSensitive))
	{
		UE::ModelContextProtocol::Private::CompleteWithExecutionBlockedRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::IsInInteractiveEditorSlowTask());
		return true;
	}

	if (Method.Equals(UE::ModelContextProtocol::Private::Methods::ExecutionStateGet, ESearchCase::CaseSensitive))
	{
		return ProcessGetExecutionStateJsonRpcCall(Request, RequestId, Params, Session, Version.GetValue(), OnComplete);
	}

	if (Method.Equals(UE::ModelContextProtocol::Private::Methods::NotificationsInitialized, ESearchCase::CaseSensitive))
	{
		return ProcessInitializedNotificationJsonRpcCall(Request, RequestId, Params, Session.ToSharedRef(), OnComplete);
	}
	if (Method.Equals(UE::ModelContextProtocol::Private::Methods::NotificationsCancelled, ESearchCase::CaseSensitive))
	{
		return ProcessNotificationCancelledJsonRpcCall(Request, RequestId, Params, Session.ToSharedRef(), OnComplete);
	}
	if (Method.Equals(UE::ModelContextProtocol::Private::Methods::ToolsList, ESearchCase::CaseSensitive))
	{
		return ProcessListToolsJsonRpcCall(Request, RequestId, Params, Version.GetValue(), OnComplete);
	}
	if (Method.Equals(UE::ModelContextProtocol::Private::Methods::ToolsCall, ESearchCase::CaseSensitive))
	{
		return ProcessToolCallJsonRpcCall(Request, RequestId, Params, Session, Version.GetValue(), OnComplete);
	}
	if (Method.Equals(UE::ModelContextProtocol::Private::Methods::ResourcesList, ESearchCase::CaseSensitive))
	{
		return ProcessListResourcesJsonRpcCall(Request, RequestId, Params, Version.GetValue(), OnComplete);
	}
	check(Method.Equals(UE::ModelContextProtocol::Private::Methods::ResourcesRead, ESearchCase::CaseSensitive));
	return ProcessReadResourceJsonRpcCall(Request, RequestId, Params, Version.GetValue(), OnComplete);
}

bool FModelContextProtocolServer::ProcessPingJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FHttpResultCallback& OnComplete)
{
	const TOptional<UE::ModelContextProtocol::EProtocolVersion> BootstrapVersion = UE::ModelContextProtocol::SelectInitializationProtocolVersion(UE::ModelContextProtocol::ProtocolVersion, UE::ModelContextProtocol::Private::GetConfiguredMaximumProtocolVersion());
	if (!BootstrapVersion.IsSet())
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("No initialization protocol version is supported"));
		return true;
	}

	// Reply with an empty result per spec for ping.
	UE_LOGF(LogModelContextProtocol, Log, "Replying to Ping");
	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, FModelContextProtocolPingResult(), BootstrapVersion.GetValue(), UE::ModelContextProtocol::Private::Methods::Ping);
	return true;
}

bool FModelContextProtocolServer::ProcessInitializeJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete)
{
	if (!Params.IsValid() || !Params->HasTypedField<EJson::String>(TEXT("protocolVersion")))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected initialize params with a protocolVersion string"));
		return true;
	}

	const FString RequestedVersion = Params->GetStringField(TEXT("protocolVersion"));
	// Negotiate protocol version per MCP spec:
	// If the server supports the client's version, respond with that version.
	// Otherwise, respond with the server's preferred supported initialization version.
	const TOptional<UE::ModelContextProtocol::EProtocolVersion> SelectedVersion = UE::ModelContextProtocol::SelectInitializationProtocolVersion(RequestedVersion, UE::ModelContextProtocol::Private::GetConfiguredMaximumProtocolVersion());
	if (!SelectedVersion.IsSet())
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("No initialization protocol version is supported"));
		return true;
	}
	if (!UE::ModelContextProtocol::Private::IsObjectMetadataValid(*Params, SelectedVersion.GetValue()))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Invalid request metadata for the selected initialization version"));
		return true;
	}
	if (!Params->HasTypedField<EJson::Object>(TEXT("capabilities")) || !Params->HasTypedField<EJson::Object>(TEXT("clientInfo")) || !UE::ModelContextProtocol::Private::AreClientCapabilitiesValid(*Params->GetObjectField(TEXT("capabilities")), SelectedVersion.GetValue()) || !UE::ModelContextProtocol::Private::IsClientInfoValid(*Params->GetObjectField(TEXT("clientInfo")), SelectedVersion.GetValue()))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Invalid client capabilities or clientInfo for the selected initialization version"));
		return true;
	}
	const FString NegotiatedVersion = UE::ModelContextProtocol::ToString(SelectedVersion.GetValue());
	UE_LOGF(LogModelContextProtocol, Display, "Client requested protocol version '%ls', negotiated '%ls'", *UE::ModelContextProtocol::EscapeControlCharactersForLog(RequestedVersion), *NegotiatedVersion);

	// Create a new session for this client
	TSharedPtr<FModelContextProtocolSession> Session = MakeShared<FModelContextProtocolSession>(SelectedVersion.GetValue());
	Session->ID = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	Session->Status = EModelContextProtocolSessionStatus::Initializing;
	Session->ClientAddress = Request.PeerAddress;
	const TSharedPtr<FJsonObject>& Capabilities = Params->GetObjectField(TEXT("capabilities"));
	const TSharedPtr<FJsonObject>* Roots = nullptr;
	if (Capabilities->TryGetObjectField(TEXT("roots"), Roots))
	{
		FModelContextProtocolRootsCapability RootsCapability;
		if (const TSharedPtr<FJsonValue> ListChanged = (*Roots)->TryGetField(TEXT("listChanged")))
		{
			RootsCapability.ListChanged = ListChanged->AsBool();
		}
		Session->ClientCapabilities.Roots = MoveTemp(RootsCapability);
	}
	if (Capabilities->HasField(TEXT("sampling")))
	{
		Session->ClientCapabilities.Sampling = FModelContextProtocolSamplingCapability();
	}
	if ((SelectedVersion.GetValue() == UE::ModelContextProtocol::EProtocolVersion::Version2025_06_18 || SelectedVersion.GetValue() == UE::ModelContextProtocol::EProtocolVersion::Version2025_11_25) && Capabilities->HasField(TEXT("elicitation")))
	{
		Session->ClientCapabilities.Elicitation = FModelContextProtocolElicitationCapability();
	}
	Sessions.Add(Session);
	UE_LOGF(LogModelContextProtocol, Log, "Initializing new session: %ls", *UE::ModelContextProtocol::EscapeControlCharactersForLog(Session->ID));

	// Reply with server capabilities
	FModelContextProtocolInitializeResult InitializeResult;
	InitializeResult.ProtocolVersion = NegotiatedVersion;
	InitializeResult.ServerInfo.Name = UE::ModelContextProtocol::DefaultServerName;
	InitializeResult.ServerInfo.Version = FEngineVersion::Current().ToString(EVersionComponent::Changelist);
	FModelContextProtocolToolsCapability ToolsCapability;
	ToolsCapability.ListChanged = true;
	InitializeResult.Capabilities.Tools = ToolsCapability;
	InitializeResult.Capabilities.Resources = FModelContextProtocolResourcesCapability();

	const TArray<FString> Instructions = IModelContextProtocolModule::GetChecked().GatherInstructions();
	if (!Instructions.IsEmpty())
	{
		InitializeResult.Instructions = FString::Join(Instructions, TEXT("\n\n"));
	}

	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, InitializeResult, Session->NegotiatedProtocolVersion, UE::ModelContextProtocol::Private::Methods::Initialize, &Session->ID);
	return true;
}

bool FModelContextProtocolServer::ProcessInitializedNotificationJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete)
{
	Session->Status = EModelContextProtocolSessionStatus::Initialized;
	UE_LOGF(LogModelContextProtocol, Log, "Session initialized: %ls", *UE::ModelContextProtocol::EscapeControlCharactersForLog(Session->ID));

	UE::ModelContextProtocol::Analytics::RecordSessionStartEvent(Session->ID, UE::ModelContextProtocol::ToString(Session->NegotiatedProtocolVersion));

	// Accept notification
	UE::ModelContextProtocol::Private::CompleteWithResponseCode(OnComplete, EHttpServerResponseCodes::Accepted);
	return true;
}

bool FModelContextProtocolServer::ProcessNotificationCancelledJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete)
{
	if (!Params.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, /*RequestId*/nullptr, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Expected params for notifications/cancelled for session: %s"), *Session->ID), EHttpServerResponseCodes::BadRequest);
		return true;
	}

	if (Params->HasField(TEXT("reason")) && !Params->HasTypedField<EJson::String>(TEXT("reason")))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, /*RequestId*/nullptr, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected string cancellation reason"));
		return true;
	}

	const TSharedPtr<FJsonValue> CancelId = Params->TryGetField(TEXT("requestId"));

	if (!FModelContextProtocolToolRequestId(CancelId).IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, /*RequestId*/nullptr, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Expected requestId for notifications/cancelled for session: %s"), *Session->ID), EHttpServerResponseCodes::BadRequest);
		return true;
	}

	FModelContextProtocolToolRequestId ToolRequestId(CancelId.ToSharedRef());

	// A request that already finished is a no-op, not an error, per MCP spec; only the notification is acked.
	CancelActiveRequest(Session->RequestState, ToolRequestId, Session->ID, /*bWriteCancelledResponse*/false, IsExecutionBlockedByModalOrSlowTask() ? &DeferredToolCancellations : nullptr);

	// Accept notification
	UE::ModelContextProtocol::Private::CompleteWithResponseCode(OnComplete, EHttpServerResponseCodes::Accepted);
	return true;
}

bool FModelContextProtocolServer::ProcessGetExecutionStateJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FModelContextProtocolSession>& Session, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete)
{
	double RequestedVersion = 0.0;
	if (!Params.IsValid() || !Params->HasTypedField<EJson::Number>(TEXT("version")) || !Params->TryGetNumberField(TEXT("version"), RequestedVersion) || RequestedVersion != 1.0)
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("com.epicgames.unrealengine/executionState/get requires params.version 1"));
		return true;
	}

	const TSharedRef<FJsonObject> State = MakeShared<FJsonObject>();
	State->SetNumberField(TEXT("version"), 1);
	State->SetBoolField(TEXT("executionBlocked"), IsExecutionBlockedByModalOrSlowTask());
	const TSharedPtr<FJsonValue> ResultValue = MakeShared<FJsonValueObject>(State);
	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultValue, Version, UE::ModelContextProtocol::Private::Methods::ExecutionStateGet, Session.IsValid() ? &Session->ID : nullptr);
	return true;
}

bool FModelContextProtocolServer::ProcessListToolsJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete)
{
	FJsonDomBuilder::FArray ToolsArray;
	const bool bRequiresObjectOutputSchema = Version == UE::ModelContextProtocol::EProtocolVersion::Version2025_06_18 || Version == UE::ModelContextProtocol::EProtocolVersion::Version2025_11_25;

	const IModelContextProtocolModule& ModelContextProtocolModule = IModelContextProtocolModule::GetChecked();
	const TArray<TSharedRef<IModelContextProtocolTool>> Tools = ModelContextProtocolModule.GetTools();
	for (int32 ToolIndex = 0; ToolIndex < Tools.Num(); ++ToolIndex)
	{
		const TSharedRef<IModelContextProtocolTool>& Tool = Tools[ToolIndex];
		const TArray<TSharedRef<IModelContextProtocolTool>>& RegisteredTools = ModelContextProtocolModule.GetTools();
		if ((!RegisteredTools.IsValidIndex(ToolIndex) || RegisteredTools[ToolIndex] != Tool) && !RegisteredTools.Contains(Tool)) { continue; }
		FJsonDomBuilder::FObject ToolObject;
		ToolObject.Set(TEXT("name"), Tool->GetName());
		if (const FString Description = Tool->GetDescription(); !Description.IsEmpty())
		{
			ToolObject.Set(TEXT("description"), Description);
		}
		if (const TSharedPtr<FJsonObject> InputJsonSchemaObject = Tool->GetInputJsonSchema())
		{
			ToolObject.Set(TEXT("inputSchema"), InputJsonSchemaObject);
		}
		if (const TSharedPtr<FJsonObject> OutputJsonSchemaObject = Tool->GetOutputJsonSchema(); OutputJsonSchemaObject.IsValid() && (!bRequiresObjectOutputSchema || (OutputJsonSchemaObject->HasTypedField<EJson::String>(TEXT("type")) && OutputJsonSchemaObject->GetStringField(TEXT("type")).Equals(TEXT("object"), ESearchCase::CaseSensitive))))
		{
			ToolObject.Set(TEXT("outputSchema"), OutputJsonSchemaObject);
		}
		if (const TSharedPtr<FJsonObject> AnnotationsObject = Tool->GetAnnotations())
		{
			ToolObject.Set(TEXT("annotations"), AnnotationsObject);
		}
		const TSharedPtr<FJsonObject>* InputSchema = nullptr;
		if (!UE::ModelContextProtocol::Private::IsJsonObjectSerializable(ToolObject.AsJsonValue()->AsObject()))
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Omitting MCP tool with an invalid or excessive descriptor graph");
			continue;
		}
		if (!ToolObject.AsJsonValue()->AsObject()->TryGetObjectField(TEXT("inputSchema"), InputSchema) || !InputSchema || !InputSchema->IsValid() || !(*InputSchema)->HasTypedField<EJson::String>(TEXT("type")) || !(*InputSchema)->GetStringField(TEXT("type")).Equals(TEXT("object"), ESearchCase::CaseSensitive) || !UE::ModelContextProtocol::Private::AreToolSchemaFieldsValid(**InputSchema, Version) || (Version == UE::ModelContextProtocol::EProtocolVersion::Version2026_07_28 && !UE::ModelContextProtocol::Private::IsParameterHeaderSchemaValid(*InputSchema)) || !UE::ModelContextProtocol::Private::AreToolAnnotationsValid(*ToolObject.AsJsonValue()->AsObject(), Version) || (Version != UE::ModelContextProtocol::EProtocolVersion::Version2024_11_05 && !UE::ModelContextProtocol::Private::IsObjectMetadataValid(*ToolObject.AsJsonValue()->AsObject(), Version)))
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Omitting MCP tool '%ls' with an invalid descriptor", *UE::ModelContextProtocol::EscapeControlCharactersForLog(Tool->GetName()));
			continue;
		}
		const TSharedPtr<FJsonObject>* OutputSchema = nullptr;
		if (Version != UE::ModelContextProtocol::EProtocolVersion::Version2024_11_05 && ToolObject.AsJsonValue()->AsObject()->TryGetObjectField(TEXT("outputSchema"), OutputSchema) && !UE::ModelContextProtocol::Private::AreToolSchemaFieldsValid(**OutputSchema, Version))
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Omitting MCP tool '%ls' with an invalid output schema", *UE::ModelContextProtocol::EscapeControlCharactersForLog(Tool->GetName()));
			continue;
		}
		ToolsArray.Add(ToolObject);
	}

	UE_LOGF(LogModelContextProtocol, Log, "Listing tools (%d)", ToolsArray.Num());

	TArray<TSharedPtr<FJsonValue>> AllTools = ToolsArray.AsJsonValue()->AsArray();
	AllTools.Sort([](const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right)
	{
		return Left->AsObject()->GetStringField(TEXT("name")).Compare(Right->AsObject()->GetStringField(TEXT("name")), ESearchCase::CaseSensitive) < 0;
	});
	UE::ModelContextProtocol::Private::FPaginationResult PaginationResult;
	FString PaginationError;
	if (!UE::ModelContextProtocol::Private::ApplyPagination(AllTools, Params, PaginationResult, PaginationError))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, PaginationError);
		return true;
	}


	FJsonDomBuilder::FObject ResultObject;
	ResultObject.Set(TEXT("tools"), MakeShared<FJsonValueArray>(MoveTemp(PaginationResult.Items)));
	if (PaginationResult.NextCursor.IsSet())
	{
		ResultObject.Set(TEXT("nextCursor"), PaginationResult.NextCursor.GetValue());
	}

	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultObject, Version, UE::ModelContextProtocol::Private::Methods::ToolsList);
	return true;
}

bool FModelContextProtocolServer::ProcessToolCallJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FModelContextProtocolSession>& Session, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete)
{
	if (!Params.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected params for call to tools/call"));
		return true;
	}

	FString ToolName;
	if (!Params->HasTypedField<EJson::String>(TEXT("name")) || !Params->TryGetStringField(TEXT("name"), ToolName) || ToolName.IsEmpty())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected non-empty 'name' param for call to tools/call"));
		return true;
	}
	if (!RequestId.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Invalid request id"));
		return true;
	}

	if (Params->HasField(TEXT("arguments")) && !Params->HasTypedField<EJson::Object>(TEXT("arguments")))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected object 'arguments' param for call to tools/call"));
		return true;
	}

	TSharedPtr<FJsonObject> ToolArguments;
	if (Params->HasTypedField<EJson::Object>(TEXT("arguments")))
	{
		ToolArguments = Params->GetObjectField(TEXT("arguments"));
	}

	const IModelContextProtocolModule& ModelContextProtocolModule = IModelContextProtocolModule::GetChecked();
	TSharedPtr<IModelContextProtocolTool> Tool = ModelContextProtocolModule.FindTool(ToolName);
	if (!Tool.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, FString::Printf(TEXT("Unknown tool: %s"), *ToolName));
		return true;
	}
	// UE59 (MCP-14): read-only mode refuses every tool whose annotations are not readOnlyHint=true, at dispatch.
	if (const TOptional<FString> ReadOnlyRefusal = UE::ModelContextProtocol::UE59::GetReadOnlyRefusal(*Tool))
	{
		UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, TSharedPtr<FJsonValue>(MakeShared<FJsonValueObject>(UE::ModelContextProtocol::MakeErrorResult(ReadOnlyRefusal.GetValue()).JsonObject)), Version, TEXT("tools/call"), Session.IsValid() ? &Session->ID : nullptr);
		return true;
	}

	FModelContextProtocolRequestState& State = Session.IsValid() ? Session->RequestState : this->RequestState;
	const FModelContextProtocolToolRequestId ToolRequestId = Session.IsValid() ? FModelContextProtocolToolRequestId(RequestId) : FModelContextProtocolToolRequestId(RequestId, FGuid::NewGuid());

	// A live duplicate would orphan the existing callback and leak its POST.
	if (State.ActiveRequests.Contains(ToolRequestId))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("A tools/call with this request id is already in flight for this session"));
		return true;
	}
	if (State.CancelledRequestsPendingCompletion.Contains(ToolRequestId))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("A tools/call with this request id was cancelled and is still completing; retry with a new request id"));
		return true;
	}

	// Before the 2026-07-28 header check, which reads the tool's input schema, and before any request state, so a refusal runs no tool code and leaves nothing behind.
	if (IsExecutionBlockedByModalOrSlowTask())
	{
		UE::ModelContextProtocol::Private::CompleteWithExecutionBlockedToolError(OnComplete, RequestId, Version, ToolName, Session.IsValid() ? &Session->ID : nullptr, UE::ModelContextProtocol::Private::IsInInteractiveEditorSlowTask());
		return true;
	}

	if (Version == UE::ModelContextProtocol::EProtocolVersion::Version2026_07_28 && !UE::ModelContextProtocol::Private::DoParameterHeadersMatch(Request, Tool->GetInputJsonSchema(), ToolArguments))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::HeaderMismatch, TEXT("Missing, malformed, or conflicting tool parameter header"));
		return true;
	}

	UE_LOGF(LogModelContextProtocol, Log, "Running tool: '%ls'", *UE::ModelContextProtocol::EscapeControlCharactersForLog(ToolName));

	TSharedPtr<FJsonValue> ProgressToken;
	const TSharedPtr<FJsonObject>* MetaParams = nullptr;
	if (Params->TryGetObjectField(TEXT("_meta"), MetaParams))
	{
		if (MetaParams && MetaParams->IsValid())
		{
			ProgressToken = (*MetaParams)->TryGetField(TEXT("progressToken"));
		}
	}

	// Sessionless calls use one JSON response because progress is optional and repeated writes need response-owned capacity control.
	const bool bUseStreaming = Session.IsValid() && ProgressToken.IsValid();

	FModelContextProtocolToolContext& Context = State.ActiveRequests.Add(ToolRequestId);
	Context.ProgressToken = ProgressToken;
	Context.OnComplete = OnComplete;
	Context.InvocationSerial = Session.IsValid() ? ++State.NextInvocationSerial : 0;
	Context.LastProgressSeconds = FPlatformTime::Seconds();

	// Carried verbatim, because testing the token instead would misfile a connection that died before dispatch as one that never existed.
	Context.ConnectionLiveness = Request.ConnectionLiveness;

	const uint64 InvocationSerial = Context.InvocationSerial;

	const FString SessionId = Session.IsValid() ? Session->ID : FString();
	const UE::ModelContextProtocol::EProtocolVersion SelectedVersion = Version;
	const FModelContextProtocolToolRequestId InvocationRequestId = Session.IsValid() ? FModelContextProtocolToolRequestId(RequestId, SessionId, InvocationSerial) : ToolRequestId;
	const TSharedRef<UE::ModelContextProtocol::Private::FToolInvocation> Invocation = MakeShared<UE::ModelContextProtocol::Private::FToolInvocation>(Tool);

	TWeakPtr<bool> WeakServerLifetimeToken = ServerLifetimeToken;
	const double ToolCallStartTime = FPlatformTime::Seconds();
	// Hop to the game thread only when needed; see `IModelContextProtocolTool::FResultCallback` for the contract. The synchronous game-thread path avoids a tick of latency.
	auto HandleToolResult = [this, WeakServerLifetimeToken, RequestId, SessionId, ToolRequestId, InvocationSerial, ToolName, ToolCallStartTime, OnComplete, bUseStreaming, Invocation, SelectedVersion](const FModelContextProtocolToolResult& Result)
	{
		checkf(IsInGameThread(), TEXT("MCP tool result handler must run on the game thread; see IModelContextProtocolTool::FResultCallback."));
		// Releasing the tool can destroy its callback storage, so keep the invocation alive through cleanup.
		const TSharedRef<UE::ModelContextProtocol::Private::FToolInvocation> CompletingInvocation = Invocation;
		ON_SCOPE_EXIT { CompletingInvocation->Complete(); };

		if (!WeakServerLifetimeToken.IsValid())
		{
			return;
		}

		FJsonDomBuilder::FObject ResponseObject;
		ResponseObject.Set(TEXT("jsonrpc"), UE::ModelContextProtocol::JsonRpcVersion);
		ResponseObject.Set(TEXT("id"), RequestId);

		const TSharedPtr<FModelContextProtocolSession> Session = ToolRequestId.InvocationId.IsValid() ? nullptr : FindSession(SessionId);
		FModelContextProtocolRequestState* ActiveState = ToolRequestId.InvocationId.IsValid() ? &this->RequestState : (Session.IsValid() ? &Session->RequestState : nullptr);

		// Match the serial, not just the id: the entry may belong to a later invocation that reused it.
		const FModelContextProtocolToolContext* ActiveContext = ActiveState ? ActiveState->ActiveRequests.Find(ToolRequestId) : nullptr;
		if (ActiveContext == nullptr || ActiveContext->InvocationSerial != InvocationSerial)
		{
			// An older unreserved completion must not release a newer invocation's reservation.
			if (ActiveState)
			{
				const uint64* CancelledInvocationSerial = ActiveState->CancelledRequestsPendingCompletion.Find(ToolRequestId);
				if (CancelledInvocationSerial && *CancelledInvocationSerial == InvocationSerial)
				{
					ActiveState->CancelledRequestsPendingCompletion.Remove(ToolRequestId);
				}
			}
			return;
		}

		const TOptional<TWeakPtr<const FHttpConnectionLiveness>>& Liveness = ActiveContext->ConnectionLiveness;
		if (Liveness.IsSet() && !Liveness.GetValue().IsValid())
		{
			ActiveState->ActiveRequests.Remove(ToolRequestId);
			return;
		}

		const double ToolCallDuration = FPlatformTime::Seconds() - ToolCallStartTime;
		const bool bSuccess = UE::ModelContextProtocol::Analytics::IsToolResultSuccess(Result.JsonObject);
		UE::ModelContextProtocol::Analytics::RecordToolCallEvent(SessionId, ToolName, ToolCallDuration, bSuccess);

		// Dispatch-layer tools (e.g. `FCallTool` in tool-search mode) stamp the resolved inner tool
		// name onto the result so per-tool analytics stay visible even when every invocation is
		// routed through a single meta-dispatcher. The outer tool's event above remains queryable
		// for total dispatcher volume.
		if (!Result.ResolvedInnerToolName.IsEmpty())
		{
			UE::ModelContextProtocol::Analytics::RecordToolCallEvent(
				SessionId, Result.ResolvedInnerToolName, ToolCallDuration, bSuccess);
		}

		TSharedPtr<FJsonValue> ResultValue = MakeShared<FJsonValueObject>(Result.JsonObject);
		ActiveState->ActiveRequests.Remove(ToolRequestId);

		if (!bUseStreaming)
		{
			// Single-response tool call: reply with an application/json response.
			// FHttpServerResponse::Create frames it with a Content-Length, so HTTP/1.1 clients can
			// detect end-of-message without a keep-alive stall, and the connection is never parked
			// awaiting a second write. This is the same single-write path used by initialize, ping,
			// tools/list, and the error responses above.
			UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultValue, SelectedVersion, UE::ModelContextProtocol::Private::Methods::ToolsCall, Session.IsValid() ? &SessionId : nullptr);
			return;
		}

		const TSharedPtr<FJsonValue> CompletedResult = UE::ModelContextProtocol::Private::AddProtocolFieldsToResult(ResultValue, SelectedVersion, UE::ModelContextProtocol::Private::Methods::ToolsCall);
		if (!CompletedResult.IsValid())
		{
			OnComplete(UE::ModelContextProtocol::Private::CreateJsonRpcErrorSSEFrame(RequestId, static_cast<int32>(UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InternalError), TEXT("Invalid MCP result object")));
			return;
		}
		ResponseObject.Set(TEXT("result"), CompletedResult);

		// Progress-streaming call: deliver the result as the final SSE write.
		FUtf8String ResponseStr;
		TSharedRef<TJsonWriter<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>> JsonWriter = TJsonWriterFactory<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>::Create(&ResponseStr);
		FJsonSerializer::Serialize(ResponseObject.AsJsonObject(), JsonWriter);

		TUniquePtr<FHttpServerResponse> ServerResponse = FHttpServerResponse::Create(UE::ModelContextProtocol::Private::FormatSSEMessage(ResponseStr), UE::ModelContextProtocol::ContentTypeEventStream);
		// Final SSE write: clearing `HasAdditionalWrites` tells the engine HTTP server to emit the
		// `Transfer-Encoding: chunked` terminator after this body chunk, delineating end-of-message
		// for HTTP/1.1 clients without forcing a socket close.
		EnumAddFlags(ServerResponse->Flags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::SkipHeaderWrite);

		OnComplete(MoveTemp(ServerResponse));
	};

	if (bUseStreaming)
	{
		// Saving the callback for re-use with SSE event streaming.
		Context.EventStreamWrite = OnComplete;

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(FString(TEXT("")), UE::ModelContextProtocol::ContentTypeEventStream);
		Response->Headers.Add(TEXT("Connection"), { TEXT("keep-alive") });
		Response->Headers.Add(TEXT("Cache-Control"), { TEXT("no-cache") });
		Response->Headers.Add(UE::ModelContextProtocol::Private::McpSessionIdHeader, { SessionId });
		EnumAddFlags(Response->Flags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::HasAdditionalWrites);

		OnComplete(MoveTemp(Response));

		if (!WeakServerLifetimeToken.IsValid())
		{
			Invocation->Complete();
			return true;
		}

		const TSharedPtr<FModelContextProtocolSession> ActiveSession = FindSession(SessionId);
		const FModelContextProtocolToolContext* ActiveContext = ActiveSession.IsValid() ? ActiveSession->RequestState.ActiveRequests.Find(ToolRequestId) : nullptr;
		if (!ActiveContext || ActiveContext->InvocationSerial != InvocationSerial || (ActiveContext->ConnectionLiveness.IsSet() && !ActiveContext->ConnectionLiveness.GetValue().IsValid()))
		{
			HandleToolResult(FModelContextProtocolToolResult());
			return true;
		}
	}

	FModelContextProtocolToolContext* StartingContext = State.ActiveRequests.Find(ToolRequestId);
	check(StartingContext && StartingContext->InvocationSerial == InvocationSerial);
	StartingContext->Tool = Tool;

	checkf(!IsExecutionBlockedByModalOrSlowTask(), TEXT("Tool code must not run inside a modal or slow-task scope; ProcessToolCallJsonRpcCall refuses tools/call there."));
	Tool->RunAsync(InvocationRequestId, ToolArguments, SelectedVersion, [HandleToolResult = MoveTemp(HandleToolResult)](const FModelContextProtocolToolResult& Result)
	{
		if (IsInGameThread())
		{
			HandleToolResult(Result);
			return;
		}

		AsyncTask(ENamedThreads::GameThread, [HandleToolResult, Result]()
		{
			HandleToolResult(Result);
		});
	});

	return true;
}

bool FModelContextProtocolServer::ProcessListResourcesJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete)
{
	const IModelContextProtocolModule& ModelContextProtocolModule = IModelContextProtocolModule::GetChecked();

	LastResourceDescriptorList.Reset();
	const TArray<TSharedRef<IModelContextProtocolResourceProvider>> ResourceProviders = ModelContextProtocolModule.GetResourceProviders();
	for (int32 ProviderIndex = 0; ProviderIndex < ResourceProviders.Num(); ++ProviderIndex)
	{
		const TSharedRef<IModelContextProtocolResourceProvider>& ResourceProvider = ResourceProviders[ProviderIndex];
		const TArray<TSharedRef<IModelContextProtocolResourceProvider>>& RegisteredProviders = ModelContextProtocolModule.GetResourceProviders();
		if ((!RegisteredProviders.IsValidIndex(ProviderIndex) || RegisteredProviders[ProviderIndex] != ResourceProvider) && !RegisteredProviders.Contains(ResourceProvider)) { continue; }
		ResourceProvider->ListResources(LastResourceDescriptorList);
	}
	ON_SCOPE_EXIT { LastResourceDescriptorList.ReleaseJsonArray(); };

	UE_LOGF(LogModelContextProtocol, Log, "Listing resources (%d)", LastResourceDescriptorList.Num());

	TSharedRef<FJsonValueArray> AllResourcesJsonValue = LastResourceDescriptorList.GetJsonArray();
	TArray<TSharedPtr<FJsonValue>> AllResources;
	for (const TSharedPtr<FJsonValue>& Resource : AllResourcesJsonValue->AsArray())
	{
		if (!Resource.IsValid() || Resource->Type != EJson::Object || !Resource->AsObject().IsValid() || !UE::ModelContextProtocol::Private::IsJsonObjectSerializable(Resource->AsObject()) || (!UE::ModelContextProtocol::Private::IsResourceDescriptorValid(*Resource->AsObject(), Version) || (Version != UE::ModelContextProtocol::EProtocolVersion::Version2024_11_05 && !UE::ModelContextProtocol::Private::IsObjectMetadataValid(*Resource->AsObject(), Version))))
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Omitting an invalid MCP resource descriptor");
			continue;
		}
		AllResources.Add(Resource);
	}
	UE::ModelContextProtocol::Private::FPaginationResult PaginationResult;
	FString PaginationError;
	if (!UE::ModelContextProtocol::Private::ApplyPagination(AllResources, Params, PaginationResult, PaginationError))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, PaginationError);
		return true;
	}


	FJsonDomBuilder::FObject ResultObject;
	ResultObject.Set(TEXT("resources"), MakeShared<FJsonValueArray>(MoveTemp(PaginationResult.Items)));
	if (PaginationResult.NextCursor.IsSet())
	{
		ResultObject.Set(TEXT("nextCursor"), PaginationResult.NextCursor.GetValue());
	}

	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultObject, Version, UE::ModelContextProtocol::Private::Methods::ResourcesList);

	return true;
}

bool FModelContextProtocolServer::ProcessReadResourceJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, UE::ModelContextProtocol::EProtocolVersion Version, const FHttpResultCallback& OnComplete)
{
	if (!Params.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected params for call to resources/read"));
		return true;
	}

	FString ResourceUri;
	if (!Params->HasTypedField<EJson::String>(TEXT("uri")) || !Params->TryGetStringField(TEXT("uri"), ResourceUri))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected uri param for call to resources/read"));
		return true;
	}
	if (!UE::ModelContextProtocol::Private::IsUriValid(ResourceUri))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected a valid uri param for call to resources/read"));
		return true;
	}

	// Look up which resource provider can serve this resource. Check the cache first (populated by resources/list),
	// then fall back to querying all providers directly, since clients may call resources/read without prior resources/list.
	const IModelContextProtocolModule& ModelContextProtocolModule = IModelContextProtocolModule::GetChecked();
	const TArray<TSharedRef<IModelContextProtocolResourceProvider>> ResourceProviders = ModelContextProtocolModule.GetResourceProviders();
	TSharedPtr<const IModelContextProtocolResourceProvider> ResourceProvider = LastResourceDescriptorList.FindResourceProvider(ResourceUri);
	if (ResourceProvider.IsValid() && !ResourceProviders.ContainsByPredicate([&ResourceProvider](const TSharedRef<IModelContextProtocolResourceProvider>& Candidate) { return &Candidate.Get() == ResourceProvider.Get(); }))
	{
		ResourceProvider.Reset();
	}
	if (!ResourceProvider.IsValid())
	{
		for (int32 ProviderIndex = 0; ProviderIndex < ResourceProviders.Num(); ++ProviderIndex)
		{
			const TSharedRef<IModelContextProtocolResourceProvider>& Candidate = ResourceProviders[ProviderIndex];
			const TArray<TSharedRef<IModelContextProtocolResourceProvider>>& RegisteredProviders = ModelContextProtocolModule.GetResourceProviders();
			if ((!RegisteredProviders.IsValidIndex(ProviderIndex) || RegisteredProviders[ProviderIndex] != Candidate) && !RegisteredProviders.Contains(Candidate)) { continue; }
			const bool bCanReadResource = Candidate->CanReadResource(ResourceUri);
			if (bCanReadResource && ((RegisteredProviders.IsValidIndex(ProviderIndex) && RegisteredProviders[ProviderIndex] == Candidate) || RegisteredProviders.Contains(Candidate)))
			{
				ResourceProvider = Candidate;
				break;
			}
		}
	}
	if (ResourceProvider.IsValid())
	{
		TValueOrError<FModelContextProtocolResource, FString> ResourceOrError = ResourceProvider->ReadResource(ResourceUri);
		if (ResourceOrError.HasError())
		{
			UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InternalError, FString::Printf(TEXT("Error reading resource: %s"), *ResourceOrError.GetError()), EHttpServerResponseCodes::ServerError);
			return true;
		}
		FJsonDomBuilder::FObject ResultObject;
		ResultObject.Set(TEXT("contents"), FJsonDomBuilder::FArray().Add(ResourceOrError.GetValue().GetJsonObject()));
		UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultObject, Version, UE::ModelContextProtocol::Private::Methods::ResourcesRead);
		return true;
	}

	if (Version == UE::ModelContextProtocol::EProtocolVersion::Version2026_07_28)
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Resource not found"));
		return true;
	}
	UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::ResourceNotFound, FString::Printf(TEXT("Resource not found: %s"), *ResourceUri));
	return true;
}

void FModelContextProtocolServer::SweepDisconnectedRequests()
{
	check(IsInGameThread());

	struct FDisconnectedRequest
	{
		TSharedPtr<FModelContextProtocolSession> Session;
		FModelContextProtocolToolRequestId RequestId;
		uint64 InvocationSerial;
	};

	// Gathered before cancelling, because `CancelAsync` runs tool code that can re-enter the server and mutate `Sessions` or any `ActiveRequests`.
	TArray<FDisconnectedRequest> Disconnected;
	const auto GatherDisconnected = [&Disconnected](const FModelContextProtocolRequestState& State, const TSharedPtr<FModelContextProtocolSession>& Session)
	{
		for (const TPair<FModelContextProtocolToolRequestId, FModelContextProtocolToolContext>& ToolRequest : State.ActiveRequests)
		{
			const TOptional<TWeakPtr<const FHttpConnectionLiveness>>& Liveness = ToolRequest.Value.ConnectionLiveness;
			if (Liveness.IsSet() && !Liveness.GetValue().IsValid())
			{
				Disconnected.Add({Session, ToolRequest.Key, ToolRequest.Value.InvocationSerial});
			}
		}
	};
	GatherDisconnected(RequestState, nullptr);
	for (const TSharedPtr<FModelContextProtocolSession>& Session : Sessions)
	{
		if (Session.IsValid())
		{
			GatherDisconnected(Session->RequestState, Session);
		}
	}

	const TWeakPtr<bool> WeakServerLifetimeToken = ServerLifetimeToken;
	TArray<FDeferredToolCancellation>* CancellationQueue = IsExecutionBlockedByModalOrSlowTask() ? &DeferredToolCancellations : nullptr;
	for (const FDisconnectedRequest& Entry : Disconnected)
	{
		FModelContextProtocolRequestState& State = Entry.Session.IsValid() ? Entry.Session->RequestState : RequestState;
		const FString SessionId = Entry.Session.IsValid() ? Entry.Session->ID : FString();
		const FModelContextProtocolToolContext* Context = State.ActiveRequests.Find(Entry.RequestId);
		if (Context == nullptr || Context->InvocationSerial != Entry.InvocationSerial)
		{
			// A previous cancellation can complete this invocation and admit a replacement with the same request id.
			continue;
		}

		// The tool name helps diagnose cancellation when clients reuse request identifiers.
		const FString ToolName = Context->Tool.IsValid() ? Context->Tool->GetName() : TEXT("<unknown>");
		FString RequestIdText;
		if (!Entry.RequestId.GetRequestId().IsValid() || !Entry.RequestId.GetRequestId()->TryGetString(RequestIdText))
		{
			RequestIdText = TEXT("<none>");
		}

		UE_LOGF(LogModelContextProtocol, Log, "Client disconnected, cancelling tool '%ls' (request '%ls', session '%ls').", *UE::ModelContextProtocol::EscapeControlCharactersForLog(ToolName), *UE::ModelContextProtocol::EscapeControlCharactersForLog(RequestIdText), *UE::ModelContextProtocol::EscapeControlCharactersForLog(SessionId));

		// A disconnected peer cannot receive a JSON-RPC cancellation error.
		CancelActiveRequest(State, Entry.RequestId, SessionId, /*bWriteCancelledResponse*/false, CancellationQueue);
		if (!WeakServerLifetimeToken.IsValid())
		{
			return;
		}
	}
}

void FModelContextProtocolServer::Tick(float DeltaTime)
{
	check(IsInGameThread());

	if (bToolsListChangedBroadcastScheduled)
	{
		bToolsListChangedBroadcastScheduled = false;

		// Delivery is gated on at least one in-flight `tools/call` per session: this server returns
		// `BadMethod` on GET (see `ProcessGetRequest`), so there is no persistent server-push channel.
		// Quiet sessions miss this notification until they initiate the next request and open a new SSE stream.
		for (const TSharedPtr<FModelContextProtocolSession>& Session : Sessions)
		{
			if (!Session.IsValid() || Session->Status != EModelContextProtocolSessionStatus::Initialized)
			{
				continue;
			}

			for (auto& [RequestId, Context] : Session->RequestState.ActiveRequests)
			{
				if (Context.EventStreamWrite.IsSet())
				{
					Context.EventStreamWrite(UE::ModelContextProtocol::Private::CreateJsonRpcNotificationResponse(TEXT("notifications/tools/list_changed")));
					// One write per session: every active SSE stream within a session belongs to the same MCP client.
					break;
				}
			}
		}

		UE_LOGF(LogModelContextProtocol, Log, "Broadcast notifications/tools/list_changed to active sessions");
	}

	const TWeakPtr<bool> WeakServerLifetimeToken = ServerLifetimeToken;
	// CancelAsync is tool code, which must not run inside a modal loop because tools may assume an ordinary engine tick, so the queue waits for the next ordinary Tick outside a modal or slow task, or Stop.
	if (!IsExecutionBlockedByModalOrSlowTask())
	{
		DrainDeferredToolCancellations(MoveTemp(DeferredToolCancellations));
		// A tool's CancelAsync can re-enter and destroy this server.
		if (!WeakServerLifetimeToken.IsValid())
		{
			return;
		}
	}

	SweepDisconnectedRequests();
	if (!WeakServerLifetimeToken.IsValid())
	{
		return;
	}

	if (UE::ModelContextProtocol::ProgressIntervalSeconds > 0.0f)
	{
		const double NowSeconds = FPlatformTime::Seconds();

		for (TSharedPtr<FModelContextProtocolSession>& Session : Sessions)
		{
			if (Session.IsValid())
			{
				for (TPair<FModelContextProtocolToolRequestId, FModelContextProtocolToolContext>& ToolRequest : Session->RequestState.ActiveRequests)
				{
					FModelContextProtocolToolContext& Context = ToolRequest.Value;

					if (Context.ProgressToken.IsValid() && Context.EventStreamWrite.IsSet())
					{
						if ((NowSeconds - Context.LastProgressSeconds) >= UE::ModelContextProtocol::ProgressIntervalSeconds)
						{
							// Not sending a total progress value, so this is simply a heartbeat as the total duration is unknown
							++Context.LastProgressValue;

							UE::ModelContextProtocol::Private::SendProgressUpdate(Context.EventStreamWrite, Context.ProgressToken.ToSharedRef(), Context.LastProgressValue);

							Context.LastProgressSeconds = NowSeconds;
						}
					}
				}
			}
		}
	}
}

bool FModelContextProtocolServer::ProcessGetRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	FString AllowedOrigin;
	if (!UE::ModelContextProtocol::Private::ValidateOriginHeader(Request, OnComplete, AllowedOrigin))
	{
		return true;
	}

	const FHttpResultCallback CorsOnComplete = UE::ModelContextProtocol::Private::MakeCorsResultCallback(OnComplete, AllowedOrigin);
	if (!UE::ModelContextProtocol::UE59::AuthorizeRequest(ActivePort, Request, CorsOnComplete)) // UE59 (MCP-14)
	{
		return true;
	}
	if (!ValidateRequestHeaders(Request, CorsOnComplete))
	{
		return true;
	}
	TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
	Response->Code = EHttpServerResponseCodes::BadMethod;
	Response->Headers.Add(UE::ModelContextProtocol::Private::AllowHeader, {UE::ModelContextProtocol::Private::ServedMethods});
	CorsOnComplete(MoveTemp(Response));
	return true;
}

bool FModelContextProtocolServer::ProcessOptionsRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	FString AllowedOrigin;
	if (!UE::ModelContextProtocol::Private::ValidateOriginHeader(Request, OnComplete, AllowedOrigin))
	{
		return true;
	}

	const FHttpResultCallback CorsOnComplete = UE::ModelContextProtocol::Private::MakeCorsResultCallback(OnComplete, AllowedOrigin);
	if (!ValidateRequestHeaders(Request, CorsOnComplete))
	{
		return true;
	}
	const TArray<FString>* RequestedMethods = Request.Headers.Find(UE::ModelContextProtocol::Private::AccessControlRequestMethodHeader);
	if (AllowedOrigin.IsEmpty() || !RequestedMethods || RequestedMethods->IsEmpty())
	{
		CorsOnComplete(UE::ModelContextProtocol::Private::CreateOptionsProbeResponse());
		return true;
	}

	CorsOnComplete(UE::ModelContextProtocol::Private::CreatePreflightResponse(Request));
	return true;
}

bool FModelContextProtocolServer::ProcessDeleteRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	FString AllowedOrigin;
	if (!UE::ModelContextProtocol::Private::ValidateOriginHeader(Request, OnComplete, AllowedOrigin))
	{
		return true;
	}

	const FHttpResultCallback CorsOnComplete = UE::ModelContextProtocol::Private::MakeCorsResultCallback(OnComplete, AllowedOrigin);
	if (!UE::ModelContextProtocol::UE59::AuthorizeRequest(ActivePort, Request, CorsOnComplete)) // UE59 (MCP-14)
	{
		return true;
	}
	if (!ValidateRequestHeaders(Request, CorsOnComplete))
	{
		return true;
	}

	FString SessionId;
	if (UE::ModelContextProtocol::Private::GetSessionIdFromRequestHeaders(Request, SessionId))
	{
		// Snapshot whether the session reached Initialized before removal so we emit SessionEnd only
		// for sessions that actually had a paired SessionStart. Prevents phantom events for
		// client-supplied garbage session ids or sessions that dropped mid-initialize.
		const TSharedPtr<FModelContextProtocolSession> Session = FindSession(SessionId);
		const bool bWasInitialized = Session.IsValid() && Session->Status == EModelContextProtocolSessionStatus::Initialized;

		// Unregister before cancelling, as `Stop` does: a request re-entrantly registered on a still-findable session would be dropped uncancelled by the removal.
		const int32 RemovedCount = Sessions.RemoveAll([&SessionId](const TSharedPtr<FModelContextProtocolSession>& InSession)
			{
				return InSession.IsValid() && (InSession->ID == SessionId);
			});

		if (Session.IsValid())
		{
			CancelActiveRequests(*Session, IsExecutionBlockedByModalOrSlowTask() ? &DeferredToolCancellations : nullptr);
		}

		if (RemovedCount > 0)
		{
			if (bWasInitialized)
			{
				UE::ModelContextProtocol::Analytics::RecordSessionEndEvent(SessionId);
			}
			UE::ModelContextProtocol::Private::CompleteWithResponseCode(CorsOnComplete, EHttpServerResponseCodes::Accepted);
		}
		else
		{
			UE::ModelContextProtocol::Private::CompleteWithResponseCode(CorsOnComplete, EHttpServerResponseCodes::BadRequest);
		}
	}
	else
	{
		UE::ModelContextProtocol::Private::CompleteWithResponseCode(CorsOnComplete, EHttpServerResponseCodes::BadRequest);
	}

	return true;
}
