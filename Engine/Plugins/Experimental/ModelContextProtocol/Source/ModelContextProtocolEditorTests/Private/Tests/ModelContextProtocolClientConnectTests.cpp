// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolHttpTestClient.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolToolSearch.h"
#include "ModelContextProtocolVersion.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ModelContextProtocol::Tests::ClientConnect
{
	/** The origin of a browser-based MCP client on this machine. 6274 is the MCP Inspector's default port. */
	const TCHAR* const BrowserClientOrigin = TEXT("http://localhost:6274");

	/** An earlier MCP revision that clients built against it still request. The server must agree to it, not answer with its own newest one. */
	const TCHAR* const EarlierProtocolVersion = TEXT("2025-06-18");

	/** The tool search meta-tools the server lists in tools/list instead of every toolset tool. */
	const TCHAR* const MetaToolNames[] = { ListToolsetsName, DescribeToolsetsName, DescribeToolsName, CallToolName };

	/** True when a comma-separated header value has Token as one whole entry. Header names are case insensitive in HTTP, method names are not. */
	bool HasHeaderToken(const FString& HeaderValue, const TCHAR* Token, ESearchCase::Type SearchCase)
	{
		return FHttpTestClient::ParseHeaderTokens(HeaderValue).ContainsByPredicate([Token, SearchCase](const FString& Candidate) { return Candidate.Equals(Token, SearchCase); });
	}
}

/**
 * QMetry UE-TC-25317 (MCP Server (UE) -- Client connect), UE-415073.
 * An external MCP client connects to the editor's own MCP server on localhost over HTTP, completes the initialize handshake and lists the
 * tool search meta-tools, with no connection, CORS or protocol version errors. The AI agent prompt step of the manual case stays manual.
 *
 * Callbacks use the client their case created (captured by value), never the Client member: an answer that arrives after a latent timeout
 * must not reach the next case's client. LatentAfterEach also closes the client, so such late answers are dropped.
 */
