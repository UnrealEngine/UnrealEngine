// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModelContextProtocolHttpTestClient.h"

#include "ModelContextProtocolTestUtilities.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"

namespace UE::ModelContextProtocol::Tests
{
	TSharedPtr<FJsonObject> FHttpTestResponse::GetResult() const
	{
		const TSharedPtr<FJsonObject>* Result = nullptr;
		return JsonRpc.IsValid() && JsonRpc->TryGetObjectField(TEXT("result"), Result) ? *Result : nullptr;
	}

	TSharedPtr<FJsonObject> FHttpTestResponse::GetError() const
	{
		const TSharedPtr<FJsonObject>* Error = nullptr;
		return JsonRpc.IsValid() && JsonRpc->TryGetObjectField(TEXT("error"), Error) ? *Error : nullptr;
	}

	FString FHttpTestResponse::GetHeader(const FString& Name) const
	{
		return Response.IsValid() ? Response->GetHeader(Name) : FString();
	}

	FString FHttpTestResponse::Describe() const
	{
		if (!bConnected || !Response.IsValid())
		{
			return TEXT("no HTTP response");
		}
		// Enough of the body to show a JSON-RPC error without flooding the log with a tools/list of every tool.
		constexpr int32 MaxBodyCharacters = 512;
		return FString::Printf(TEXT("HTTP %d: %s"), Code, *Response->GetContentAsString().Left(MaxBodyCharacters));
	}

	FHttpTestClient::FHttpTestClient(const FString& InUrl)
		: Url(InUrl)
	{
	}

	void FHttpTestClient::Initialize(const FString& RequestedProtocolVersion, FOnHttpTestResponse OnComplete)
	{
		TSharedRef<FJsonObject> ClientInfo = MakeShared<FJsonObject>();
		ClientInfo->SetStringField(TEXT("name"), TEXT("QA_ModelContextProtocolTestClient"));
		ClientInfo->SetStringField(TEXT("version"), TEXT("1.0"));

		TSharedRef<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("protocolVersion"), RequestedProtocolVersion);
		Params->SetObjectField(TEXT("capabilities"), MakeShared<FJsonObject>());
		Params->SetObjectField(TEXT("clientInfo"), ClientInfo);

