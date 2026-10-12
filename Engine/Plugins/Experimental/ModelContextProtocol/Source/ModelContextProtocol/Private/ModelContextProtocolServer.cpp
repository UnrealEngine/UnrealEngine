// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolServer.h"
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolResourceProvider.h"
#include "IModelContextProtocolTool.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolAnalytics.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolUtils.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Misc/Base64.h"
#include "Misc/ScopeExit.h"
#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "JsonDomBuilder.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/GCObject.h"


namespace UE::ModelContextProtocol::Private
{
	// Tool registration can change while an invocation still owns UObject references.
	class FToolInvocation : public FGCObject
	{
	public:
		explicit FToolInvocation(const TSharedPtr<IModelContextProtocolTool>& InTool) : Tool(InTool) {}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			Tool->AddReferencedObjects(Collector);
		}

		virtual FString GetReferencerName() const override { return TEXT("MCP tool invocation"); }

		void Complete()
		{
			check(IsInGameThread());
			// Retained callback copies can be destroyed on workers, where unregistering during GC is unsafe.
			UnregisterGCObject();
			Tool.Reset();
		}

	private:
		TSharedPtr<IModelContextProtocolTool> Tool;
	};

	static constexpr const TCHAR* McpSessionIdHeader = TEXT("Mcp-Session-Id");
	static constexpr const TCHAR* McpProtocolVersionHeader = TEXT("Mcp-Protocol-Version");

	static constexpr const TCHAR* OriginHeader = TEXT("Origin");
	static constexpr const TCHAR* VaryHeader = TEXT("Vary");
	static constexpr const TCHAR* AccessControlAllowOriginHeader = TEXT("Access-Control-Allow-Origin");
	static constexpr const TCHAR* AccessControlAllowMethodsHeader = TEXT("Access-Control-Allow-Methods");
	static constexpr const TCHAR* AccessControlAllowHeadersHeader = TEXT("Access-Control-Allow-Headers");
	static constexpr const TCHAR* AccessControlExposeHeadersHeader = TEXT("Access-Control-Expose-Headers");
	static constexpr const TCHAR* AccessControlMaxAgeHeader = TEXT("Access-Control-Max-Age");
	static constexpr const TCHAR* AccessControlRequestMethodHeader = TEXT("Access-Control-Request-Method");
	static constexpr const TCHAR* AllowHeader = TEXT("Allow");

	/** GET appears here although ProcessGetRequest always answers BadMethod: the browser has to be permitted to send the GET for the client to receive that 405 rather than an opaque CORS failure it cannot act on. */
	static constexpr const TCHAR* CorsPermittedMethods = TEXT("POST, GET, DELETE, OPTIONS");

	/** GET is absent because every GET answers BadMethod, and RFC 9110 defines Allow as the methods the resource actually serves. */
	static constexpr const TCHAR* ServedMethods = TEXT("POST, DELETE, OPTIONS");

	/** Kept short because a browser caches the whole allow-decision for this long, so a longer window strands a user who has just corrected an AdditionalAllowedOrigins entry. */
	static constexpr const TCHAR* PreflightMaxAgeSeconds = TEXT("60");

	// Slow or absent tool completion can otherwise leave a session with an unbounded number of cancelled request IDs.
	static constexpr int32 MaxCancelledRequestsPendingCompletionPerSession = 1024;
	/** JSON-RPC method names dispatched by the server. Single source of truth referenced by ProcessJsonRpcCall and GetPostInitMethods. */
	namespace Methods
	{
		static constexpr const TCHAR* Ping = TEXT("ping");
		static constexpr const TCHAR* Initialize = TEXT("initialize");
		static constexpr const TCHAR* NotificationsInitialized = TEXT("notifications/initialized");
		static constexpr const TCHAR* NotificationsCancelled = TEXT("notifications/cancelled");
		static constexpr const TCHAR* ToolsList = TEXT("tools/list");
		static constexpr const TCHAR* ToolsCall = TEXT("tools/call");
		static constexpr const TCHAR* ResourcesList = TEXT("resources/list");
		static constexpr const TCHAR* ResourcesRead = TEXT("resources/read");
	}

	/** Methods that require a resolved session. Anything outside this list (and ping/initialize) is MethodNotFound. */
	const TArray<FString>& GetPostInitMethods()
	{
		static const TArray<FString> MethodNames = {
			Methods::NotificationsInitialized,
			Methods::NotificationsCancelled,
			Methods::ToolsList,
			Methods::ToolsCall,
			Methods::ResourcesList,
			Methods::ResourcesRead,
		};
		return MethodNames;
	}

	/**
	 * Post-initialize methods served while a modal dialog is open. The rest run tool or resource-provider code, so they are refused with a retryable error.
	 * ping and initialize are routed before this check and always served, so a client with a stale session can reinitialize during a modal.
	 */
	bool IsServedDuringModalLoop(const FString& Method)
	{
		return Method == Methods::NotificationsInitialized
			|| Method == Methods::NotificationsCancelled;
	}

	bool GetProtocolVersionFromRequestHeaders(const FHttpServerRequest& Request, FString& OutProtocolVersion)
	{
		if (const TArray<FString>* Headers = Request.Headers.Find(McpProtocolVersionHeader))
		{
			if (!Headers->IsEmpty())
			{
				OutProtocolVersion = (*Headers)[0];
				return true;
			}
		}
		return false;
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

	/** Every response from this endpoint differs by request Origin, and an absent Access-Control-Allow-Origin is itself one of those variants, so the negative answers carry this too. */
	void AddVaryOriginHeader(FHttpServerResponse& Response)
	{
		Response.Headers.Add(VaryHeader, {OriginHeader});
	}

	/** Echoing the one accepted Origin rather than "*" grants exactly what ValidateOriginHeader already allowed and nothing wider. */
	void AddCorsHeaders(FHttpServerResponse& Response, const FString& AllowedOrigin)
	{
		AddVaryOriginHeader(Response);
		Response.Headers.Add(AccessControlAllowOriginHeader, {AllowedOrigin});

		// Mcp-Session-Id is not a CORS-safelisted response header, so without this a browser client cannot read the session it was just issued.
		Response.Headers.Add(AccessControlExposeHeadersHeader, {McpSessionIdHeader});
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
		if (!OriginHeaders || OriginHeaders->IsEmpty())
		{
			// No Origin header: non-browser client, allow
			return true;
		}

		const FString& Origin = (*OriginHeaders)[0];
		if (!IsOriginAllowed(Origin))
		{
			// Counts the configured entries rather than listing them, because any page can drive this path at request rate and the list would size the output.
			UE_LOGF(LogModelContextProtocol, Warning, "Rejected request with disallowed Origin: %ls. Allowed are localhost, 127.0.0.1, [::1] and %d configured entries.", *Origin, GetAdditionalAllowedOrigins().Num());
			CompleteWithResponseCode(MakeCorsResultCallback(OnComplete, FString()), EHttpServerResponseCodes::Forbidden);
			return false;
		}

		UE_LOGF(LogModelContextProtocol, Verbose, "Accepted request with Origin: %ls", *Origin);

		OutAllowedOrigin = Origin;
		return true;
	}

	/** Access-Control-Allow-Headers must name every request header the transport sends, or the browser blocks the real request before it is ever issued. The origin grant itself comes from MakeCorsResultCallback, like every other response. */
	TUniquePtr<FHttpServerResponse> CreatePreflightResponse()
	{
		TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
		Response->Code = EHttpServerResponseCodes::Ok;

		Response->Headers.Add(AccessControlAllowMethodsHeader, {CorsPermittedMethods});
		Response->Headers.Add(AccessControlAllowHeadersHeader, {FString::Printf(TEXT("Content-Type, Accept, %s, %s"), McpSessionIdHeader, McpProtocolVersionHeader)});
		Response->Headers.Add(AccessControlMaxAgeHeader, {PreflightMaxAgeSeconds});

		return Response;
	}

	/** Answers a plain OPTIONS carrying no Origin, which is a capability probe rather than a preflight, so RFC 9110 asks for the method list instead of the CORS block. */
	TUniquePtr<FHttpServerResponse> CreateOptionsProbeResponse()
	{
		TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
		Response->Code = EHttpServerResponseCodes::Ok;

		Response->Headers.Add(AllowHeader, {ServedMethods});

		return Response;
	}

	enum class EJsonRpcErrorCode : int32
	{
		/**
		 * Invalid JSON was received by the server.
		 * An error occurred on the server while parsing the JSON text.
		 */
		ParseError = -32700,

		/** The JSON sent is not a valid Request object. */
		InvalidRequest = -32600,

		/** The method does not exist / is not available. */
		MethodNotFound = -32601,

		/** Invalid method parameter(s). */
		InvalidParams = -32602,

		/** Internal JSON-RPC error. */
		InternalError = -32603,

		/** Resource not found (MCP-specific). */
		ResourceNotFound = -32002
	};

	TSharedPtr<FJsonObject> GetJsonObjectFromRequestBody(const TArray<uint8>& InRequestBody)
	{
		const FUtf8StringView IncomingRequestBody(reinterpret_cast<const UTF8CHAR*>(InRequestBody.GetData()), InRequestBody.Num());
		TSharedPtr<FJsonObject> BodyObject = MakeShared<FJsonObject>();
		TSharedRef<TJsonReader<UTF8CHAR>> JsonReader = TJsonReaderFactory<UTF8CHAR>::CreateFromView(IncomingRequestBody);

		if (FJsonSerializer::Deserialize(JsonReader, BodyObject) && BodyObject.IsValid())
		{
			return BodyObject;
		}

		return nullptr;
	}

	TUniquePtr<FHttpServerResponse> CreateJsonRpcErrorResponse(const TSharedPtr<FJsonValue>& RequestId, int32 ErrorCode, const FString& ErrorMessage, EHttpServerResponseCodes ResponseCode = EHttpServerResponseCodes::BadRequest, const TSharedPtr<FJsonObject>& ErrorData = nullptr)
	{
		FJsonDomBuilder::FObject ErrorObject;
		ErrorObject.Set(TEXT("code"), ErrorCode);
		ErrorObject.Set(TEXT("message"), ErrorMessage);
		if (ErrorData.IsValid())
		{
			ErrorObject.Set(TEXT("data"), ErrorData);
		}

		FJsonDomBuilder::FObject ResponseObject;
		ResponseObject.Set(TEXT("jsonrpc"), UE::ModelContextProtocol::JsonRpcVersion);
		ResponseObject.Set(TEXT("id"), RequestId.IsValid() ? RequestId : MakeShared<FJsonValueNull>());
		ResponseObject.Set(TEXT("error"), ErrorObject);

		FUtf8String ResponseStr;
		TSharedRef<TJsonWriter<UTF8CHAR>> JsonWriter = TJsonWriterFactory<UTF8CHAR>::Create(&ResponseStr);
		FJsonSerializer::Serialize(ResponseObject.AsJsonObject(), JsonWriter);

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(MoveTemp(ResponseStr), TEXT("application/json"));
		Response->Code = ResponseCode;
		return Response;
	}


	TUniquePtr<FHttpServerResponse> CreateJsonRpcResultResponse(const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonValue>& Result, const FString* SessionId = nullptr)
	{
		if (!ensureMsgf(RequestId.IsValid(), TEXT("JSON-RPC responses *MUST* have a valid request id. Requests without an id must be treated as notifications and should not be replied to.")))
		{
			return CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(EJsonRpcErrorCode::InternalError), TEXT("Replying to request with unknown RequestId"));
		}

		FJsonDomBuilder::FObject ResponseObject;
		ResponseObject.Set(TEXT("jsonrpc"), JsonRpcVersion);
		ResponseObject.Set(TEXT("id"), RequestId);
		ResponseObject.Set(TEXT("result"), Result);

		FUtf8String ResponseStr;
		TSharedRef<TJsonWriter<UTF8CHAR>> JsonWriter = TJsonWriterFactory<UTF8CHAR>::Create(&ResponseStr);
		FJsonSerializer::Serialize(ResponseObject.AsJsonObject(), JsonWriter);

		TUniquePtr<FHttpServerResponse> ServerResponse = FHttpServerResponse::Create(MoveTemp(ResponseStr), TEXT("application/json"));
		if (SessionId)
		{
			ServerResponse->Headers.Add(McpSessionIdHeader, {*SessionId});
		}
		return ServerResponse;
	}

	void CompleteWithError(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode ErrorCode, const FString& ErrorMessage, EHttpServerResponseCodes ResponseCode = EHttpServerResponseCodes::BadRequest)
	{
		UE_LOGF(LogModelContextProtocol, Error, "%ls", *ErrorMessage);
		OnComplete(CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(ErrorCode), ErrorMessage, ResponseCode));
	}

	// A rejection the client alone provokes and can retry: the JSON-RPC error carries the reason, so logging it at Error would let a client replaying request ids flood the log.
	void CompleteWithClientRejection(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode ErrorCode, const FString& ErrorMessage)
	{
		UE_LOGF(LogModelContextProtocol, Verbose, "%ls", *ErrorMessage);
		OnComplete(CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(ErrorCode), ErrorMessage, EHttpServerResponseCodes::BadRequest));
	}

	/** Refuses a method not served during a modal dialog, with a retryable error that clients detect by data.reason. */
	void CompleteWithModalDialogRejection(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId)
	{
		const FString ErrorMessage = TEXT("An editor modal dialog is open; retry when it closes.");
		UE_LOGF(LogModelContextProtocol, Verbose, "%ls", *ErrorMessage);

		const TSharedRef<FJsonObject> ErrorData = MakeShared<FJsonObject>();
		ErrorData->SetStringField(TEXT("reason"), TEXT("modalDialogOpen"));
		OnComplete(CreateJsonRpcErrorResponse(RequestId, static_cast<int32>(EJsonRpcErrorCode::InternalError), ErrorMessage, EHttpServerResponseCodes::BadRequest, ErrorData));
	}

	void CompleteWithResult(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonValue>& Result, const FString* SessionId = nullptr)
	{
		OnComplete(CreateJsonRpcResultResponse(RequestId, Result, SessionId));
	}

	void CompleteWithResult(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, const FJsonDomBuilder::FObject& Result, const FString* SessionId = nullptr)
	{
		OnComplete(CreateJsonRpcResultResponse(RequestId, Result.AsJsonValue(), SessionId));
	}

	template <typename ResultType>
	void CompleteWithResult(const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonValue>& RequestId, const ResultType& Result, const FString* SessionId = nullptr)
	{
		TSharedPtr<FJsonObject> JsonResult = FJsonObjectConverter::UStructToJsonObject<ResultType>(Result);
		if (!ensure(JsonResult.IsValid()))
		{
			CompleteWithError(
				OnComplete, RequestId, EJsonRpcErrorCode::InternalError, FString::Printf(TEXT("Error forming response")));
			return;
		}

		TSharedPtr<FJsonValue> JsonResultValue = MakeShared<FJsonValueObject>(JsonResult);
		CompleteWithResult(OnComplete, RequestId, JsonResultValue, SessionId);
	}

	void CompleteWithResponseCode(const FHttpResultCallback& OnComplete, EHttpServerResponseCodes ResponseCode)
	{
		TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
		Response->Code = ResponseCode;
		OnComplete(MoveTemp(Response));
	}

	template <typename ParamsType>
	bool ParseParamsOrError(const TCHAR* MethodName, const TSharedPtr<FJsonValue>& RequestId, const FHttpResultCallback& OnComplete, const TSharedPtr<FJsonObject>& JsonParams, ParamsType& OutParams)
	{
		// Parse params
		if (!JsonParams.IsValid())
		{
			CompleteWithError(
				OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, FString::Printf(TEXT("Expected params for call to \"%s\""), MethodName));
			return false;
		}
		FText OutFailReason;
		if (!FJsonObjectConverter::JsonObjectToUStruct<ParamsType>(JsonParams.ToSharedRef(), &OutParams, /*CheckFlags*/CPF_None, /*SkipFlags*/CPF_None, /*bStrictMode*/false, &OutFailReason))
		{
			CompleteWithError(
				OnComplete, RequestId, EJsonRpcErrorCode::InvalidParams, FString::Printf(TEXT("Invalid %s params: %s"), MethodName, *OutFailReason.ToString()));
			return false;
		}

		return true;
	}

	bool GetSessionIdFromRequestHeaders(const FHttpServerRequest& Request, FString& OutSessionId)
	{
		if (const TArray<FString>* McpSessionIdHeaders = Request.Headers.Find(McpSessionIdHeader))
		{
			if (!McpSessionIdHeaders->IsEmpty())
			{
				OutSessionId = (*McpSessionIdHeaders)[0];
				return true;
			}
		}
		return false;
	}

	FUtf8String FormatSSEMessage(const FUtf8String& Message)
	{
		return UTF8TEXT("event: message\r\ndata: ") + Message + UTF8TEXT("\r\n\r\n");
	}

	TUniquePtr<FHttpServerResponse> CreateJsonRpcNoContentResponse()
	{
		// notifications/cancelled must complete the awaiting POST even though the spec forbids a response for the cancelled id.
		TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
		Response->Code = EHttpServerResponseCodes::Ok;
		return Response;
	}

	TUniquePtr<FHttpServerResponse> CreateEmptySSETerminator()
	{
		// The streaming counterpart: a final bodyless chunk closes the stream without a JSON-RPC message.
		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(FUtf8String(), UE::ModelContextProtocol::ContentTypeEventStream);
		EnumAddFlags(Response->Flags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::SkipHeaderWrite);
		return Response;
	}

	TUniquePtr<FHttpServerResponse> CreateJsonRpcErrorSSEFrame(const TSharedPtr<FJsonValue>& RequestId, int32 ErrorCode, const FString& ErrorMessage)
	{
		FJsonDomBuilder::FObject ErrorObject;
		ErrorObject.Set(TEXT("code"), ErrorCode);
		ErrorObject.Set(TEXT("message"), ErrorMessage);

		FJsonDomBuilder::FObject ResponseObject;
		ResponseObject.Set(TEXT("jsonrpc"), UE::ModelContextProtocol::JsonRpcVersion);
		ResponseObject.Set(TEXT("id"), RequestId.IsValid() ? RequestId : MakeShared<FJsonValueNull>());
		ResponseObject.Set(TEXT("error"), ErrorObject);

		FUtf8String ResponseStr;
		TSharedRef<TJsonWriter<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>> JsonWriter = TJsonWriterFactory<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>::Create(&ResponseStr);
		FJsonSerializer::Serialize(ResponseObject.AsJsonObject(), JsonWriter);

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(FormatSSEMessage(ResponseStr), UE::ModelContextProtocol::ContentTypeEventStream);
		// SkipHeaderWrite without HasAdditionalWrites makes the engine emit the chunked terminator after this frame, delineating end-of-message.
		EnumAddFlags(Response->Flags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::SkipHeaderWrite);
		return Response;
	}

	TUniquePtr<FHttpServerResponse> CreateJsonRpcProgressResponse(const TSharedRef<FJsonValue>& ProgressToken, int32 Progress)
	{
		FJsonDomBuilder::FObject ParamsObject;
		ParamsObject.Set(TEXT("progressToken"), ProgressToken);
		ParamsObject.Set(TEXT("progress"), Progress);

		FJsonDomBuilder::FObject ResponseObject;
		ResponseObject.Set(TEXT("jsonrpc"), UE::ModelContextProtocol::JsonRpcVersion);
		ResponseObject.Set(TEXT("method"), TEXT("notifications/progress"));
		ResponseObject.Set(TEXT("params"), ParamsObject);

		FUtf8String ResponseStr;
		TSharedRef<TJsonWriter<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>> JsonWriter = TJsonWriterFactory<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>::Create(&ResponseStr);
		FJsonSerializer::Serialize(ResponseObject.AsJsonObject(), JsonWriter);

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(UE::ModelContextProtocol::Private::FormatSSEMessage(ResponseStr), UE::ModelContextProtocol::ContentTypeEventStream);
		Response->Code = EHttpServerResponseCodes::Ok;
		EnumAddFlags(Response->Flags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::HasAdditionalWrites | EHttpServerResponseFlags::SkipHeaderWrite);

		return Response;
	}

	void SendProgressUpdate(const FHttpResultCallback& ResponseCallback, const TSharedRef<FJsonValue>& ProgressToken, int32 Progress)
	{
		ResponseCallback(CreateJsonRpcProgressResponse(ProgressToken, Progress));
	}

	TUniquePtr<FHttpServerResponse> CreateJsonRpcNotificationResponse(const FString& Method)
	{
		FJsonDomBuilder::FObject NotificationObject;
		NotificationObject.Set(TEXT("jsonrpc"), UE::ModelContextProtocol::JsonRpcVersion);
		NotificationObject.Set(TEXT("method"), Method);
		NotificationObject.Set(TEXT("params"), FJsonDomBuilder::FObject());

		FUtf8String ResponseStr;
		TSharedRef<TJsonWriter<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>> JsonWriter = TJsonWriterFactory<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>::Create(&ResponseStr);
		FJsonSerializer::Serialize(NotificationObject.AsJsonObject(), JsonWriter);

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(UE::ModelContextProtocol::Private::FormatSSEMessage(ResponseStr), UE::ModelContextProtocol::ContentTypeEventStream);
		Response->Code = EHttpServerResponseCodes::Ok;
		EnumAddFlags(Response->Flags, EHttpServerResponseFlags::MultipleWriteStream | EHttpServerResponseFlags::HasAdditionalWrites | EHttpServerResponseFlags::SkipHeaderWrite);

		return Response;
	}

	struct FPaginationResult
	{
		TArray<TSharedPtr<FJsonValue>> Items;
		TOptional<FString> NextCursor;
	};

	bool ApplyPagination(const TArray<TSharedPtr<FJsonValue>>& AllItems, const TSharedPtr<FJsonObject>& Params, FPaginationResult& OutResult, FString& OutError)
	{
		const int32 PageSize = UE::ModelContextProtocol::PaginationPageSize;

		if (PageSize <= 0)
		{
			OutResult.Items = AllItems;
			return true;
		}

		int32 Offset = 0;

		if (Params.IsValid())
		{
			FString Cursor;
			if (Params->TryGetStringField(TEXT("cursor"), Cursor) && !Cursor.IsEmpty())
			{
				FString DecodedCursor;
				auto IsAllDigits = [](const FString& String)
				{
					for (TCHAR Character : String)
					{
						if (!FChar::IsDigit(Character))
						{
							return false;
						}
					}
					return true;
				};
				if (!FBase64::Decode(Cursor, DecodedCursor) || DecodedCursor.IsEmpty() || !IsAllDigits(DecodedCursor))
				{
					OutError = TEXT("Invalid pagination cursor");
					return false;
				}

				const int64 DecodedOffset = FCString::Atoi64(*DecodedCursor);
				if (DecodedOffset < 0 || DecodedOffset > MAX_int32)
				{
					OutError = TEXT("Invalid pagination cursor");
					return false;
				}
				Offset = static_cast<int32>(DecodedOffset);
			}
		}

		if (Offset > AllItems.Num())
		{
			Offset = AllItems.Num();
		}

		const int32 End = static_cast<int32>(FMath::Min(static_cast<int64>(Offset) + PageSize, static_cast<int64>(AllItems.Num())));

		OutResult.Items.Reserve(End - Offset);
		for (int32 Index = Offset; Index < End; ++Index)
		{
			OutResult.Items.Add(AllItems[Index]);
		}

		if (End < AllItems.Num())
		{
			OutResult.NextCursor = FBase64::Encode(FString::FromInt(End));
		}

		return true;
	}
}

