// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantHostServices.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserDataDragDropOp.h"
#include "ContentBrowserItem.h"
#include "CoreGlobals.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Editor.h"
#include "EditorScriptingHelpers.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "IContentBrowserSingleton.h"
#include "IModelContextProtocolModule.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/Paths.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolUE59Access.h"
#include "PlatformHttp.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/SoftObjectPath.h"

#include "AIAssistantAgentUndoStagingBackend.h"
#include "AIAssistantEditorHostSignIn.h"
#include "AIAssistantLog.h"
#include "AIAssistantSandboxManager.h"
#include "AIAssistantToolset.h"

namespace UE::AIAssistant
{
	namespace
	{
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

		void ShowObjectPath(const FSoftObjectPath& LinkedPath)
		{
			IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
			// A link can name an asset that has since been renamed or moved.
			const FSoftObjectPath ObjectPath = AssetRegistry.GetRedirectedObjectPath(LinkedPath);
			const FAssetData Data = AssetRegistry.GetAssetByObjectPath(ObjectPath.GetWithoutSubPath());
			if (!Data.IsValid())
			{
				UE_LOGF(LogAIAssistant, Warning, "Asset not found at path: %ls", *ObjectPath.ToString());
				return;
			}
			// Opening a map reloads the level without asking to save it, so a map is only revealed, as a plain asset is.
			if (ObjectPath.GetSubPathString().IsEmpty() || Data.IsInstanceOf<UWorld>())
			{
				// SyncBrowserToAssets works from FAssetData, so revealing does not load the asset.
				IContentBrowserSingleton::Get().SyncBrowserToAssets({ Data });
				return;
			}
			// Opening the editor loads the asset, so the subobject can be resolved.
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(ObjectPath);
			if (const UObject* Subobject = ObjectPath.ResolveObject())
			{
				// Focuses a Blueprint graph or node, as a Find in Blueprints result does. Other assets ignore it.
				FKismetEditorUtilities::BringKismetToFocusAttentionOnObject(Subobject);
			}
			else
			{
				UE_LOGF(LogAIAssistant, Warning, "Subobject not found, so only its asset is open: %ls", *ObjectPath.ToString());
			}
		}

		void RevealAsset(const FString& AssetPath)
		{
			// Agents emit short package paths and full object paths, optionally with a subobject such as a Blueprint
			// graph or node. They percent-encode spaces in names, which a markdown link cannot contain.
			FString FailureReason;
			const FSoftObjectPath ObjectPath(EditorScriptingHelpers::ConvertAnyPathToSubObjectPath(AssetPath, FailureReason));
			if (ObjectPath.IsNull())
			{
				UE_LOGF(LogAIAssistant, Warning, "Can't reveal asset: %ls", *FailureReason);
				return;
			}
			// Only the subobject is decoded, after the conversion, which rejects a path that contains a space.
			ShowObjectPath(FSoftObjectPath(ObjectPath.GetAssetPath(), FPlatformHttp::UrlDecode(ObjectPath.GetSubPathString())));
		}

		void RevealFolder(const FString& FolderPath)
		{
			FString Path = FolderPath;
			Path.RemoveFromEnd(TEXT("/"));
			// Asset registry paths already have names. FNAME_Find avoids adding names for unknown paths from the page
			// and returns None for an overlong path, where FNAME_Add asserts.
			const FName PathName(*Path, FNAME_Find);
			if (PathName.IsNone() || !IAssetRegistry::GetChecked().PathExists(PathName))
			{
				UE_LOGF(LogAIAssistant, Warning, "Content Browser folder not found: %ls", *FolderPath);
				return;
			}
			IContentBrowserSingleton::Get().SyncBrowserToFolders({ Path });
		}

