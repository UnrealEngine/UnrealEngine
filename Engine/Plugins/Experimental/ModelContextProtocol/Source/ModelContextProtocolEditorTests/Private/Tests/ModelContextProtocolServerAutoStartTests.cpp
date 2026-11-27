// Copyright Epic Games, Inc. All Rights Reserved.

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocolLaunchState.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolTestUtilities.h"
#include "ModelContextProtocolToolSearch.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ModelContextProtocol::Tests::ServerAutoStart
{
	/** A toolset that the editor toolset plugins always register. Its presence shows that real toolsets reached the server, not only test mocks. */
	const TCHAR* const CoreToolsetName = TEXT("EditorToolset.ActorToolset");

	/** list_toolsets returns one "- <name>[: <description>]" line per toolset. */
	TArray<FString> ParseToolsetCatalog(const FString& CatalogText)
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

	/** Tool, toolset and URL path names are case sensitive, but FString == and TArray<FString>::Contains ignore case. */
	bool ContainsCaseSensitive(const TArray<FString>& Names, const TCHAR* Name)
	{
		return Names.ContainsByPredicate([Name](const FString& Candidate) { return Candidate.Equals(Name, ESearchCase::CaseSensitive); });
	}
}

BEGIN_DEFINE_SPEC(FModelContextProtocolServerAutoStartTests, "AIAssistant.ModelContextProtocol.Editor.ServerAutoStart", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
	FString Url;
	FString SessionId;

	void SendJsonRpcRequest(const TSharedRef<FJsonObject>& JsonRpcBody, const TFunction<void(FHttpResponsePtr, bool)>& OnComplete)
	{
		TSharedRef<IHttpRequest> HttpRequest = FHttpModule::Get().CreateRequest();
		HttpRequest->SetURL(Url);
		HttpRequest->SetVerb(TEXT("POST"));
		HttpRequest->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		HttpRequest->SetHeader(TEXT("Accept"), TEXT("application/json, text/event-stream"));
		if (!SessionId.IsEmpty())
		{
			HttpRequest->SetHeader(TEXT("Mcp-Session-Id"), SessionId);
		}
		HttpRequest->SetContentAsString(UE::ModelContextProtocol::Tests::JsonObjectToString(JsonRpcBody));
		HttpRequest->OnProcessRequestComplete().BindLambda([OnComplete](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			OnComplete(Response, bConnectedSuccessfully);
		});
		HttpRequest->ProcessRequest();
	}

	/** Returns the JSON-RPC "result" object of a response, or null after reporting why it is missing. */
	TSharedPtr<FJsonObject> GetResult(const TCHAR* What, FHttpResponsePtr Response, bool bConnected)
	{
		if (!bConnected || !Response.IsValid())
		{
			AddError(FString::Printf(TEXT("%s: no HTTP response from the MCP server at %s."), What, *Url));
			return nullptr;
		}
		TSharedPtr<FJsonObject> JsonResponse = UE::ModelContextProtocol::Tests::ParseJsonRpcResponse(Response);
		const TSharedPtr<FJsonObject>* Result = nullptr;
		if (!JsonResponse.IsValid() || !JsonResponse->TryGetObjectField(TEXT("result"), Result))
		{
			AddError(FString::Printf(TEXT("%s: HTTP %d without a JSON-RPC result: %s"), What, Response->GetResponseCode(), *Response->GetContentAsString().Left(512)));
			return nullptr;
		}
		return *Result;
	}

	/** Runs initialize and notifications/initialized the way an MCP client does, then calls Next. Done is executed on failure. */
	void InitializeSession(const FDoneDelegate& Done, TFunction<void()> Next)
	{
		using namespace UE::ModelContextProtocol::Tests;

		TSharedRef<FJsonObject> ClientInfo = MakeShared<FJsonObject>();
		ClientInfo->SetStringField(TEXT("name"), TEXT("QA_ServerAutoStartSpec"));
		ClientInfo->SetStringField(TEXT("version"), TEXT("1.0"));
		TSharedRef<FJsonObject> InitParams = MakeShared<FJsonObject>();
		InitParams->SetStringField(TEXT("protocolVersion"), UE::ModelContextProtocol::ProtocolVersion);
		InitParams->SetObjectField(TEXT("clientInfo"), ClientInfo);
		InitParams->SetObjectField(TEXT("capabilities"), MakeShared<FJsonObject>());

		SendJsonRpcRequest(MakeJsonRpcRequest(TEXT("initialize"), MakeShared<FJsonValueNumber>(1), InitParams),
			[this, Done, Next = MoveTemp(Next)](FHttpResponsePtr Response, bool bConnected)
		{
			// Keep the session id even when initialize fails, so LatentAfterEach can still delete a session the server created.
			if (Response.IsValid())
			{
				SessionId = Response->GetHeader(TEXT("Mcp-Session-Id"));
			}
			if (!GetResult(TEXT("initialize"), Response, bConnected))
			{
				Done.Execute();
				return;
			}
			SendJsonRpcRequest(MakeJsonRpcNotification(TEXT("notifications/initialized")), [this, Done, Next](FHttpResponsePtr NotificationResponse, bool bNotificationConnected)
			{
				// Streamable HTTP answers an accepted notification with 202 Accepted and no body.
				if (!bNotificationConnected || !NotificationResponse.IsValid())
				{
					AddError(FString::Printf(TEXT("notifications/initialized: no HTTP response from the MCP server at %s."), *Url));
					Done.Execute();
					return;
				}
				if (NotificationResponse->GetResponseCode() != EHttpResponseCodes::Accepted)
				{
					AddError(FString::Printf(TEXT("notifications/initialized: expected HTTP 202, got HTTP %d: %s"), NotificationResponse->GetResponseCode(), *NotificationResponse->GetContentAsString().Left(512)));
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
			Url.Reset();
			SessionId.Reset();

			IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
			FModelContextProtocolServer* Server = Module ? Module->GetServer() : nullptr;
			if (!Server || !Server->IsRunning())
			{
				AddError(TEXT("The editor's MCP server is not running. Either it did not auto-start (see the 'at editor launch' cases) or a test that ran earlier stopped it."));
				return;
			}
			Url = Server->GetUrl();
		});

		LatentAfterEach([this](const FDoneDelegate& Done)
		{
			if (Url.IsEmpty() || SessionId.IsEmpty())
			{
				Done.Execute();
				return;
			}
			TSharedRef<IHttpRequest> DeleteRequest = FHttpModule::Get().CreateRequest();
			DeleteRequest->SetURL(Url);
			DeleteRequest->SetVerb(TEXT("DELETE"));
			DeleteRequest->SetHeader(TEXT("Mcp-Session-Id"), SessionId);
			DeleteRequest->OnProcessRequestComplete().BindLambda([this, Done](FHttpRequestPtr, FHttpResponsePtr, bool)
			{
				SessionId.Reset();
				Done.Execute();
			});
			DeleteRequest->ProcessRequest();
		});

		LatentIt("should list exactly the 4 tool search meta-tools in tools/list", [this](const FDoneDelegate& Done)
		{
			if (Url.IsEmpty())
			{
				Done.Execute();
				return;
			}
			InitializeSession(Done, [this, Done]()
			{
				SendJsonRpcRequest(MakeJsonRpcRequest(TEXT("tools/list"), MakeShared<FJsonValueNumber>(2)), [this, Done](FHttpResponsePtr Response, bool bConnected)
				{
					if (TSharedPtr<FJsonObject> Result = GetResult(TEXT("tools/list"), Response, bConnected))
					{
						TArray<FString> Names;
						const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
						if (Result->TryGetArrayField(TEXT("tools"), Tools))
						{
							for (const TSharedPtr<FJsonValue>& Tool : *Tools)
							{
								const TSharedPtr<FJsonObject>* ToolObject = nullptr;
								FString Name;
								if (Tool->TryGetObject(ToolObject) && (*ToolObject)->TryGetStringField(TEXT("name"), Name))
								{
									Names.Add(Name);
								}
							}
						}
						Names.Sort();
						// With tool search off the server lists every toolset tool (thousands), so the message names only the first few.
						constexpr int32 MaxNamesInMessage = 10;
						FString Listed = FString::Join(TArrayView<const FString>(Names).Left(MaxNamesInMessage), TEXT(", "));
						if (Names.Num() > MaxNamesInMessage)
						{
							Listed += FString::Printf(TEXT(", ... %d more"), Names.Num() - MaxNamesInMessage);
						}
						TestEqual(FString::Printf(TEXT("Number of tools in tools/list (%s)"), *Listed), Names.Num(), 4);
						TestTrue(TEXT("tools/list has list_toolsets"), ServerAutoStart::ContainsCaseSensitive(Names, UE::ModelContextProtocol::ListToolsetsName));
						TestTrue(TEXT("tools/list has describe_toolsets"), ServerAutoStart::ContainsCaseSensitive(Names, UE::ModelContextProtocol::DescribeToolsetsName));
						TestTrue(TEXT("tools/list has describe_tools"), ServerAutoStart::ContainsCaseSensitive(Names, UE::ModelContextProtocol::DescribeToolsName));
						TestTrue(TEXT("tools/list has call_tool"), ServerAutoStart::ContainsCaseSensitive(Names, UE::ModelContextProtocol::CallToolName));
					}
					Done.Execute();
				});
			});
		});

		LatentIt("should list the registered toolsets, including a core editor toolset, in list_toolsets", [this](const FDoneDelegate& Done)
		{
			if (Url.IsEmpty())
			{
				Done.Execute();
				return;
			}
			InitializeSession(Done, [this, Done]()
			{
				TSharedRef<FJsonObject> CallParams = MakeShared<FJsonObject>();
				CallParams->SetStringField(TEXT("name"), UE::ModelContextProtocol::ListToolsetsName);
				CallParams->SetObjectField(TEXT("arguments"), MakeShared<FJsonObject>());
				SendJsonRpcRequest(MakeJsonRpcRequest(TEXT("tools/call"), MakeShared<FJsonValueNumber>(3), CallParams), [this, Done](FHttpResponsePtr Response, bool bConnected)
				{
					if (TSharedPtr<FJsonObject> Result = GetResult(TEXT("tools/call list_toolsets"), Response, bConnected))
					{
						bool bIsError = false;
						Result->TryGetBoolField(TEXT("isError"), bIsError);

						FString CatalogText;
						const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
						if (Result->TryGetArrayField(TEXT("content"), Content))
						{
							for (const TSharedPtr<FJsonValue>& Item : *Content)
							{
								const TSharedPtr<FJsonObject>* ItemObject = nullptr;
								FString Text;
								if (Item->TryGetObject(ItemObject) && (*ItemObject)->TryGetStringField(TEXT("text"), Text))
								{
									CatalogText += Text;
								}
							}
						}

						if (TestFalse(FString::Printf(TEXT("list_toolsets succeeded (%s)"), *CatalogText.Left(512)), bIsError))
						{
							const TArray<FString> Toolsets = ServerAutoStart::ParseToolsetCatalog(CatalogText);
							AddInfo(FString::Printf(TEXT("list_toolsets returned %d toolsets."), Toolsets.Num()));
							TestTrue(TEXT("list_toolsets returns at least one toolset"), Toolsets.Num() > 0);
							TestTrue(FString::Printf(TEXT("list_toolsets includes %s"), ServerAutoStart::CoreToolsetName), ServerAutoStart::ContainsCaseSensitive(Toolsets, ServerAutoStart::CoreToolsetName));
						}
					}
					Done.Execute();
				});
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