bool FModelContextProtocolServer::bIsTickingDuringModalLoop = false;

FModelContextProtocolServer::~FModelContextProtocolServer()
{
	// Resetting ServerLifetimeToken makes late async completions bail; Stop()'s cancellation writes are safe because the HTTP module owns those callbacks.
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

void FModelContextProtocolServer::CancelActiveRequests(
	FModelContextProtocolSession& Session,
	TArray<FDeferredToolCancellation>* OutDeferredToolCancellations)
{
	if (Session.ActiveRequests.IsEmpty())
	{
		return;
	}

	UE_LOGF(LogModelContextProtocol, Log, "Session '%ls' teardown: cancelling %d active tool requests.",
		*Session.ID, Session.ActiveRequests.Num());

	// Snapshot the keys: each `CancelActiveRequest` removes its own entry, so iterating the live map would invalidate the iterator.
	TArray<FModelContextProtocolToolRequestId> RequestIds;
	Session.ActiveRequests.GenerateKeyArray(RequestIds);
	for (const FModelContextProtocolToolRequestId& RequestId : RequestIds)
	{
		CancelActiveRequest(Session, RequestId, /*bWriteCancelledResponse*/true, OutDeferredToolCancellations);
	}
}

void FModelContextProtocolServer::CancelActiveRequest(
	FModelContextProtocolSession& Session,
	FModelContextProtocolToolRequestId RequestId,
	bool bWriteCancelledResponse,
	TArray<FDeferredToolCancellation>* OutDeferredToolCancellations)
{
	// Remove the entry before `CancelAsync` so a tool completing synchronously from inside it re-enters `HandleToolResult`, finds nothing, and bails; this primitive then owns the single terminating write.
	FModelContextProtocolToolContext Context;
	if (!Session.ActiveRequests.RemoveAndCopyValue(RequestId, Context))
	{
		return;
	}

	if (Context.Tool.IsValid())
	{
		// Keep request ids reserved while cancelled work drains, with a cap for tools that never complete; invocation serials isolate any reissue admitted past the cap.
		if (!bWriteCancelledResponse && Session.CancelledRequestsPendingCompletion.Num() < UE::ModelContextProtocol::Private::MaxCancelledRequestsPendingCompletionPerSession)
		{
			Session.CancelledRequestsPendingCompletion.Add(RequestId, Context.InvocationSerial);
		}
		const FModelContextProtocolToolRequestId ToolRequestId(RequestId.RequestId, Session.ID, Context.InvocationSerial);
		if (OutDeferredToolCancellations)
		{
			// The entry is already gone, so a completion arriving before the drain is discarded as it would be after an ordinary cancel.
			OutDeferredToolCancellations->Add({Context.Tool, ToolRequestId});
		}
		else
		{
			Context.Tool->CancelAsync(ToolRequestId);
		}
	}

	// InternalError (-32603) rather than a -32000..-32099 code: the SDKs assign ConnectionClosed/RequestTimeout in that range, so a client could misread a cancellation as a timeout.
	if (Context.EventStreamWrite.IsSet())
	{
		Context.EventStreamWrite(bWriteCancelledResponse
			? UE::ModelContextProtocol::Private::CreateJsonRpcErrorSSEFrame(
				RequestId.RequestId,
				static_cast<int32>(UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InternalError),
				TEXT("Tool request cancelled by the server."))
			: UE::ModelContextProtocol::Private::CreateEmptySSETerminator());
	}
	else if (Context.OnComplete.IsSet())
	{
		Context.OnComplete(bWriteCancelledResponse
			? UE::ModelContextProtocol::Private::CreateJsonRpcErrorResponse(
				RequestId.RequestId,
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
	const FHttpPath McpServerPath = UrlPath;
	if (!McpServerPath.IsValidPath())
	{
		UE_LOGF(LogModelContextProtocol, Error, "Invalid MCP server URL path '%ls' configured; server will not start. Set a valid path (e.g. '/mcp') in Project Settings -> Plugins -> Model Context Protocol.", *UrlPath);
		return;
	}

	// GetHttpRouter only attempts StartListening while listeners are already enabled, so a router requested before this point comes back valid whatever the port's state and bFailOnBindFailure has nothing to report.
	FHttpServerModule::Get().StartAllListeners();

	// Acquire before tearing anything down. Stop() cancels every in-flight tool call and ends every session, so a running server must not be given up until the requested listener is active. Requesting a different port leaves the current listener alone, and requesting the same one hands back the listener already serving it.
	TSharedPtr<IHttpRouter> AcquiredRouter = FHttpServerModule::Get().GetHttpRouter(Port, /*bFailOnBindFailure=*/true);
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

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("ModelContextProtocolServer"), 0.0f, [this](float DeltaTime)
	{
		Tick(DeltaTime);
		return true;
	});
}

void FModelContextProtocolServer::Stop()
{
	// Detach all server state before cancellation, because tool callbacks can re-enter Stop or destroy the server.
	TArray<TSharedPtr<FModelContextProtocolSession>> SessionsToEnd = MoveTemp(Sessions);
	TArray<FDeferredToolCancellation> Cancellations = MoveTemp(DeferredToolCancellations);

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

	// Drained even inside the modal loop: no ordinary tick follows a stopped server, so a deferred CancelAsync would never arrive.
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

	TSharedPtr<FJsonObject> RequestBodyObject = UE::ModelContextProtocol::Private::GetJsonObjectFromRequestBody(Request.Body);
	if (!RequestBodyObject.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(CorsOnComplete, /*RequestId*/{}, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::ParseError, TEXT("Invalid JSON body!"));
		return true;
	}

	// jsonrpc
	FString RequestJsonRpcVersion;
	if (!RequestBodyObject->TryGetStringField(TEXT("jsonrpc"), RequestJsonRpcVersion) || RequestJsonRpcVersion != UE::ModelContextProtocol::JsonRpcVersion)
	{
		UE::ModelContextProtocol::Private::CompleteWithError(CorsOnComplete, /*RequestId*/{}, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Unexpected jsonrpc version %s. Must be %s"), *RequestJsonRpcVersion, UE::ModelContextProtocol::JsonRpcVersion));
		return true;
	}

	// id
	TSharedPtr<FJsonValue> RequestId = RequestBodyObject->TryGetField(TEXT("id"));

	// method
	FString Method;
	if (!RequestBodyObject->TryGetStringField(TEXT("method"), Method))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(CorsOnComplete, /*RequestId*/{}, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("Missing required field \"method\""));
		return true;
	}

	// params
	const TSharedPtr<FJsonObject>* ParamsObject = nullptr;
	RequestBodyObject->TryGetObjectField(TEXT("params"), ParamsObject);

	return ProcessJsonRpcCall(Request, RequestId, Method, ParamsObject ? *ParamsObject : nullptr, CorsOnComplete);
}

bool FModelContextProtocolServer::ProcessJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FString& Method, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete)
{
	// ping and initialize are exempt from session validation: ping requires no session and
	// initialize is the request that creates one.
	if (Method == UE::ModelContextProtocol::Private::Methods::Ping)
	{
		return ProcessPingJsonRpcCall(Request, RequestId, OnComplete);
	}
	if (Method == UE::ModelContextProtocol::Private::Methods::Initialize)
	{
		return ProcessInitializeJsonRpcCall(Request, RequestId, Params, OnComplete);
	}

	// Reject unknown methods before session validation so MethodNotFound stays precise:
	// a typo in the method name should not be masked by a session-state error.
	if (!UE::ModelContextProtocol::Private::GetPostInitMethods().Contains(Method))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::MethodNotFound, FString::Printf(TEXT("Call to unknown method \"%s\""), *Method));
		return true;
	}

	// Per MCP Streamable HTTP spec (2025-06-18 onward): every post-initialize request must
	// carry an Mcp-Session-Id header naming a known session. Missing header is 400; unknown
	// id is 404, which spec-compliant clients treat as a signal to start a new session via
	// initialize.
	FString SessionId;
	if (!UE::ModelContextProtocol::Private::GetSessionIdFromRequestHeaders(Request, SessionId))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Missing required Mcp-Session-Id header for '%s'"), *Method), EHttpServerResponseCodes::BadRequest);
		return true;
	}

	TSharedPtr<FModelContextProtocolSession> Session = FindSession(SessionId);
	if (!Session.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Unknown session id '%s' for '%s'; client should reinitialize"), *SessionId, *Method), EHttpServerResponseCodes::NotFound);
		return true;
	}

	FString HeaderProtocolVersion;
	if (UE::ModelContextProtocol::Private::GetProtocolVersionFromRequestHeaders(Request, HeaderProtocolVersion)
		&& HeaderProtocolVersion != Session->NegotiatedProtocolVersion)
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Mcp-Protocol-Version header '%s' does not match negotiated version '%s'"), *HeaderProtocolVersion, *Session->NegotiatedProtocolVersion));
		return true;
	}

	// After session validation, so a client with a stale session still gets 404 and can reinitialize while the modal is open.
	if (bIsTickingDuringModalLoop && !UE::ModelContextProtocol::Private::IsServedDuringModalLoop(Method))
	{
		UE::ModelContextProtocol::Private::CompleteWithModalDialogRejection(OnComplete, RequestId);
		return true;
	}

	const TSharedRef<FModelContextProtocolSession> SessionRef = Session.ToSharedRef();

	if (Method == UE::ModelContextProtocol::Private::Methods::NotificationsInitialized)
	{
		return ProcessInitializedNotificationJsonRpcCall(Request, RequestId, Params, SessionRef, OnComplete);
	}
	
	if (Method == UE::ModelContextProtocol::Private::Methods::NotificationsCancelled)
	{
		return ProcessNotificationCancelledJsonRpcCall(Request, RequestId, Params, SessionRef, OnComplete);
	}
	
	if (Method == UE::ModelContextProtocol::Private::Methods::ToolsList)
	{
		return ProcessListToolsJsonRpcCall(Request, RequestId, Params, SessionRef, OnComplete);
	}
	
	if (Method == UE::ModelContextProtocol::Private::Methods::ToolsCall)
	{
		return ProcessToolCallJsonRpcCall(Request, RequestId, Params, SessionRef, OnComplete);
	}
	
	if (Method == UE::ModelContextProtocol::Private::Methods::ResourcesList)
	{
		return ProcessListResourcesJsonRpcCall(Request, RequestId, Params, SessionRef, OnComplete);
	}

	check(Method == UE::ModelContextProtocol::Private::Methods::ResourcesRead);
	
	return ProcessReadResourceJsonRpcCall(Request, RequestId, Params, SessionRef, OnComplete);
}