BEGIN_DEFINE_SPEC(FModelContextProtocolClientConnectTests, "AIAssistant.ModelContextProtocol.Editor.ClientConnect", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
	/** The editor server's endpoint with "localhost" as the host, the way clients are configured (e.g. http://localhost:8000/mcp). */
	FString LocalhostUrl;

	/** The client of the running case, kept so LatentAfterEach can close it and delete its session. */
	TSharedPtr<UE::ModelContextProtocol::Tests::FHttpTestClient> Client;

	/** Creates the client for this case. Origin is empty for a native client. */
	TSharedRef<UE::ModelContextProtocol::Tests::FHttpTestClient> MakeClient(const FString& Origin)
	{
		TSharedRef<UE::ModelContextProtocol::Tests::FHttpTestClient> NewClient = MakeShared<UE::ModelContextProtocol::Tests::FHttpTestClient>(LocalhostUrl);
		NewClient->SetOrigin(Origin);
		Client = NewClient;
		return NewClient;
	}

	/** Checks that a browser may read Response: the server echoes the client's Origin, byte for byte, in Access-Control-Allow-Origin. */
	void TestCorsGrant(const TCHAR* What, const UE::ModelContextProtocol::Tests::FHttpTestResponse& Response, const FString& Origin)
	{
		TestEqualSensitive(FString::Printf(TEXT("%s: Access-Control-Allow-Origin"), What), Response.GetHeader(TEXT("Access-Control-Allow-Origin")), Origin);
	}

	/** Runs initialize and notifications/initialized on CaseClient, checking each step, then calls Next. Done is executed when a step fails. */
	void InitializeSession(const TSharedRef<UE::ModelContextProtocol::Tests::FHttpTestClient>& CaseClient, const FString& ProtocolVersion, const FDoneDelegate& Done, TFunction<void()> Next)
	{
		using namespace UE::ModelContextProtocol::Tests;

		CaseClient->Initialize(ProtocolVersion, [this, CaseClient, Done, Next = MoveTemp(Next)](const FHttpTestResponse& InitializeResponse)
		{
			if (!TestTrue(FString::Printf(TEXT("initialize reached the MCP server at %s (%s)"), *CaseClient->GetUrl(), *InitializeResponse.Describe()), InitializeResponse.bConnected)
				|| !TestEqual(FString::Printf(TEXT("initialize HTTP status (%s)"), *InitializeResponse.Describe()), InitializeResponse.Code, 200)
				|| !TestTrue(FString::Printf(TEXT("initialize returned a result (%s)"), *InitializeResponse.Describe()), InitializeResponse.GetResult().IsValid()))
			{
				Done.Execute();
				return;
			}
			if (!CaseClient->GetOrigin().IsEmpty())
			{
				TestCorsGrant(TEXT("initialize"), InitializeResponse, CaseClient->GetOrigin());
				// A browser only lets the page read Mcp-Session-Id when the server exposes it.
				const FString ExposedHeaders = InitializeResponse.GetHeader(TEXT("Access-Control-Expose-Headers"));
				TestTrue(FString::Printf(TEXT("initialize: Access-Control-Expose-Headers '%s' exposes Mcp-Session-Id"), *ExposedHeaders),
					ClientConnect::HasHeaderToken(ExposedHeaders, TEXT("Mcp-Session-Id"), ESearchCase::IgnoreCase));
			}
			CaseClient->SendInitializedNotification([this, CaseClient, Done, Next](const FHttpTestResponse& NotificationResponse)
			{
				// Streamable HTTP answers an accepted notification with 202 Accepted and no body.
				if (!TestEqual(FString::Printf(TEXT("notifications/initialized HTTP status (%s)"), *NotificationResponse.Describe()), NotificationResponse.Code, 202))
				{
					Done.Execute();
					return;
				}
				if (!CaseClient->GetOrigin().IsEmpty())
				{
					TestCorsGrant(TEXT("notifications/initialized"), NotificationResponse, CaseClient->GetOrigin());
				}
				Next();
			});
		});
	}

	/** Checks that a tools/list response lists exactly the 4 meta-tools on one page, each with a description and an object input schema. */
	void TestMetaToolsList(const UE::ModelContextProtocol::Tests::FHttpTestResponse& Response)
	{
		using namespace UE::ModelContextProtocol::Tests;

		const TSharedPtr<FJsonObject> Result = Response.GetResult();
		if (!TestEqual(FString::Printf(TEXT("tools/list HTTP status (%s)"), *Response.Describe()), Response.Code, 200)
			|| !TestTrue(FString::Printf(TEXT("tools/list returned a result (%s)"), *Response.Describe()), Result.IsValid()))
		{
			return;
		}

		// "Exactly 4" is only meaningful when the whole list came back. Pagination is off by default (ModelContextProtocol.PaginationPageSize = 0).
		TestFalse(TEXT("tools/list returned the whole list on one page (no nextCursor)"), Result->HasField(TEXT("nextCursor")));

		const TArray<FString> Names = FHttpTestClient::GetToolNames(*Result);
		// With tool search off the server lists every toolset tool (thousands), so the message names only the first few.
		constexpr int32 MaxNamesInMessage = 10;
		FString Listed = FString::Join(TArrayView<const FString>(Names).Left(MaxNamesInMessage), TEXT(", "));
		if (Names.Num() > MaxNamesInMessage)
		{
			Listed += FString::Printf(TEXT(", ... %d more"), Names.Num() - MaxNamesInMessage);
		}
		TestEqual(FString::Printf(TEXT("Number of tools in tools/list (%s)"), *Listed), Names.Num(), UE_ARRAY_COUNT(UE::ModelContextProtocol::Tests::ClientConnect::MetaToolNames));

		for (const TCHAR* MetaToolName : UE::ModelContextProtocol::Tests::ClientConnect::MetaToolNames)
		{
			const TSharedPtr<FJsonObject> Tool = FHttpTestClient::FindTool(*Result, MetaToolName);
			if (!TestTrue(FString::Printf(TEXT("tools/list has %s"), MetaToolName), Tool.IsValid()))
			{
				continue;
			}
			FString ToolDescription;
			TestTrue(FString::Printf(TEXT("%s has a description"), MetaToolName), Tool->TryGetStringField(TEXT("description"), ToolDescription) && !ToolDescription.IsEmpty());

			const TSharedPtr<FJsonObject>* InputSchema = nullptr;
			FString SchemaType;
			TestTrue(FString::Printf(TEXT("%s has an object inputSchema"), MetaToolName),
				Tool->TryGetObjectField(TEXT("inputSchema"), InputSchema) && (*InputSchema)->TryGetStringField(TEXT("type"), SchemaType) && SchemaType.Equals(TEXT("object"), ESearchCase::CaseSensitive));
		}
	}
END_DEFINE_SPEC(FModelContextProtocolClientConnectTests)

void FModelContextProtocolClientConnectTests::Define()
{
	using namespace UE::ModelContextProtocol::Tests;

	BeforeEach([this]()
	{
		LocalhostUrl.Reset();
		Client.Reset();

		IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
		FModelContextProtocolServer* Server = Module ? Module->GetServer() : nullptr;
		if (!Server || !Server->IsRunning())
		{
			AddError(TEXT("The editor's MCP server is not running. It starts at editor launch when Auto Start Server is on (see AIAssistant.ModelContextProtocol.Editor.ServerAutoStart), unless a test that ran earlier stopped it."));
			return;
		}
		LocalhostUrl = FString::Printf(TEXT("http://localhost:%u%s"), Server->GetPort(), *Server->GetUrlPath());
	});

	LatentAfterEach([this](const FDoneDelegate& Done)
	{
		if (!Client.IsValid())
		{
			Done.Execute();
			return;
		}
		// Close first so an answer still in flight for this case (e.g. after a latent timeout) is dropped, then delete the session.
		const TSharedRef<FHttpTestClient> CaseClient = Client.ToSharedRef();
		Client.Reset();
		CaseClient->Close();
		CaseClient->DeleteSession([CaseClient, Done]()
		{
			Done.Execute();
		});
	});

	Describe("a native client on localhost, like Claude Code (no Origin header)", [this]()
	{
		LatentIt("should complete the initialize handshake", [this](const FDoneDelegate& Done)
		{
			if (LocalhostUrl.IsEmpty())
			{
				Done.Execute();
				return;
			}
			const TSharedRef<FHttpTestClient> CaseClient = MakeClient(FString());
			CaseClient->Initialize(UE::ModelContextProtocol::ProtocolVersion, [this, CaseClient, Done](const FHttpTestResponse& Response)
			{
				const TSharedPtr<FJsonObject> Result = Response.GetResult();
				if (!TestTrue(FString::Printf(TEXT("initialize reached the MCP server at %s (%s)"), *CaseClient->GetUrl(), *Response.Describe()), Response.bConnected)
					|| !TestEqual(FString::Printf(TEXT("initialize HTTP status (%s)"), *Response.Describe()), Response.Code, 200)
					|| !TestTrue(FString::Printf(TEXT("initialize returned a result (%s)"), *Response.Describe()), Result.IsValid()))
				{
					Done.Execute();
					return;
				}

				TestFalse(TEXT("initialize returned an Mcp-Session-Id header"), CaseClient->GetSessionId().IsEmpty());
				TestTrue(FString::Printf(TEXT("Negotiated protocol version '%s' is the requested '%s'"), *CaseClient->GetNegotiatedProtocolVersion(), UE::ModelContextProtocol::ProtocolVersion),
					CaseClient->GetNegotiatedProtocolVersion().Equals(UE::ModelContextProtocol::ProtocolVersion, ESearchCase::CaseSensitive));

				const TSharedPtr<FJsonObject>* ServerInfo = nullptr;
				FString ServerName;
				if (TestTrue(TEXT("initialize result has serverInfo"), Result->TryGetObjectField(TEXT("serverInfo"), ServerInfo)))
				{
					(*ServerInfo)->TryGetStringField(TEXT("name"), ServerName);
					TestTrue(FString::Printf(TEXT("serverInfo name '%s' is '%s'"), *ServerName, UE::ModelContextProtocol::DefaultServerName), ServerName.Equals(UE::ModelContextProtocol::DefaultServerName, ESearchCase::CaseSensitive));
				}

				const TSharedPtr<FJsonObject>* Capabilities = nullptr;
				TestTrue(TEXT("initialize result advertises the tools capability"), Result->TryGetObjectField(TEXT("capabilities"), Capabilities) && (*Capabilities)->HasTypedField<EJson::Object>(TEXT("tools")));

				CaseClient->SendInitializedNotification([this, Done](const FHttpTestResponse& NotificationResponse)
				{
					// Streamable HTTP answers an accepted notification with 202 Accepted and no body. This is the last step, so Done follows either way.
					TestEqual(FString::Printf(TEXT("notifications/initialized HTTP status (%s)"), *NotificationResponse.Describe()), NotificationResponse.Code, 202);
					Done.Execute();
				});
			});
		});

		LatentIt("should list exactly the 4 tool search meta-tools in tools/list, each with a description and an input schema", [this](const FDoneDelegate& Done)
		{
			if (LocalhostUrl.IsEmpty())
			{
				Done.Execute();
				return;
			}
			const TSharedRef<FHttpTestClient> CaseClient = MakeClient(FString());
			InitializeSession(CaseClient, UE::ModelContextProtocol::ProtocolVersion, Done, [this, CaseClient, Done]()
			{
				CaseClient->SendRequest(TEXT("tools/list"), nullptr, [this, Done](const FHttpTestResponse& Response)
				{
					TestMetaToolsList(Response);
					Done.Execute();
				});
			});
		});

		LatentIt("should agree to an earlier protocol version the client asks for and accept it on later requests", [this](const FDoneDelegate& Done)
		{
			if (LocalhostUrl.IsEmpty())
			{
				Done.Execute();
				return;
			}
			const TSharedRef<FHttpTestClient> CaseClient = MakeClient(FString());
			InitializeSession(CaseClient, UE::ModelContextProtocol::Tests::ClientConnect::EarlierProtocolVersion, Done, [this, CaseClient, Done]()
			{
				TestTrue(FString::Printf(TEXT("Negotiated protocol version '%s' is the requested '%s'"), *CaseClient->GetNegotiatedProtocolVersion(), UE::ModelContextProtocol::Tests::ClientConnect::EarlierProtocolVersion),
					CaseClient->GetNegotiatedProtocolVersion().Equals(UE::ModelContextProtocol::Tests::ClientConnect::EarlierProtocolVersion, ESearchCase::CaseSensitive));

				// The client now sends MCP-Protocol-Version with the negotiated version. A mismatch would be rejected with HTTP 400.
				CaseClient->SendRequest(TEXT("tools/list"), nullptr, [this, Done](const FHttpTestResponse& Response)
				{
					TestMetaToolsList(Response);
					Done.Execute();
				});
			});
		});
	});

	Describe("a browser-based client on localhost, like the MCP Inspector (Origin header)", [this]()
	{
		LatentIt("should pass the CORS preflight for a POST with the MCP headers", [this](const FDoneDelegate& Done)
		{
			if (LocalhostUrl.IsEmpty())
			{
				Done.Execute();
				return;
			}
			const TSharedRef<FHttpTestClient> CaseClient = MakeClient(UE::ModelContextProtocol::Tests::ClientConnect::BrowserClientOrigin);
			// The headers a browser asks to send with an MCP POST: application/json is not a CORS-safelisted Content-Type, so it must be granted too.
			CaseClient->SendPreflight(TEXT("POST"), TEXT("content-type, mcp-session-id, mcp-protocol-version"), [this, CaseClient, Done](const FHttpTestResponse& Response)
			{
				if (TestTrue(FString::Printf(TEXT("The preflight reached the MCP server at %s (%s)"), *CaseClient->GetUrl(), *Response.Describe()), Response.bConnected)
					&& TestEqual(FString::Printf(TEXT("Preflight HTTP status (%s)"), *Response.Describe()), Response.Code, 200))
				{
					TestCorsGrant(TEXT("Preflight"), Response, CaseClient->GetOrigin());
					const FString AllowedMethods = Response.GetHeader(TEXT("Access-Control-Allow-Methods"));
					TestTrue(FString::Printf(TEXT("Access-Control-Allow-Methods '%s' allows POST"), *AllowedMethods), ClientConnect::HasHeaderToken(AllowedMethods, TEXT("POST"), ESearchCase::CaseSensitive));
					const FString AllowedHeaders = Response.GetHeader(TEXT("Access-Control-Allow-Headers"));
					for (const TCHAR* RequestedHeader : { TEXT("Content-Type"), TEXT("Mcp-Session-Id"), TEXT("Mcp-Protocol-Version") })
					{
						TestTrue(FString::Printf(TEXT("Access-Control-Allow-Headers '%s' allows %s"), *AllowedHeaders, RequestedHeader), ClientConnect::HasHeaderToken(AllowedHeaders, RequestedHeader, ESearchCase::IgnoreCase));
					}
				}
				Done.Execute();
			});
		});

		LatentIt("should complete the handshake and list the meta-tools with CORS headers a browser accepts", [this](const FDoneDelegate& Done)
		{
			if (LocalhostUrl.IsEmpty())
			{
				Done.Execute();
				return;
			}
			const TSharedRef<FHttpTestClient> CaseClient = MakeClient(UE::ModelContextProtocol::Tests::ClientConnect::BrowserClientOrigin);
			// With an Origin set, InitializeSession also checks the CORS grant and the exposed Mcp-Session-Id on each handshake response.
			InitializeSession(CaseClient, UE::ModelContextProtocol::ProtocolVersion, Done, [this, CaseClient, Done]()
			{
				CaseClient->SendRequest(TEXT("tools/list"), nullptr, [this, CaseClient, Done](const FHttpTestResponse& Response)
				{
					TestMetaToolsList(Response);
					TestCorsGrant(TEXT("tools/list"), Response, CaseClient->GetOrigin());
					Done.Execute();
				});
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
