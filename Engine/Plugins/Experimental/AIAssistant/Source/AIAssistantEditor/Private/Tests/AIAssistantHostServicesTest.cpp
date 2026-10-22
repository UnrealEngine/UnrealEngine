// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantHostServices.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#include "AIAssistantStagingBackend.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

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
}

#endif