bool FModelContextProtocolServer::ProcessPingJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const FHttpResultCallback& OnComplete)
{
	// Reply with an empty result per spec for ping.
	UE_LOGF(LogModelContextProtocol, Log, "Replying to Ping");
	FModelContextProtocolPingResult Result;
	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, Result);
	return true;
}

bool FModelContextProtocolServer::ProcessInitializeJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const FHttpResultCallback& OnComplete)
{
	// initialize is exempt from session validation: any Mcp-Session-Id header on this request is
	// ignored and a brand new session is created. This is the spec-prescribed recovery path for
	// clients that received a 404 from ProcessJsonRpcCall on a stale id.
	FModelContextProtocolInitializeParams InitializeParams;
	if (!UE::ModelContextProtocol::Private::ParseParamsOrError(TEXT("initialize"), RequestId, OnComplete, Params, InitializeParams))
	{
		// Request was completed (with error)
		return true;
	}

	// Negotiate protocol version per MCP spec:
	// If the server supports the client's version, respond with that version.
	// Otherwise, respond with the server's latest supported version.
	const FString NegotiatedVersion = UE::ModelContextProtocol::NegotiateProtocolVersion(InitializeParams.ProtocolVersion);
	UE_LOGF(LogModelContextProtocol, Display, "Client requested protocol version '%ls', negotiated '%ls'", *InitializeParams.ProtocolVersion, *NegotiatedVersion);

	// Create a new session for this client
	TSharedPtr<FModelContextProtocolSession> Session = MakeShared<FModelContextProtocolSession>();
	Session->ID = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	Session->Status = EModelContextProtocolSessionStatus::Initializing;
	Session->NegotiatedProtocolVersion = NegotiatedVersion;
	Session->ClientAddress = Request.PeerAddress;
	Session->ClientCapabilities = InitializeParams.Capabilities;
	Sessions.Add(Session);
	UE_LOGF(LogModelContextProtocol, Log, "Initializing new session: %ls", *Session->ID);

	// Reply with server capabilities
	FModelContextProtocolInitializeResult InitializeResult;
	InitializeResult.ProtocolVersion = NegotiatedVersion;
	FModelContextProtocolToolsCapability ToolsCapability;
	ToolsCapability.ListChanged = true;
	InitializeResult.Capabilities.Tools = ToolsCapability;
	InitializeResult.Capabilities.Resources = FModelContextProtocolResourcesCapability();

	const TArray<FString> Instructions = IModelContextProtocolModule::GetChecked().GatherInstructions();
	if (!Instructions.IsEmpty())
	{
		InitializeResult.Instructions = FString::Join(Instructions, TEXT("\n\n"));
	}

	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, InitializeResult, &Session->ID);
	return true;
}

