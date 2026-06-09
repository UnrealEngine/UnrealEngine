// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocol.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HttpFwd.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::ModelContextProtocol::Tests
{
	inline FString GetTestBaseUrl()
	{
		return FString::Printf(TEXT("http://127.0.0.1:%d%s"), UE::ModelContextProtocol::DefaultServerPort, UE::ModelContextProtocol::DefaultServerUrlPath);
	}

	inline FString JsonObjectToString(const TSharedRef<FJsonObject>& JsonObject)
	{
		FString OutputString;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
		FJsonSerializer::Serialize(JsonObject, Writer);
		return OutputString;
	}

	inline TSharedRef<FJsonObject> MakeJsonRpcRequest(const FString& Method, const TSharedPtr<FJsonValue>& RequestId = MakeShared<FJsonValueNumber>(1), const TSharedPtr<FJsonObject>& Params = nullptr)
	{
		TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("jsonrpc"), UE::ModelContextProtocol::JsonRpcVersion);
		Request->SetStringField(TEXT("method"), Method);
		if (RequestId.IsValid())
		{
			Request->SetField(TEXT("id"), RequestId);
		}
		if (Params.IsValid())
		{
			Request->SetObjectField(TEXT("params"), Params);
		}
		return Request;
	}

	inline TSharedRef<FJsonObject> MakeJsonRpcNotification(const FString& Method, const TSharedPtr<FJsonObject>& Params = nullptr)
	{
		TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("jsonrpc"), UE::ModelContextProtocol::JsonRpcVersion);
		Request->SetStringField(TEXT("method"), Method);
		if (Params.IsValid())
		{
			Request->SetObjectField(TEXT("params"), Params);
		}
		return Request;
	}

	/**
	 * Parse a JSON-RPC response body into a JSON object, accepting both shapes the server emits for
	 * tools/call: an SSE-framed "data: {json}\n\n" body (progress-streaming path) and a single
	 * application/json body (ordinary non-progress path). When no "data: " line is present the whole
	 * body is parsed as JSON, so the same helper works regardless of which path the call took.
	 */
	inline TSharedPtr<FJsonObject> ParseJsonRpcResponse(FHttpResponsePtr Response)
	{
		if (!Response.IsValid())
		{
			return nullptr;
		}
		FString Content = Response->GetContentAsString();
		// SSE format: "data: {json}\n\n" — extract only the first data line's payload
		int32 DataIndex = Content.Find(TEXT("data: "));
		if (DataIndex == INDEX_NONE)
		{
			// Not SSE-framed: a single application/json response (non-progress tools/call, or any of
			// initialize/ping/tools/list). Parse the entire body as JSON.
			FString WholeBody = Content;
			WholeBody.TrimEndInline();
			TSharedPtr<FJsonObject> JsonObject;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(WholeBody);
			if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
			{
				UE_LOGF(LogModelContextProtocol, Warning, "ParseJsonRpcResponse: Failed to parse JSON from response body: %ls", *WholeBody);
				return nullptr;
			}
			return JsonObject;
		}
		FString JsonStr = Content.Mid(DataIndex + 6);
		// Truncate at the first newline to isolate the single data line
		int32 NewlineIndex;
		if (JsonStr.FindChar(TEXT('\n'), NewlineIndex))
		{
			JsonStr.LeftInline(NewlineIndex);
		}
		JsonStr.TrimEndInline();
		TSharedPtr<FJsonObject> JsonObject;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
		if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
		{
			UE_LOGF(LogModelContextProtocol, Warning, "ParseJsonRpcResponse: Failed to parse JSON from SSE data line: %ls", *JsonStr);
			return nullptr;
		}
		return JsonObject;
	}
}
