// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantHostServices.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserDataDragDropOp.h"
#include "ContentBrowserItem.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "EditorScriptingHelpers.h"
#include "FileHelpers.h"
#include "HAL/IConsoleManager.h"
#include "IContentBrowserSingleton.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/SoftObjectPath.h"

#include "AIAssistantAgentUndoStagingBackend.h"
#include "AIAssistantLog.h"
#include "AIAssistantSandboxManager.h"
#include "AIAssistantToolset.h"

namespace UE::AIAssistant
{
	namespace
	{
		bool bAgentUndoPerAgentStack = false;
		FAutoConsoleVariableRef CVarAgentUndoPerAgentStack(TEXT("ai.assistant.agent_undo.per_agent_undo_stack"), bAgentUndoPerAgentStack, TEXT("Read when the assistant's staging backend is created (assistant panel initialization and each page reload) and fixed for that backend's lifetime: set at startup or at runtime; a runtime change takes effect the next time the assistant page loads, not mid-session. When true, agent tool-call edits are captured in an isolated per-agent undo buffer with reinstancing-safe records and a safe reject; they never enter the editor's own undo queue. When false (default), agent edits are ordinary transactions on the editor's global undo buffer so the user can Ctrl+Z them (interleaved with their own edits) - the crash-exposed path: a user undo across a step that a Blueprint reinstance poisoned can crash, the same ambient risk as manual editing; the programmatic 'reject' is guarded (flush + detect + refuse)."));

		TOptional<TArray<FAssistantAssetRef>> GetDroppedAssets(const FDragDropEvent& DragDropEvent)
		{
			TArray<FAssetData> AssetData;
			if (TSharedPtr<FContentBrowserDataDragDropOp> ContentOperation = DragDropEvent.GetOperationAs<FContentBrowserDataDragDropOp>())
			{
				for (const FContentBrowserItem& Item : ContentOperation->GetDraggedFiles())
				{
					FAssetData Data;
					if (Item.Legacy_TryGetAssetData(Data))
					{
						AssetData.Add(MoveTemp(Data));
					}
				}
			}
			else if (TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>())
			{
				AssetData = AssetOperation->GetAssets();
			}
			else
			{
				return TOptional<TArray<FAssistantAssetRef>>();
			}

			TArray<FAssistantAssetRef> Assets;
			Assets.Reserve(AssetData.Num());
			for (const FAssetData& Data : AssetData)
			{
				FAssistantAssetRef& Asset = Assets.AddDefaulted_GetRef();
				Asset.Name = Data.AssetName.ToString();
				Asset.Path = Data.GetSoftObjectPath().ToString();
				Asset.AssetType = Data.AssetClassPath.GetAssetName().ToString();
			}
			return Assets;
		}

		void RevealAsset(const FString& AssetPath)
		{
			// Accept the short package path and full object path forms that agents emit.
			FString FailureReason;
			const FString ObjectPath = EditorScriptingHelpers::ConvertAnyPathToObjectPath(AssetPath, FailureReason);
			if (ObjectPath.IsEmpty())
			{
				UE_LOGF(LogAIAssistant, Warning, "Can't reveal asset: %ls", *FailureReason);
				return;
			}
			IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
			if (!AssetRegistry)
			{
				UE_LOGF(LogAIAssistant, Warning, "Asset registry unavailable for path: %ls", *ObjectPath);
				return;
			}
			const FAssetData Data = AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
			if (!Data.IsValid())
			{
				UE_LOGF(LogAIAssistant, Warning, "Asset not found at path: %ls", *ObjectPath);
				return;
			}
			// SyncBrowserToAssets works from FAssetData, so revealing does not load the asset.
			IContentBrowserSingleton::Get().SyncBrowserToAssets({ Data });
		}
	}

	FWebHostServices CreateEditorWebApplicationHostServices()
	{
		FWebHostServices HostServices;
		HostServices.GetDefaultToolAccessPreference = []() { return GetDefault<UAIAssistantContextUser>()->DefaultToolAccessPreference; };
		HostServices.CreateStagingBackend = [](const FString& DevOptionsRawJson) -> TSharedPtr<IAgentStagingBackend>
		{
			bool bEnableSandbox = false;
			bool bEnableAgentUndoQueue = false;
			TSharedPtr<FJsonObject> DevOptions;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(DevOptionsRawJson);
			if (FJsonSerializer::Deserialize(Reader, DevOptions) && DevOptions.IsValid())
			{
				DevOptions->TryGetBoolField(TEXT("EnableSandbox"), bEnableSandbox);
				DevOptions->TryGetBoolField(TEXT("EnableAgentUndoQueue"), bEnableAgentUndoQueue);
			}

			TSharedPtr<IAgentStagingBackend> StagingBackend;
			if (bEnableSandbox)
			{
				StagingBackend = MakeShared<FAgentSandboxManager>();
			}
			if (bEnableAgentUndoQueue)
			{
				// Default (CVar false) is the single global undo stack (native editor undo); the isolated per-agent stack is opt-in.
				const EAgentUndoMode UndoMode = bAgentUndoPerAgentStack ? EAgentUndoMode::PerAgentStack : EAgentUndoMode::GlobalStack;
				StagingBackend = MakeShared<FAgentUndoStagingBackend>(StagingBackend, UndoMode);
			}
			return StagingBackend;
		};
		HostServices.PrepareSuccessfulToolCompletion = []()
		{
			const bool bSaved = FEditorFileUtils::SaveDirtyPackages(false, true, true);
			if (!bSaved)
			{
				UE_LOGF(LogAIAssistant, Warning, "SaveDirtyPackages returned false before staging attribution; some changes may not be attributed to this tool call");
			}
		};
		HostServices.GetDroppedAssets = GetDroppedAssets;
		HostServices.RevealAsset = RevealAsset;
		return HostServices;
	}
}