		SessionId.Reset();
		NegotiatedProtocolVersion.Reset();
		const TSharedRef<FJsonObject> Body = MakeJsonRpcRequest(TEXT("initialize"), MakeShared<FJsonValueNumber>(NextRequestId++), Params);
		Send(TEXT("POST"), Body, {}, [WeakThis = AsWeak(), OnComplete = MoveTemp(OnComplete)](const FHttpTestResponse& Result)
		{
			if (TSharedPtr<FHttpTestClient> This = WeakThis.Pin())
			{
				// Keep the session id even when the result is an error: the server may have created the session anyway.
				This->SessionId = Result.GetHeader(TEXT("Mcp-Session-Id"));
				if (const TSharedPtr<FJsonObject> InitializeResult = Result.GetResult())
				{
					InitializeResult->TryGetStringField(TEXT("protocolVersion"), This->NegotiatedProtocolVersion);
				}
			}
			OnComplete(Result);
		});
	}

	void FHttpTestClient::SendInitializedNotification(FOnHttpTestResponse OnComplete)
	{
		Send(TEXT("POST"), MakeJsonRpcNotification(TEXT("notifications/initialized")), {}, MoveTemp(OnComplete));
	}

	void FHttpTestClient::SendRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params, FOnHttpTestResponse OnComplete)
	{
		Send(TEXT("POST"), MakeJsonRpcRequest(Method, MakeShared<FJsonValueNumber>(NextRequestId++), Params), {}, MoveTemp(OnComplete));
	}

	void FHttpTestClient::CallTool(const FString& Name, const TSharedPtr<FJsonObject>& Arguments, FOnHttpTestResponse OnComplete)
	{
		TSharedRef<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("name"), Name);
		Params->SetObjectField(TEXT("arguments"), Arguments.IsValid() ? Arguments : MakeShared<FJsonObject>());
		SendRequest(TEXT("tools/call"), Params, MoveTemp(OnComplete));
	}

	void FHttpTestClient::SendPreflight(const FString& RequestMethod, const FString& RequestHeaders, FOnHttpTestResponse OnComplete)
	{
		TMap<FString, FString> Headers;
		Headers.Add(TEXT("Access-Control-Request-Method"), RequestMethod);
		if (!RequestHeaders.IsEmpty())
		{
			Headers.Add(TEXT("Access-Control-Request-Headers"), RequestHeaders);
		}
		Send(TEXT("OPTIONS"), nullptr, Headers, MoveTemp(OnComplete));
	}

	void FHttpTestClient::DeleteSession(TFunction<void()> OnComplete)
	{
		if (SessionId.IsEmpty())
		{
			OnComplete();
			return;
		}
		Send(TEXT("DELETE"), nullptr, {}, [WeakThis = AsWeak(), OnComplete = MoveTemp(OnComplete)](const FHttpTestResponse&)
		{
			if (TSharedPtr<FHttpTestClient> This = WeakThis.Pin())
			{
				This->SessionId.Reset();
			}
			OnComplete();
		});
	}

	void FHttpTestClient::Send(const FString& Verb, const TSharedPtr<FJsonObject>& Body, const TMap<FString, FString>& ExtraHeaders, FOnHttpTestResponse OnComplete)
	{
		TSharedRef<IHttpRequest> HttpRequest = FHttpModule::Get().CreateRequest();
		HttpRequest->SetURL(Url);
		HttpRequest->SetVerb(Verb);
		if (Body.IsValid())
		{
			HttpRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
			// Streamable HTTP clients must accept both a JSON body and an SSE stream.
			HttpRequest->SetHeader(TEXT("Accept"), TEXT("application/json, text/event-stream"));
			HttpRequest->SetContentAsString(JsonObjectToString(Body.ToSharedRef()));
		}
		if (!Origin.IsEmpty())
		{
			HttpRequest->SetHeader(TEXT("Origin"), Origin);
		}
		// A preflight carries no session: a browser sends it before the real request, without credentials or custom headers.
		if (Verb != TEXT("OPTIONS"))
		{
			if (!SessionId.IsEmpty())
			{
				HttpRequest->SetHeader(TEXT("Mcp-Session-Id"), SessionId);
			}
			if (!NegotiatedProtocolVersion.IsEmpty())
			{
				HttpRequest->SetHeader(TEXT("MCP-Protocol-Version"), NegotiatedProtocolVersion);
			}
		}
		for (const TPair<FString, FString>& Header : ExtraHeaders)
		{
			HttpRequest->SetHeader(Header.Key, Header.Value);
		}

		// The callback keeps the client alive until the request completes. It is dropped when Close() was called after the request was sent.
		HttpRequest->OnProcessRequestComplete().BindLambda([KeepAlive = AsShared(), RequestGeneration = Generation, OnComplete = MoveTemp(OnComplete)](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			if (RequestGeneration != KeepAlive->Generation)
			{
				return;
			}

			FHttpTestResponse Result;
			Result.bConnected = bConnectedSuccessfully && Response.IsValid();
			Result.Response = Response;
			if (Result.bConnected)
			{
				Result.Code = Response->GetResponseCode();
				// Only JSON and SSE bodies carry JSON-RPC. Parsing anything else (e.g. a plain-text error page) would log a parse warning.
				const FString ContentType = Response->GetContentType();
				if (!Response->GetContentAsString().IsEmpty()
					&& (ContentType.Contains(TEXT("application/json"), ESearchCase::IgnoreCase) || ContentType.Contains(TEXT("text/event-stream"), ESearchCase::IgnoreCase)))
				{
					Result.JsonRpc = ParseJsonRpcResponse(Response);
				}
			}
			OnComplete(Result);
		});
		HttpRequest->ProcessRequest();
	}

	TArray<FString> FHttpTestClient::GetToolNames(const FJsonObject& ToolsListResult)
	{
		TArray<FString> Names;
		const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
		if (ToolsListResult.TryGetArrayField(TEXT("tools"), Tools))
		{
			for (const TSharedPtr<FJsonValue>& Tool : *Tools)
			{
				const TSharedPtr<FJsonObject>* ToolObject = nullptr;
				FString Name;
				if (Tool.IsValid() && Tool->TryGetObject(ToolObject) && (*ToolObject)->TryGetStringField(TEXT("name"), Name))
				{
					Names.Add(Name);
				}
			}
		}
		Names.Sort();
		return Names;
	}

	TSharedPtr<FJsonObject> FHttpTestClient::FindTool(const FJsonObject& ToolsListResult, const FString& Name)
	{
		const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
		if (ToolsListResult.TryGetArrayField(TEXT("tools"), Tools))
		{
			for (const TSharedPtr<FJsonValue>& Tool : *Tools)
			{
				const TSharedPtr<FJsonObject>* ToolObject = nullptr;
				FString ToolName;
				if (Tool.IsValid() && Tool->TryGetObject(ToolObject) && (*ToolObject)->TryGetStringField(TEXT("name"), ToolName) && ToolName.Equals(Name, ESearchCase::CaseSensitive))
				{
					return *ToolObject;
				}
			}
		}
		return nullptr;
	}

	FString FHttpTestClient::GetToolResultText(const FJsonObject& ToolCallResult, bool& bOutIsError)
	{
		bOutIsError = false;
		ToolCallResult.TryGetBoolField(TEXT("isError"), bOutIsError);

		FString Text;
		const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
		if (ToolCallResult.TryGetArrayField(TEXT("content"), Content))
		{
			for (const TSharedPtr<FJsonValue>& Item : *Content)
			{
				const TSharedPtr<FJsonObject>* ItemObject = nullptr;
				FString ItemText;
				if (Item.IsValid() && Item->TryGetObject(ItemObject) && (*ItemObject)->TryGetStringField(TEXT("text"), ItemText))
				{
					Text += ItemText;
				}
			}
		}
		return Text;
	}

	TArray<FString> FHttpTestClient::ParseToolsetCatalog(const FString& CatalogText)
	{
		TArray<FString> Lines;
		CatalogText.ParseIntoArrayLines(Lines);

		TArray<FString> Names;
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("- ")))
			{
				FString Name = Line.Mid(2);
				int32 ColonIndex = INDEX_NONE;
				if (Name.FindChar(TEXT(':'), ColonIndex))
				{
					Name.LeftInline(ColonIndex);
				}
				Names.Add(Name.TrimStartAndEnd());
			}
		}
		return Names;
	}

	bool FHttpTestClient::ContainsCaseSensitive(const TArray<FString>& Names, const FString& Name)
	{
		return Names.ContainsByPredicate([&Name](const FString& Candidate) { return Candidate.Equals(Name, ESearchCase::CaseSensitive); });
	}

	TArray<FString> FHttpTestClient::ParseHeaderTokens(const FString& HeaderValue)
	{
		TArray<FString> Tokens;
		HeaderValue.ParseIntoArray(Tokens, TEXT(","));
		for (FString& Token : Tokens)
		{
			Token.TrimStartAndEndInline();
		}
		Tokens.RemoveAll([](const FString& Token) { return Token.IsEmpty(); });
		return Tokens;
	}
}
