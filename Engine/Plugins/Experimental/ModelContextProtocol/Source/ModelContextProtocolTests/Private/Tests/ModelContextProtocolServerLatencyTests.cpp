// Copyright Epic Games, Inc. All Rights Reserved.

#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolTool.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolTestUtilities.h"
#include "Mocks/MockModelContextProtocolTool.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// ---------------------------------------------------------------------------
// FModelContextProtocolServerLatencyTests
//
// A non-progress `tools/call` is answered with a single application/json
// response, which `FHttpServerResponse::Create` frames with a Content-Length.
// That framing is what lets a standards-conformant HTTP/1.1 client (curl,
// libcurl, browser fetch) detect end-of-message and return immediately.
//
// The alternative shape - an SSE (`MultipleWriteStream`) response - carries no
// Content-Length, and the engine HTTP server has no chunked-transfer path
// (`FHttpConnectionResponseWriteContext::ResetContext` omits Content-Length for
// `MultipleWriteStream` responses). A client cannot detect end-of-body on such a
// body and, with `Connection: keep-alive` asserted, idles until the HttpServer
// keep-alive timeout (`FHttpConnection::ConnectionKeepAliveTimeout`, currently
// 15s) closes the socket, even when the JSON-RPC result was delivered in
// milliseconds.
//
// This test exercises the full happy path - initialize, notifications/initialized,
// tools/call against a synchronous mock tool - and asserts the client observes
// the call completing well under that keep-alive timeout, so an unframed-body
// response that masked delivery behind the timeout would fail the test.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerLatencyTests,
	"AIAssistant.ModelContextProtocol.Server.Latency",
	EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)

	FString SessionId;
	FString ServerBaseUrl;
	TSharedPtr<FMockModelContextProtocolTool> MockTool;

	// Body delivery on a healthy local stack is well under 500ms; an unframed-body response
	// stretches the observed round-trip to the ~15s keep-alive timeout. The threshold is
	// generous to absorb CI jitter while still catching that keep-alive-timeout signature.
	static constexpr double MaxAcceptableCallSeconds = 5.0;

	void SendJsonRpcRequest(const TSharedRef<FJsonObject>& JsonRpcBody, const TFunction<void(FHttpResponsePtr, bool)>& OnComplete, const FString& InSessionId = FString())
	{
		FHttpModule& HttpModule = FHttpModule::Get();
		TSharedRef<IHttpRequest> HttpRequest = HttpModule.CreateRequest();
		HttpRequest->SetURL(ServerBaseUrl);
		HttpRequest->SetVerb(TEXT("POST"));
		HttpRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		HttpRequest->SetHeader(TEXT("Accept"), TEXT("application/json, text/event-stream"));
		HttpRequest->SetHeader(TEXT("Mcp-Protocol-Version"), UE::ModelContextProtocol::ProtocolVersion);
		if (!InSessionId.IsEmpty())
		{
			HttpRequest->SetHeader(TEXT("Mcp-Session-Id"), InSessionId);
		}
		HttpRequest->SetContentAsString(UE::ModelContextProtocol::Tests::JsonObjectToString(JsonRpcBody));
		HttpRequest->OnProcessRequestComplete().BindLambda([OnComplete](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			OnComplete(Response, bConnectedSuccessfully);
		});
		HttpRequest->ProcessRequest();
	}

	void InitializeSession(const TFunction<void(bool)>& OnReady)
	{
		using namespace UE::ModelContextProtocol::Tests;

		TSharedRef<FJsonObject> InitParams = MakeShared<FJsonObject>();
		InitParams->SetStringField(TEXT("protocolVersion"), UE::ModelContextProtocol::ProtocolVersion);
		TSharedRef<FJsonObject> ClientInfo = MakeShared<FJsonObject>();
		ClientInfo->SetStringField(TEXT("name"), TEXT("LatencyTestClient"));
		ClientInfo->SetStringField(TEXT("version"), TEXT("1.0"));
		InitParams->SetObjectField(TEXT("clientInfo"), ClientInfo);
		InitParams->SetObjectField(TEXT("capabilities"), MakeShared<FJsonObject>());

		TSharedRef<FJsonObject> InitRequest = MakeJsonRpcRequest(TEXT("initialize"), MakeShared<FJsonValueNumber>(1), InitParams);
		SendJsonRpcRequest(InitRequest, [this, OnReady](FHttpResponsePtr Response, bool bConnected)
		{
			if (!bConnected || !Response.IsValid())
			{
				OnReady(false);
				return;
			}
			SessionId = Response->GetHeader(TEXT("Mcp-Session-Id"));
			if (SessionId.IsEmpty())
			{
				OnReady(false);
				return;
			}

			TSharedRef<FJsonObject> InitializedNotification = MakeJsonRpcNotification(TEXT("notifications/initialized"));
			SendJsonRpcRequest(InitializedNotification, [OnReady](FHttpResponsePtr, bool bNotifyConnected)
			{
				OnReady(bNotifyConnected);
			}, SessionId);
		});
	}

	void CleanupSession(const FDoneDelegate& Done)
	{
		if (SessionId.IsEmpty())
		{
			Done.Execute();
			return;
		}

		FHttpModule& HttpModule = FHttpModule::Get();
		TSharedRef<IHttpRequest> DeleteRequest = HttpModule.CreateRequest();
		DeleteRequest->SetURL(ServerBaseUrl);
		DeleteRequest->SetVerb(TEXT("DELETE"));
		DeleteRequest->SetHeader(TEXT("Mcp-Session-Id"), SessionId);
		DeleteRequest->OnProcessRequestComplete().BindLambda([this, Done](FHttpRequestPtr, FHttpResponsePtr, bool)
		{
			SessionId.Reset();
			Done.Execute();
		});
		DeleteRequest->ProcessRequest();
	}

