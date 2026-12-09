// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "HttpFwd.h"
#include "Interfaces/IHttpResponse.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

namespace UE::ModelContextProtocol::Tests
{
	/** One HTTP exchange with an MCP server, as the test client saw it. */
	struct FHttpTestResponse
	{
		/** False when the request never got an HTTP response (connection refused, timeout). */
		bool bConnected = false;

		/** HTTP status code, or 0 without a response. */
		int32 Code = 0;

		/** The raw response, for headers and the body. Null without a response. */
		FHttpResponsePtr Response;

		/** The JSON-RPC envelope parsed from a JSON or SSE body. Null for an empty or non-JSON body (e.g. 202 Accepted). */
		TSharedPtr<FJsonObject> JsonRpc;

		/** The JSON-RPC "result" object, or null. */
		TSharedPtr<FJsonObject> GetResult() const;

		/** The JSON-RPC "error" object, or null. */
		TSharedPtr<FJsonObject> GetError() const;

		/** A response header, or an empty string. Header names are case insensitive. */
		FString GetHeader(const FString& Name) const;

		/** "HTTP <code>: <first 512 characters of the body>" or "no HTTP response", for assertion messages. */
		FString Describe() const;
	};

	using FOnHttpTestResponse = TFunction<void(const FHttpTestResponse&)>;

	/**
	 * A minimal MCP client over Streamable HTTP, standing in for an external client such as Claude Code in editor specs.
	 *
	 * It only does the transport: the initialize handshake, JSON-RPC requests with the session and protocol version headers,
	 * CORS preflights and session deletion. It makes no assertions; specs check the FHttpTestResponse they get back.
	 * Every call is asynchronous and completes on the game thread, so use it from LatentIt / LatentBeforeEach / LatentAfterEach.
	 * Keep the client in a TSharedRef while requests are in flight; callbacks hold a reference to it.
	 */
	class FHttpTestClient : public TSharedFromThis<FHttpTestClient>
	{
	public:
		/** Url is the full endpoint, e.g. http://localhost:8000/mcp. */
		explicit FHttpTestClient(const FString& InUrl);

		/** Sends this Origin header on every request, like a browser-based client. Empty (the default) sends none, like a native client. */
		void SetOrigin(const FString& InOrigin) { Origin = InOrigin; }

		const FString& GetUrl() const { return Url; }
		const FString& GetOrigin() const { return Origin; }

		/** The Mcp-Session-Id from the last initialize response, kept even when initialize failed so the session can still be deleted. */
		const FString& GetSessionId() const { return SessionId; }

		/** The protocolVersion the server returned from initialize. Sent as MCP-Protocol-Version on later requests. */
		const FString& GetNegotiatedProtocolVersion() const { return NegotiatedProtocolVersion; }

		/** Sends initialize asking for RequestedProtocolVersion, and records the session id and negotiated version. */
		void Initialize(const FString& RequestedProtocolVersion, FOnHttpTestResponse OnComplete);

		/** Sends the notifications/initialized notification. An accepting server answers 202 with no body. */
		void SendInitializedNotification(FOnHttpTestResponse OnComplete);

		/** Sends a JSON-RPC request with the next request id. */
		void SendRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params, FOnHttpTestResponse OnComplete);

		/** tools/call for Name with Arguments (an empty object when null). */
		void CallTool(const FString& Name, const TSharedPtr<FJsonObject>& Arguments, FOnHttpTestResponse OnComplete);

		/** Sends a CORS preflight (OPTIONS with Access-Control-Request-Method and -Headers), as a browser does before a cross-origin POST. */
		void SendPreflight(const FString& RequestMethod, const FString& RequestHeaders, FOnHttpTestResponse OnComplete);

		/** Deletes the session (HTTP DELETE with Mcp-Session-Id), then calls OnComplete. Calls it straight away when there is no session. */
		void DeleteSession(TFunction<void()> OnComplete);

		/**
		 * Drops the callbacks of every request sent before this call: an answer that arrives later (e.g. after a latent command timed out
		 * and the next case started) is ignored instead of running a callback whose test case has ended. Requests sent afterwards, such as
		 * DeleteSession during cleanup, still complete normally.
		 */
		void Close() { ++Generation; }

		/** The "name" of every tool in a tools/list result, sorted. */
		static TArray<FString> GetToolNames(const FJsonObject& ToolsListResult);

		/** The tool object named Name in a tools/list result, or null. */
		static TSharedPtr<FJsonObject> FindTool(const FJsonObject& ToolsListResult, const FString& Name);

		/** The text content of a tools/call result, joined. bOutIsError receives the result's isError flag. */
		static FString GetToolResultText(const FJsonObject& ToolCallResult, bool& bOutIsError);

		/** Toolset names from list_toolsets text, which has one "- <name>[: <description>]" line per toolset. */
		static TArray<FString> ParseToolsetCatalog(const FString& CatalogText);

		/** Tool, toolset and header-value names are case sensitive, but TArray<FString>::Contains ignores case. */
		static bool ContainsCaseSensitive(const TArray<FString>& Names, const FString& Name);

		/** The comma-separated tokens of a header value such as Access-Control-Allow-Headers, trimmed. */
		static TArray<FString> ParseHeaderTokens(const FString& HeaderValue);

	private:
		void Send(const FString& Verb, const TSharedPtr<FJsonObject>& Body, const TMap<FString, FString>& ExtraHeaders, FOnHttpTestResponse OnComplete);

		FString Url;
		FString Origin;
		FString SessionId;
		FString NegotiatedProtocolVersion;
		int32 NextRequestId = 1;

		/** Bumped by Close(). A request only delivers its callback while the generation it was sent in is still current. */
		uint32 Generation = 0;
	};
}
