// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocolHttpTestClient.h"
#include "ModelContextProtocolLaunchState.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolToolSearch.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ModelContextProtocol::Tests::ServerAutoStart
{
	/** A toolset that the editor toolset plugins always register. Its presence shows that real toolsets reached the server, not only test mocks. */
	const TCHAR* const CoreToolsetName = TEXT("EditorToolset.ActorToolset");
}

BEGIN_DEFINE_SPEC(FModelContextProtocolServerAutoStartTests, "AIAssistant.ModelContextProtocol.Editor.ServerAutoStart", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
	/** The client of the running case, kept so LatentAfterEach can close it and delete its session. Callbacks use the client their case created instead. */
	TSharedPtr<UE::ModelContextProtocol::Tests::FHttpTestClient> Client;

	/** Runs initialize and notifications/initialized on CaseClient the way an MCP client does, then calls Next. Done is executed on failure. */
	void InitializeSession(const TSharedRef<UE::ModelContextProtocol::Tests::FHttpTestClient>& CaseClient, const FDoneDelegate& Done, TFunction<void()> Next)
	{
		using namespace UE::ModelContextProtocol::Tests;

		CaseClient->Initialize(UE::ModelContextProtocol::ProtocolVersion, [this, CaseClient, Done, Next = MoveTemp(Next)](const FHttpTestResponse& InitializeResponse)
		{
			if (InitializeResponse.Code != 200 || !InitializeResponse.GetResult().IsValid())
			{
				AddError(FString::Printf(TEXT("initialize: expected HTTP 200 with a JSON-RPC result from the MCP server at %s, got %s"), *CaseClient->GetUrl(), *InitializeResponse.Describe()));
				Done.Execute();
				return;
			}
			CaseClient->SendInitializedNotification([this, Done, Next](const FHttpTestResponse& NotificationResponse)
			{
				// Streamable HTTP answers an accepted notification with 202 Accepted and no body.
				if (NotificationResponse.Code != 202)
				{
					AddError(FString::Printf(TEXT("notifications/initialized: expected HTTP 202, got %s"), *NotificationResponse.Describe()));
					Done.Execute();
					return;
				}
				Next();
			});
		});
	}
END_DEFINE_SPEC(FModelContextProtocolServerAutoStartTests)

void FModelContextProtocolServerAutoStartTests::Define()
{
	using namespace UE::ModelContextProtocol::Tests;

	Describe("at editor launch", [this]()
	{
		BeforeEach([this]()
		{
			if (!GetLaunchState().bRecorded)
			{
				AddError(TEXT("The editor launch state was not recorded: ModelContextProtocolEditorTests loaded after engine initialization, so these checks need a fresh editor launch."));
			}
		});

		It("should have auto-start enabled by the Auto Start Server setting or -ModelContextProtocolStartServer", [this]()
		{
			const FLaunchState& State = GetLaunchState();
			if (!State.bRecorded)
			{
				return;
			}
			TestTrue(TEXT("Auto-start requested at launch (setup: turn on Auto Start Server in the Model Context Protocol settings)"), State.bAutoStartRequested);
		});

		It("should have started the server on the configured port and URL path", [this]()
		{
			const FLaunchState& State = GetLaunchState();
			if (!State.bRecorded || !State.bAutoStartRequested)
			{
				return;
			}
			if (!TestTrue(FString::Printf(TEXT("Server listening at launch (configured port %u, URL path '%s'; %d MCP errors logged at launch)"),
				State.ConfiguredPort, *State.ConfiguredUrlPath, State.Errors.Num()), State.bServerRunning))
			{
				return;
			}
			TestEqual(TEXT("Port at launch"), State.Port, State.ConfiguredPort);
			TestTrue(FString::Printf(TEXT("URL path at launch '%s' matches the configured '%s' (case sensitive)"), *State.UrlPath, *State.ConfiguredUrlPath),
				State.UrlPath.Equals(State.ConfiguredUrlPath, ESearchCase::CaseSensitive));
		});

		It("should not log start, bind or URL path errors", [this]()
		{
			const FLaunchState& State = GetLaunchState();
			if (!State.bRecorded)
			{
				return;
			}
			for (const FString& Error : State.Errors)
			{
				AddError(FString::Printf(TEXT("LogModelContextProtocol error at launch: %s"), *Error));
			}
		});
	});

	Describe("a client connecting to the running server", [this]()
	{
		BeforeEach([this]()
		{
			Client.Reset();

			IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
			FModelContextProtocolServer* Server = Module ? Module->GetServer() : nullptr;
			if (!Server || !Server->IsRunning())
			{
				AddError(TEXT("The editor's MCP server is not running. Either it did not auto-start (see the 'at editor launch' cases) or a test that ran earlier stopped it."));
				return;
			}
			Client = MakeShared<FHttpTestClient>(Server->GetUrl());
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

		LatentIt("should list exactly the 4 tool search meta-tools in tools/list", [this](const FDoneDelegate& Done)
		{
			if (!Client.IsValid())
			{
				Done.Execute();
				return;
			}
			const TSharedRef<FHttpTestClient> CaseClient = Client.ToSharedRef();
			InitializeSession(CaseClient, Done, [this, CaseClient, Done]()
			{
				CaseClient->SendRequest(TEXT("tools/list"), nullptr, [this, Done](const FHttpTestResponse& Response)
				{
					if (const TSharedPtr<FJsonObject> Result = Response.GetResult())
					{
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
						TestEqual(FString::Printf(TEXT("Number of tools in tools/list (%s)"), *Listed), Names.Num(), 4);
						TestTrue(TEXT("tools/list has list_toolsets"), FHttpTestClient::ContainsCaseSensitive(Names, UE::ModelContextProtocol::ListToolsetsName));
						TestTrue(TEXT("tools/list has describe_toolsets"), FHttpTestClient::ContainsCaseSensitive(Names, UE::ModelContextProtocol::DescribeToolsetsName));
						TestTrue(TEXT("tools/list has describe_tools"), FHttpTestClient::ContainsCaseSensitive(Names, UE::ModelContextProtocol::DescribeToolsName));
						TestTrue(TEXT("tools/list has call_tool"), FHttpTestClient::ContainsCaseSensitive(Names, UE::ModelContextProtocol::CallToolName));
					}
					else
					{
						AddError(FString::Printf(TEXT("tools/list: no JSON-RPC result (%s)"), *Response.Describe()));
					}
					Done.Execute();
				});
			});
		});

		LatentIt("should list the registered toolsets, including a core editor toolset, in list_toolsets", [this](const FDoneDelegate& Done)
		{
			if (!Client.IsValid())
			{
				Done.Execute();
				return;
			}
			const TSharedRef<FHttpTestClient> CaseClient = Client.ToSharedRef();
			InitializeSession(CaseClient, Done, [this, CaseClient, Done]()
			{
				CaseClient->CallTool(UE::ModelContextProtocol::ListToolsetsName, nullptr, [this, Done](const FHttpTestResponse& Response)
				{
					if (const TSharedPtr<FJsonObject> Result = Response.GetResult())
					{
						bool bIsError = false;
						const FString CatalogText = FHttpTestClient::GetToolResultText(*Result, bIsError);
						if (TestFalse(FString::Printf(TEXT("list_toolsets succeeded (%s)"), *CatalogText.Left(512)), bIsError))
						{
							const TArray<FString> Toolsets = FHttpTestClient::ParseToolsetCatalog(CatalogText);
							AddInfo(FString::Printf(TEXT("list_toolsets returned %d toolsets."), Toolsets.Num()));
							TestTrue(TEXT("list_toolsets returns at least one toolset"), Toolsets.Num() > 0);
							TestTrue(FString::Printf(TEXT("list_toolsets includes %s"), ServerAutoStart::CoreToolsetName), FHttpTestClient::ContainsCaseSensitive(Toolsets, ServerAutoStart::CoreToolsetName));
						}
					}
					else
					{
						AddError(FString::Printf(TEXT("tools/call list_toolsets: no JSON-RPC result (%s)"), *Response.Describe()));
					}
					Done.Execute();
				});
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