		void RevealFile(const FString& FilePath)
		{
			// Page scripts can call this directly, so validate paths here. Saved can be redirected outside ProjectDir.
			if (FPaths::IsRelative(FilePath))
			{
				UE_LOGF(LogAIAssistant, Warning, "Can't show a relative path: %ls", *FilePath);
				return;
			}
			FString Path = FPaths::ConvertRelativePathToFull(FilePath);
			if (!FPaths::IsUnderDirectory(Path, FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()))
				&& !FPaths::IsUnderDirectory(Path, FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir())))
			{
				UE_LOGF(LogAIAssistant, Warning, "Can't show a path outside the project or Saved directory: %ls", *Path);
				return;
			}
			IFileManager& FileManager = IFileManager::Get();
			const bool bIsFile = FileManager.FileExists(*Path);
			if (!bIsFile && !FileManager.DirectoryExists(*Path))
			{
				UE_LOGF(LogAIAssistant, Warning, "File not found: %ls", *Path);
				return;
			}
			// On Windows, ExploreFolder passes files in an unquoted "/select," argument. For paths containing commas,
			// open the containing directory to avoid Explorer interpreting part of the path as another argument.
			if (bIsFile && Path.Contains(TEXT(",")))
			{
				Path = FPaths::GetPath(Path);
			}
			FPaths::MakePlatformFilename(Path);
			FPlatformProcess::ExploreFolder(*Path);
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
				StagingBackend = MakeShared<FAgentUndoStagingBackend>(StagingBackend);
			}
			return StagingBackend;
		};
		HostServices.PrepareSuccessfulToolCompletion = []()
		{
			// Suppress the checkout/save-conflict dialogs SaveDirtyPackages can otherwise show;
			// bPromptUserToSave=false only skips the "which packages to save" prompt, not those.
			TGuardValue<bool> SuppressModalDialogs(GIsRunningUnattendedScript, true);
			const bool bSaved = FEditorFileUtils::SaveDirtyPackages(false, true, true);
			if (!bSaved)
			{
				UE_LOGF(LogAIAssistant, Warning, "SaveDirtyPackages returned false before staging attribution; some changes may not be attributed to this tool call");
			}
		};
		HostServices.GetDroppedAssets = GetDroppedAssets;
		HostServices.RevealAsset = RevealAsset;
		HostServices.HostSignIn = MakeShared<FEditorHostSignIn>();
		HostServices.FindEditorMcpServers = FindEditorMcpServersRawJson;
		HostServices.RevealFolder = RevealFolder;
		HostServices.RevealFile = RevealFile;
		return HostServices;
	}

	TOptional<FString> FindEditorMcpServersRawJson()
	{
		IModelContextProtocolModule* const Module = IModelContextProtocolModule::Get();
		if (Module == nullptr)
		{
			return {};
		}
		// A running server can listen on a port other than the configured one. When it is
		// stopped, use the configured endpoint, as the plugin's Generate Client Config does.
		const FModelContextProtocolServer* const Server = Module->GetServer();
		const uint32 Port = Server != nullptr ? Server->GetPort() : 0;
		FString Url = Server != nullptr ? Server->GetUrl() : FString();
		if (Url.IsEmpty())
		{
			Url = UE::ModelContextProtocol::FormatServerUrl(
				UE::ModelContextProtocol::GetServerPortNumber(), UE::ModelContextProtocol::GetServerUrlPath());
		}

		FString RawJson;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&RawJson);
		Writer->WriteArrayStart();
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("name"), UE::ModelContextProtocol::DefaultServerName);
		if (UE::ModelContextProtocol::UE59::IsTokenRequiredForClients(Port)) // UE59 (MCP-14)
		{
			// The plugin's stdio bridge sends the bearer token from the token file, as Generate Client Config does, so the
			// token never reaches the page.
#if PLATFORM_WINDOWS
			const TCHAR* PythonRelative = TEXT("Binaries/ThirdParty/Python3/Win64/python.exe");
#elif PLATFORM_MAC
			const TCHAR* PythonRelative = TEXT("Binaries/ThirdParty/Python3/Mac/bin/python3");
#else
			const TCHAR* PythonRelative = TEXT("Binaries/ThirdParty/Python3/Linux/bin/python3");
#endif
			Writer->WriteValue(TEXT("command"), FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), PythonRelative)));
			Writer->WriteArrayStart(TEXT("args"));
			Writer->WriteValue(FPaths::ConvertRelativePathToFull(FPaths::Combine(
				FPaths::EnginePluginsDir(), TEXT("Experimental/ModelContextProtocol/Extras/Tools/ue_mcp_bridge.py"))));
			if (FPaths::IsProjectFilePathSet())
			{
				Writer->WriteValue(TEXT("--project"));
				Writer->WriteValue(FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
				Writer->WriteValue(TEXT("--port"));
				Writer->WriteValue(FString::FromInt(Port));
				// Another editor of the same project can serve MCP too, so ask for this one.
				Writer->WriteValue(TEXT("--pid"));
				Writer->WriteValue(FString::FromInt(FPlatformProcess::GetCurrentProcessId()));
			}
			else
			{
				Writer->WriteValue(TEXT("--url"));
				Writer->WriteValue(Url);
			}
			Writer->WriteArrayEnd();
			// ACP requires the env array for a stdio server, including when the array is empty.
			Writer->WriteArrayStart(TEXT("env"));
			Writer->WriteArrayEnd();
		}
		else
		{
			Writer->WriteValue(TEXT("type"), TEXT("http"));
			Writer->WriteValue(TEXT("url"), Url);
			// ACP requires the headers array for an HTTP server, including when the array is empty.
			Writer->WriteArrayStart(TEXT("headers"));
			Writer->WriteArrayEnd();
		}
		Writer->WriteObjectEnd();
		Writer->WriteArrayEnd();
		Writer->Close();
		return RawJson;
	}
}