bool FModelContextProtocolServer::ProcessInitializedNotificationJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete)
{
	Session->Status = EModelContextProtocolSessionStatus::Initialized;
	UE_LOGF(LogModelContextProtocol, Log, "Session initialized: %ls", *Session->ID);

	UE::ModelContextProtocol::Analytics::RecordSessionStartEvent(Session->ID, Session->NegotiatedProtocolVersion);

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

	const TSharedPtr<FJsonValue> CancelId = Params->TryGetField(TEXT("requestId"));

	if (!CancelId.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, /*RequestId*/nullptr, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, FString::Printf(TEXT("Expected requestId for notifications/cancelled for session: %s"), *Session->ID), EHttpServerResponseCodes::BadRequest);
		return true;
	}

	FModelContextProtocolToolRequestId ToolRequestId(CancelId.ToSharedRef());

	// A request that already finished is a no-op, not an error, per MCP spec; only the notification is acked.
	CancelActiveRequest(*Session, ToolRequestId, /*bWriteCancelledResponse*/false, bIsTickingDuringModalLoop ? &DeferredToolCancellations : nullptr);

	// Accept notification
	UE::ModelContextProtocol::Private::CompleteWithResponseCode(OnComplete, EHttpServerResponseCodes::Accepted);
	return true;
}

