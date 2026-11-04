// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantHostServices.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "IModelContextProtocolModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSettings.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "AIAssistantStagingBackend.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace AIAssistantHostServicesTest
{
	// Return the only server in an ACP server array, or null for any other shape.
	TSharedPtr<FJsonObject> ParseOnlyMcpServer(const TOptional<FString>& RawJson)
	{
		TArray<TSharedPtr<FJsonValue>> Servers;
		const TSharedPtr<FJsonObject>* Server = nullptr;
		if (!RawJson.IsSet()
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RawJson.GetValue()), Servers)
			|| Servers.Num() != 1
			|| !Servers[0]->TryGetObject(Server))
		{
			return nullptr;
		}
		return *Server;
	}

	// Let a test stop or start the MCP server and change its settings, then put both back.
	class FScopedMcpServerState
	{
	public:
		explicit FScopedMcpServerState(IModelContextProtocolModule& InModule) :
			Module(InModule),
			Settings(*GetMutableDefault<UModelContextProtocolSettings>()),
			OriginalPort(Settings.ServerPortNumber),
			OriginalUrlPath(Settings.ServerUrlPath)
		{
			if (const FModelContextProtocolServer* Server = Module.GetServer(); Server != nullptr && Server->IsRunning())
			{
				RunningPort = Server->GetPort();
				RunningUrlPath = Server->GetUrlPath();
			}
		}

		~FScopedMcpServerState()
		{
			Module.StopServer();
			Settings.ServerPortNumber = OriginalPort;
			Settings.ServerUrlPath = OriginalUrlPath;
			if (RunningPort.IsSet())
			{
				Module.StartServer(RunningPort.GetValue(), RunningUrlPath);
			}
		}

		IModelContextProtocolModule& Module;
		UModelContextProtocolSettings& Settings;

	private:
		uint32 OriginalPort;
		FString OriginalUrlPath;
		TOptional<uint32> RunningPort;
		FString RunningUrlPath;
	};
}

BEGIN_DEFINE_SPEC(FAIAssistantHostServicesTest, "AIAssistant.Assistant.HostServices", AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantHostServicesTest)