END_DEFINE_SPEC(FModelContextProtocolServerLatencyTests)

void FModelContextProtocolServerLatencyTests::Define()
{
	using namespace UE::ModelContextProtocol::Tests;

	BeforeEach([this]()
	{
		MockTool = MakeShared<FMockModelContextProtocolTool>();
		MockTool->Name = TEXT("test_latency_probe");
		MockTool->Description = TEXT("Synchronous no-op tool used to time tools/call delivery");

		ServerBaseUrl.Reset();
		if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
		{
			Module->AddTool(MockTool.ToSharedRef());

			// Resolve the live server's actual port rather than assuming the default.
			// Editors started with -ModelContextProtocolPort=N (or with the port overridden
			// in project settings) will not be listening on UE::ModelContextProtocol::DefaultServerPort.
			if (FModelContextProtocolServer* Server = Module->GetServer())
			{
				const uint32 ActivePort = Server->GetServerPort();
				if (ActivePort != 0)
				{
					ServerBaseUrl = FString::Printf(TEXT("http://127.0.0.1:%u%s"), ActivePort, UE::ModelContextProtocol::DefaultServerUrlPath);
				}
			}
		}
		SessionId.Reset();
	});

	AfterEach([this]()
	{
		if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
		{
			if (MockTool.IsValid())
			{
				Module->RemoveTool(MockTool.ToSharedRef());
			}
		}
		MockTool.Reset();
	});

	LatentIt("tools/call should complete promptly after the tool result is produced",
		FTimespan::FromSeconds(30.0),
		[this](const FDoneDelegate& Done)
		{
			if (!TestFalse(TEXT("Live MCP server URL should resolve from IModelContextProtocolModule::GetServer()->GetServerPort() - is the server running?"), ServerBaseUrl.IsEmpty()))
			{
				Done.Execute();
				return;
			}
			AddInfo(FString::Printf(TEXT("Hitting MCP server at %s"), *ServerBaseUrl));

			InitializeSession([this, Done](bool bReady)
			{
				if (!TestTrue(TEXT("Session handshake should succeed - the MCP server must be running on the default port"), bReady))
				{
					CleanupSession(Done);
					return;
				}

				TSharedRef<FJsonObject> Arguments = MakeShared<FJsonObject>();
				TSharedRef<FJsonObject> CallParams = MakeShared<FJsonObject>();
				CallParams->SetStringField(TEXT("name"), MockTool->Name);
				CallParams->SetObjectField(TEXT("arguments"), Arguments);

				TSharedRef<FJsonObject> CallRequest = MakeJsonRpcRequest(TEXT("tools/call"), MakeShared<FJsonValueNumber>(2), CallParams);

				const double CallStartSeconds = FPlatformTime::Seconds();
				SendJsonRpcRequest(CallRequest, [this, Done, CallStartSeconds](FHttpResponsePtr Response, bool bConnected)
				{
					const double ElapsedSeconds = FPlatformTime::Seconds() - CallStartSeconds;
					AddInfo(FString::Printf(TEXT("tools/call client-observed elapsed = %.3fs"), ElapsedSeconds));

					if (TestTrue(TEXT("tools/call should connect"), bConnected) &&
						TestTrue(TEXT("tools/call should produce a response"), Response.IsValid()))
					{
						TestEqual(TEXT("tools/call response code should be 200"), Response->GetResponseCode(), 200);
						TestTrue(TEXT("tools/call mock tool should have run"), MockTool.IsValid() && MockTool->bRunCalled);
						// A non-progress tools/call is answered with a framed application/json response;
						// that Content-Length framing is what lets the HTTP/1.1 client detect
						// end-of-message, which is the prompt completion timed below. Asserting the
						// content type here distinguishes a framing failure from a slow tool: a
						// text/event-stream body would also explain a near-timeout elapsed time.
						TestTrue(TEXT("non-progress tools/call should be application/json, not text/event-stream"),
							Response->GetContentType().Contains(TEXT("application/json")));
					}

					TestTrue(
						FString::Printf(TEXT("tools/call should complete within %.1fs (actual %.3fs). A value near the HttpServer keep-alive timeout (~15s) indicates the SSE response is unframed: no Content-Length and no Transfer-Encoding: chunked while Connection: keep-alive is asserted."),
							MaxAcceptableCallSeconds, ElapsedSeconds),
						ElapsedSeconds < MaxAcceptableCallSeconds);

					CleanupSession(Done);
				}, SessionId);
			});
		});
}

#endif