bool FModelContextProtocolServer::ProcessListToolsJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete)
{
	FJsonDomBuilder::FArray ToolsArray;

	const IModelContextProtocolModule& ModelContextProtocolModule = IModelContextProtocolModule::GetChecked();
	for (const TSharedRef<IModelContextProtocolTool>& Tool : ModelContextProtocolModule.GetTools())
	{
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
		if (const TSharedPtr<FJsonObject> OutputJsonSchemaObject = Tool->GetOutputJsonSchema())
		{
			ToolObject.Set(TEXT("outputSchema"), OutputJsonSchemaObject);
		}
		if (const TSharedPtr<FJsonObject> AnnotationsObject = Tool->GetAnnotations())
		{
			ToolObject.Set(TEXT("annotations"), AnnotationsObject);
		}
		ToolsArray.Add(ToolObject);
	}

	UE_LOGF(LogModelContextProtocol, Log, "Listing tools (%d)", ToolsArray.Num());

	TSharedRef<FJsonValueArray> AllToolsJsonValue = ToolsArray.AsJsonValue();
	const TArray<TSharedPtr<FJsonValue>>& AllTools = AllToolsJsonValue->AsArray();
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

	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultObject);
	return true;
}

bool FModelContextProtocolServer::ProcessToolCallJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete)
{
	if (!Params.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected params for call to tools/call"));
		return true;
	}

	FString ToolName;
	if (!Params->TryGetStringField(TEXT("name"), ToolName) || ToolName.IsEmpty())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected non-empty 'name' param for call to tools/call"));
		return true;
	}
	if (!RequestId.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Invalid request id"));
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

	UE_LOGF(LogModelContextProtocol, Log, "Running tool: '%ls'", *ToolName);
	FString PrettyJson;
	if (UE_LOG_ACTIVE(LogModelContextProtocol, VeryVerbose) && ToolArguments.IsValid() && FJsonSerializer::Serialize(ToolArguments.ToSharedRef(), TJsonWriterFactory<>::Create(&PrettyJson)))
	{
		UE_LOGF(LogModelContextProtocol, VeryVerbose, "'%ls' parameters:\n%ls",  *ToolName, *PrettyJson);
	}

	FModelContextProtocolToolRequestId ToolRequestId(RequestId.ToSharedRef());

	// A live duplicate would orphan the existing callback and leak its POST.
	if (Session->ActiveRequests.Contains(ToolRequestId))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("A tools/call with this request id is already in flight for this session"));
		return true;
	}
	if (Session->CancelledRequestsPendingCompletion.Contains(ToolRequestId))
	{
		UE::ModelContextProtocol::Private::CompleteWithClientRejection(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidRequest, TEXT("A tools/call with this request id was cancelled and is still completing; retry with a new request id"));
		return true;
	}

	TSharedPtr<FJsonValue> ProgressToken;
	const TSharedPtr<FJsonObject>* MetaParams = nullptr;
	if (Params->TryGetObjectField(TEXT("_meta"), MetaParams))
	{
		if (MetaParams && MetaParams->IsValid())
		{
			ProgressToken = (*MetaParams)->TryGetField(TEXT("progressToken"));
		}
	}

	// Only open a streamed text/event-stream response when the caller requested progress
	// notifications (a progressToken). The empty first write exists solely to open the SSE stream so
	// progress events can be pushed while the tool runs; an ordinary tool call has no progress events
	// and replies with a single application/json response below instead. Both shapes are now framed
	// by the engine HTTP server (`Content-Length` for the unary path, `Transfer-Encoding: chunked`
	// for the streaming path), so either path delineates end-of-message without a keep-alive stall.
	const bool bUseStreaming = ProgressToken.IsValid();

	FModelContextProtocolToolContext& Context = Session->ActiveRequests.Add(ToolRequestId);
	Context.Tool = Tool;
	Context.ProgressToken = ProgressToken;
	Context.OnComplete = OnComplete;
	Context.InvocationSerial = ++Session->NextInvocationSerial;
	Context.LastProgressSeconds = FPlatformTime::Seconds();

	// Carried verbatim, because testing the token instead would misfile a connection that died before dispatch as one that never existed.
	Context.ConnectionLiveness = Request.ConnectionLiveness;

	const uint64 InvocationSerial = Context.InvocationSerial;

	const FString SessionId = Session->ID;
	const TSharedRef<UE::ModelContextProtocol::Private::FToolInvocation> Invocation = MakeShared<UE::ModelContextProtocol::Private::FToolInvocation>(Tool);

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
	}

	TWeakPtr<bool> WeakServerLifetimeToken = ServerLifetimeToken;
	const double ToolCallStartTime = FPlatformTime::Seconds();
	// Hop to the game thread only when needed; see `IModelContextProtocolTool::FResultCallback` for the contract. The synchronous game-thread path avoids a tick of latency.
	auto HandleToolResult = [this, WeakServerLifetimeToken, RequestId, SessionId, ToolRequestId, InvocationSerial, ToolName, ToolCallStartTime, OnComplete, bUseStreaming, Invocation](const FModelContextProtocolToolResult& Result)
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

		TSharedPtr<FModelContextProtocolSession> Session = FindSession(SessionId);

		// Match the serial, not just the id: the entry may belong to a later invocation that reused it.
		const FModelContextProtocolToolContext* ActiveContext = Session.IsValid() ? Session->ActiveRequests.Find(ToolRequestId) : nullptr;
		if (ActiveContext == nullptr || ActiveContext->InvocationSerial != InvocationSerial)
		{
			// An older unreserved completion must not release a newer invocation's reservation.
			if (Session.IsValid())
			{
				const uint64* CancelledInvocationSerial = Session->CancelledRequestsPendingCompletion.Find(ToolRequestId);
				if (CancelledInvocationSerial && *CancelledInvocationSerial == InvocationSerial)
				{
					Session->CancelledRequestsPendingCompletion.Remove(ToolRequestId);
				}
			}
			return;
		}

		const TOptional<TWeakPtr<const FHttpConnectionLiveness>>& Liveness = ActiveContext->ConnectionLiveness;
		if (Liveness.IsSet() && !Liveness.GetValue().IsValid())
		{
			Session->ActiveRequests.Remove(ToolRequestId);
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

		FString PrettyResultJson;
		if (UE_LOG_ACTIVE(LogModelContextProtocol, VeryVerbose) && Result.JsonObject.IsValid()
			&& FJsonSerializer::Serialize(Result.JsonObject.ToSharedRef(), TJsonWriterFactory<>::Create(&PrettyResultJson)))
		{
			UE_LOGF(LogModelContextProtocol, VeryVerbose, "'%ls' result:\n%ls", *ToolName, *PrettyResultJson);
		}

		TSharedPtr<FJsonValue> ResultValue = MakeShared<FJsonValueObject>(Result.JsonObject);
		ResponseObject.Set(TEXT("result"), ResultValue);
		Session->ActiveRequests.Remove(ToolRequestId);

		if (!bUseStreaming)
		{
			// Ordinary (non-progress) tool call: reply with a single application/json response.
			// FHttpServerResponse::Create frames it with a Content-Length, so HTTP/1.1 clients can
			// detect end-of-message without a keep-alive stall, and the connection is never parked
			// awaiting a second write. This is the same single-write path used by initialize, ping,
			// tools/list, and the error responses above.
			UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultValue, &SessionId);
			return;
		}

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

	checkf(!bIsTickingDuringModalLoop, TEXT("Tool code must not run inside a modal loop; ProcessJsonRpcCall refuses tools/call there."));
	Tool->RunAsync(FModelContextProtocolToolRequestId(RequestId, SessionId, InvocationSerial), ToolArguments, [HandleToolResult = MoveTemp(HandleToolResult)](const FModelContextProtocolToolResult& Result)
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

bool FModelContextProtocolServer::ProcessListResourcesJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete)
{
	const IModelContextProtocolModule& ModelContextProtocolModule = IModelContextProtocolModule::GetChecked();

	LastResourceDescriptorList.Reset();
	for (const TSharedRef<IModelContextProtocolResourceProvider>& ResourceProvider : ModelContextProtocolModule.GetResourceProviders())
	{
		ResourceProvider->ListResources(LastResourceDescriptorList);
	}

	UE_LOGF(LogModelContextProtocol, Log, "Listing resources (%d)", LastResourceDescriptorList.Num());

	TSharedRef<FJsonValueArray> AllResourcesJsonValue = LastResourceDescriptorList.GetJsonArray();
	const TArray<TSharedPtr<FJsonValue>>& AllResources = AllResourcesJsonValue->AsArray();
	UE::ModelContextProtocol::Private::FPaginationResult PaginationResult;
	FString PaginationError;
	if (!UE::ModelContextProtocol::Private::ApplyPagination(AllResources, Params, PaginationResult, PaginationError))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, PaginationError);
		LastResourceDescriptorList.ReleaseJsonArray();
		return true;
	}

	FJsonDomBuilder::FObject ResultObject;
	ResultObject.Set(TEXT("resources"), MakeShared<FJsonValueArray>(MoveTemp(PaginationResult.Items)));
	if (PaginationResult.NextCursor.IsSet())
	{
		ResultObject.Set(TEXT("nextCursor"), PaginationResult.NextCursor.GetValue());
	}

	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultObject);

	LastResourceDescriptorList.ReleaseJsonArray();

	return true;
}