void FAIAssistantHostServicesTest::Define()
{
	using namespace UE::AIAssistant;

	It(TEXT("does not create a staging backend without a staging option"), [this]
	{
		FWebHostServices HostServices = CreateEditorWebApplicationHostServices();
		TestFalse(TEXT("StagingBackendAbsent"), HostServices.CreateStagingBackend(FString()).IsValid());
	});

	It(TEXT("creates the sandbox backend"), [this]
	{
		FWebHostServices HostServices = CreateEditorWebApplicationHostServices();
		TSharedPtr<IAgentStagingBackend> Backend = HostServices.CreateStagingBackend(TEXT(R"json({"EnableSandbox": true})json"));
		if (TestTrue(TEXT("StagingBackendCreated"), Backend.IsValid()))
		{
			TestEqual(TEXT("BackendName"), Backend->GetBackendName(), FName(TEXT("Sandbox")));
		}
	});

	It(TEXT("creates the agent undo backend"), [this]
	{
		FWebHostServices HostServices = CreateEditorWebApplicationHostServices();
		TSharedPtr<IAgentStagingBackend> Backend = HostServices.CreateStagingBackend(TEXT(R"json({"EnableAgentUndoQueue": true})json"));
		if (TestTrue(TEXT("StagingBackendCreated"), Backend.IsValid()))
		{
			TestEqual(TEXT("BackendName"), Backend->GetBackendName(), FName(TEXT("AgentUndo")));
		}
	});

	It(TEXT("wraps the sandbox backend with the agent undo backend"), [this]
	{
		FWebHostServices HostServices = CreateEditorWebApplicationHostServices();
		TSharedPtr<IAgentStagingBackend> Backend = HostServices.CreateStagingBackend(TEXT(R"json({"EnableSandbox": true, "EnableAgentUndoQueue": true})json"));
		if (TestTrue(TEXT("StagingBackendCreated"), Backend.IsValid()))
		{
			TestEqual(TEXT("BackendName"), Backend->GetBackendName(), FName(TEXT("AgentUndo")));
		}
	});

	Describe(TEXT("RevealAsset"), [this]
	{
		It(TEXT("rejects a link that is not an asset path"), [this]
		{
			AddExpectedMessagePlain(TEXT("Can't reveal asset"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealAsset(TEXT("/Game/AIAssistantTests/Missing."));
		});

		It(TEXT("resolves a short package path to the asset's object path"), [this]
		{
			AddExpectedMessagePlain(TEXT("Asset not found at path: /Game/AIAssistantTests/Missing.Missing"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealAsset(TEXT("/Game/AIAssistantTests/Missing"));
		});

		It(TEXT("keeps a graph and node in the path"), [this]
		{
			AddExpectedMessagePlain(TEXT("Asset not found at path: /Game/AIAssistantTests/Missing.Missing:EventGraph.K2Node_Event_0"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealAsset(TEXT("/Game/AIAssistantTests/Missing.Missing:EventGraph.K2Node_Event_0"));
		});

		It(TEXT("decodes percent-encoded names"), [this]
		{
			AddExpectedMessagePlain(TEXT("Asset not found at path: /Game/AIAssistantTests/Missing.Missing:Handle Damage"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealAsset(TEXT("/Game/AIAssistantTests/Missing.Missing:Handle%20Damage"));
		});

		It(TEXT("does not load a map for a link inside its level"), [this]
		{
			const FSoftObjectPath MapPath(TEXT("/Engine/Maps/Templates/Template_Default.Template_Default"));
			if (!TestNotNull(TEXT("Editor"), GEditor)
				|| !TestTrue(TEXT("MapInRegistry"), IAssetRegistry::GetChecked().GetAssetByObjectPath(MapPath).IsValid()))
			{
				return;
			}
			const UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
			CreateEditorWebApplicationHostServices().RevealAsset(TEXT("/Engine/Maps/Templates/Template_Default.Template_Default:PersistentLevel.SomeActor"));
			TestTrue(TEXT("EditorWorldUnchanged"), GEditor->GetEditorWorldContext().World() == EditorWorld);
		});
	});

	It(TEXT("follows the editor's account sign-in"), [this]
	{
		FWebHostServices HostServices = CreateEditorWebApplicationHostServices();
		TestTrue(TEXT("HostSignIn"), HostServices.HostSignIn.IsValid());
	});

	Describe(TEXT("FindEditorMcpServers"), [this]
	{
		using namespace AIAssistantHostServicesTest;

		It(TEXT("describes the configured endpoint while the MCP server is stopped"), [this]
		{
			IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
			if (!TestNotNull(TEXT("McpModule"), Module))
			{
				return;
			}
			FScopedMcpServerState State(*Module);
			State.Settings.ServerPortNumber = 30011;
			State.Settings.ServerUrlPath = TEXT("/configured-mcp");
			Module->StopServer();

			const FWebHostServices HostServices = CreateEditorWebApplicationHostServices();
			if (!TestTrue(TEXT("HasFinder"), static_cast<bool>(HostServices.FindEditorMcpServers)))
			{
				return;
			}
			const TSharedPtr<FJsonObject> Server = ParseOnlyMcpServer(HostServices.FindEditorMcpServers());
			if (!TestTrue(TEXT("OneServer"), Server.IsValid()))
			{
				return;
			}
			TestEqual(TEXT("Name"), Server->GetStringField(TEXT("name")), FString(TEXT("unreal-mcp")));
			TestEqual(TEXT("Type"), Server->GetStringField(TEXT("type")), FString(TEXT("http")));
			// The command line can override the configured port, so expect the plugin's own resolution.
			const FString ExpectedUrl = FString::Printf(
				TEXT("http://127.0.0.1:%u/configured-mcp"), UE::ModelContextProtocol::GetServerPortNumber());
			TestEqual(TEXT("Url"), Server->GetStringField(TEXT("url")), ExpectedUrl);
			const TArray<TSharedPtr<FJsonValue>>* Headers = nullptr;
			if (TestTrue(TEXT("HasHeaders"), Server->TryGetArrayField(TEXT("headers"), Headers)))
			{
				TestEqual(TEXT("NumHeaders"), Headers->Num(), 0);
			}
		});

		It(TEXT("describes where the running MCP server listens, over the configured endpoint"), [this]
		{
			IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
			if (!TestNotNull(TEXT("McpModule"), Module))
			{
				return;
			}
			FScopedMcpServerState State(*Module);
			State.Settings.ServerPortNumber = 30011;
			State.Settings.ServerUrlPath = TEXT("/configured-mcp");
			Module->StopServer();
			Module->StartServer(30012, TEXT("/running-mcp"));
			const FModelContextProtocolServer* RunningServer = Module->GetServer();
			if (!TestTrue(TEXT("ServerRunning"), RunningServer != nullptr && RunningServer->IsRunning()))
			{
				return;
			}

			const TSharedPtr<FJsonObject> Server = ParseOnlyMcpServer(FindEditorMcpServersRawJson());
			if (TestTrue(TEXT("OneServer"), Server.IsValid()))
			{
				TestEqual(TEXT("Url"), Server->GetStringField(TEXT("url")), FString(TEXT("http://127.0.0.1:30012/running-mcp")));
			}
		});

		It(TEXT("describes the MCP plugin's stdio bridge while the running server requires the token"), [this]
		{
			IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
			if (!TestNotNull(TEXT("McpModule"), Module))
			{
				return;
			}
			FScopedMcpServerState State(*Module);
			FString OriginalTokenMode;
			const bool bHadTokenMode = GConfig->GetString(TEXT("ModelContextProtocol.UE59"), TEXT("TokenMode"), OriginalTokenMode, GEngineIni);
			ON_SCOPE_EXIT
			{
				// Declared after State, so the mode is restored before State restarts the server.
				if (bHadTokenMode)
				{
					GConfig->SetString(TEXT("ModelContextProtocol.UE59"), TEXT("TokenMode"), *OriginalTokenMode, GEngineIni);
				}
				else
				{
					GConfig->RemoveKey(TEXT("ModelContextProtocol.UE59"), TEXT("TokenMode"), GEngineIni);
				}
			};
			GConfig->SetString(TEXT("ModelContextProtocol.UE59"), TEXT("TokenMode"), TEXT("required"), GEngineIni);
			Module->StopServer();
			Module->StartServer(30013, TEXT("/token-mcp"));
			const FModelContextProtocolServer* RunningServer = Module->GetServer();
			if (!TestTrue(TEXT("ServerRunning"), RunningServer != nullptr && RunningServer->IsRunning()))
			{
				return;
			}

			const TSharedPtr<FJsonObject> Server = ParseOnlyMcpServer(FindEditorMcpServersRawJson());
			if (!TestTrue(TEXT("OneServer"), Server.IsValid()))
			{
				return;
			}
			TestEqual(TEXT("Name"), Server->GetStringField(TEXT("name")), FString(TEXT("unreal-mcp")));
			TestFalse(TEXT("HasUrl"), Server->HasField(TEXT("url")));
			TestFalse(TEXT("HasHeaders"), Server->HasField(TEXT("headers")));
			TestTrue(TEXT("CommandIsPython"), FPaths::GetBaseFilename(Server->GetStringField(TEXT("command"))).StartsWith(TEXT("python")));
			TArray<FString> Args;
			if (TestTrue(TEXT("HasArgs"), Server->TryGetStringArrayField(TEXT("args"), Args)) && TestTrue(TEXT("NumArgs"), Args.Num() >= 5))
			{
				TestEqual(TEXT("Bridge"), FPaths::GetCleanFilename(Args[0]), FString(TEXT("ue_mcp_bridge.py")));
				TestEqual(TEXT("TargetArgs"), TArray<FString>(Args.GetData() + Args.Num() - 4, 4),
					TArray<FString>({ TEXT("--port"), TEXT("30013"), TEXT("--pid"), FString::FromInt(FPlatformProcess::GetCurrentProcessId()) }));
			}
			const TArray<TSharedPtr<FJsonValue>>* Env = nullptr;
			if (TestTrue(TEXT("HasEnv"), Server->TryGetArrayField(TEXT("env"), Env)))
			{
				TestEqual(TEXT("NumEnv"), Env->Num(), 0);
			}
		});
	});

	Describe(TEXT("RevealFolder"), [this]
	{
		It(TEXT("rejects a folder that is not in the Content Browser"), [this]
		{
			AddExpectedMessagePlain(TEXT("Content Browser folder not found: /Game/AIAssistantTests/MissingFolder"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealFolder(TEXT("/Game/AIAssistantTests/MissingFolder"));
		});

		It(TEXT("rejects a path that exceeds the FName length limit"), [this]
		{
			AddExpectedMessagePlain(TEXT("Content Browser folder not found"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealFolder(TEXT("/Game/") + FString::ChrN(NAME_SIZE, TEXT('a')));
		});
	});

	Describe(TEXT("RevealFile"), [this]
	{
		It(TEXT("rejects a relative path"), [this]
		{
			AddExpectedMessagePlain(TEXT("Can't show a relative path"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealFile(TEXT("Saved/AIAssistantTests/Missing.txt"));
		});

		It(TEXT("rejects a path that leaves the project directory through a parent reference"), [this]
		{
			AddExpectedMessagePlain(TEXT("Can't show a path outside the project or Saved directory"), ELogVerbosity::Warning);
			const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			CreateEditorWebApplicationHostServices().RevealFile(ProjectDir / TEXT("../Outside.txt"));
		});

		It(TEXT("rejects a network share path"), [this]
		{
			AddExpectedMessagePlain(TEXT("Can't show a path outside the project or Saved directory"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealFile(TEXT("//server/share/Outside.txt"));
		});

		It(TEXT("rejects a missing file inside the Saved directory"), [this]
		{
			AddExpectedMessagePlain(TEXT("File not found"), ELogVerbosity::Warning);
			const FString SavedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
			CreateEditorWebApplicationHostServices().RevealFile(SavedDir / TEXT("AIAssistantTests/Missing.txt"));
		});
	});
}

#endif