bool FModelContextProtocolServer::ProcessReadResourceJsonRpcCall(const FHttpServerRequest& Request, const TSharedPtr<FJsonValue>& RequestId, const TSharedPtr<FJsonObject>& Params, const TSharedRef<FModelContextProtocolSession>& Session, const FHttpResultCallback& OnComplete)
{
	if (!Params.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected params for call to resources/read"));
		return true;
	}

	FString ResourceUri;
	if (!Params->TryGetStringField(TEXT("uri"), ResourceUri))
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InvalidParams, TEXT("Expected uri param for call to resources/read"));
		return true;
	}

	// Look up which resource provider can serve this resource. Check the cache first (populated by resources/list),
	// then fall back to querying all providers directly, since clients may call resources/read without prior resources/list.
	TSharedPtr<const IModelContextProtocolResourceProvider> ResourceProvider = LastResourceDescriptorList.FindResourceProvider(ResourceUri);
	if (!ResourceProvider.IsValid())
	{
		const IModelContextProtocolModule& ModelContextProtocolModule = IModelContextProtocolModule::GetChecked();
		for (const TSharedRef<IModelContextProtocolResourceProvider>& Provider : ModelContextProtocolModule.GetResourceProviders())
		{
			FModelContextProtocolResourceDescriptorList ProviderResources;
			Provider->ListResources(ProviderResources);
			if (ProviderResources.FindResourceProvider(ResourceUri).IsValid())
			{
				ResourceProvider = Provider;
				break;
			}
		}
	}

	if (!ResourceProvider.IsValid())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::ResourceNotFound, FString::Printf(TEXT("Resource not found: %s"), *ResourceUri));
		return true;
	}

	TValueOrError<FModelContextProtocolResource, FString> ResourceOrError = ResourceProvider->ReadResource(ResourceUri);
	if (ResourceOrError.HasError())
	{
		UE::ModelContextProtocol::Private::CompleteWithError(OnComplete, RequestId, UE::ModelContextProtocol::Private::EJsonRpcErrorCode::InternalError, FString::Printf(TEXT("Error reading resource: %s"), *ResourceOrError.GetError()));
		return true;
	}

	FJsonDomBuilder::FObject ResultObject;
	ResultObject.Set(TEXT("contents"), FJsonDomBuilder::FArray().Add(ResourceOrError.GetValue().GetJsonObject()));

	UE::ModelContextProtocol::Private::CompleteWithResult(OnComplete, RequestId, ResultObject);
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
	for (const TSharedPtr<FModelContextProtocolSession>& Session : Sessions)
	{
		if (!Session.IsValid())
		{
			continue;
		}

		for (const TPair<FModelContextProtocolToolRequestId, FModelContextProtocolToolContext>& ToolRequest : Session->ActiveRequests)
		{
			const TOptional<TWeakPtr<const FHttpConnectionLiveness>>& Liveness = ToolRequest.Value.ConnectionLiveness;
			if (Liveness.IsSet() && !Liveness.GetValue().IsValid())
			{
				Disconnected.Add({Session, ToolRequest.Key, ToolRequest.Value.InvocationSerial});
			}
		}
	}

	TArray<FDeferredToolCancellation>* CancellationQueue = bIsTickingDuringModalLoop ? &DeferredToolCancellations : nullptr;
	for (const FDisconnectedRequest& Entry : Disconnected)
	{
		FModelContextProtocolSession& Session = *Entry.Session;
		const FModelContextProtocolToolContext* Context = Session.ActiveRequests.Find(Entry.RequestId);
		if (Context == nullptr || Context->InvocationSerial != Entry.InvocationSerial)
		{
			// A previous cancellation can complete this invocation and admit a replacement with the same request id.
			continue;
		}

		// Names the tool and the id, because concurrent calls on one session are otherwise indistinguishable.
		const FString ToolName = Context->Tool.IsValid() ? Context->Tool->GetName() : TEXT("<unknown>");
		FString RequestIdText;
		if (!Entry.RequestId.RequestId.IsValid() || !Entry.RequestId.RequestId->TryGetString(RequestIdText))
		{
			RequestIdText = TEXT("<none>");
		}

		UE_LOGF(LogModelContextProtocol, Log, "Session '%ls': client disconnected, cancelling in-flight tool '%ls' (request '%ls').", *Session.ID, *ToolName, *RequestIdText);

		// A disconnected peer cannot receive a JSON-RPC cancellation error.
		CancelActiveRequest(Session, Entry.RequestId, /*bWriteCancelledResponse*/false, CancellationQueue);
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

			for (auto& [RequestId, Context] : Session->ActiveRequests)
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
	// CancelAsync is tool code, which must not run inside a modal loop because tools may assume an ordinary engine tick, so the queue waits for the next ordinary Tick or Stop.
	if (!bIsTickingDuringModalLoop)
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
				for (TPair<FModelContextProtocolToolRequestId, FModelContextProtocolToolContext>& ToolRequest : Session->ActiveRequests)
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

	// We do not currently support sse on a separate endpoint
	UE::ModelContextProtocol::Private::CompleteWithResponseCode(UE::ModelContextProtocol::Private::MakeCorsResultCallback(OnComplete, AllowedOrigin), EHttpServerResponseCodes::BadMethod);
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
	const TArray<FString>* RequestedMethods = Request.Headers.Find(UE::ModelContextProtocol::Private::AccessControlRequestMethodHeader);
	if (AllowedOrigin.IsEmpty() || !RequestedMethods || RequestedMethods->IsEmpty())
	{
		CorsOnComplete(UE::ModelContextProtocol::Private::CreateOptionsProbeResponse());
		return true;
	}

	CorsOnComplete(UE::ModelContextProtocol::Private::CreatePreflightResponse());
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
			CancelActiveRequests(*Session, bIsTickingDuringModalLoop ? &DeferredToolCancellations : nullptr);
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
