// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantHostServices.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserDataDragDropOp.h"
#include "ContentBrowserItem.h"
#include "CoreGlobals.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "EditorScriptingHelpers.h"
#include "EditorShowObject.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "IContentBrowserSingleton.h"
#include "ImageUtils.h"
#include "IModelContextProtocolModule.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsEditorModule.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Misc/Base64.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/Paths.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolServer.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PlatformHttp.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "AIAssistantAgentUndoStagingBackend.h"
#include "AIAssistantEditorHostSignIn.h"
#include "AIAssistantExternalAgent.h"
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

		void ShowObjectPath(const FSoftObjectPath& ObjectPath)
		{
			FString FailureReason;
			if (!UE::Editor::ShowObject(ObjectPath, &FailureReason))
			{
				UE_LOGF(LogAIAssistant, Warning, "%ls", *FailureReason);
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

		// Match a settings category or section by its registered name, then by the name the window
		// shows, so the page can name a section the way the user sees it.
		template<typename SettingsItemType>
		TSharedPtr<SettingsItemType> FindSettingsItem(
			const TArray<TSharedPtr<SettingsItemType>>& Items, const FString& Name)
		{
			// FNAME_Find returns None for a name never registered, where FNAME_Add would add it.
			const FName RegisteredName(*Name, FNAME_Find);
			if (!RegisteredName.IsNone())
			{
				for (const TSharedPtr<SettingsItemType>& Item : Items)
				{
					if (Item->GetName() == RegisteredName)
					{
						return Item;
					}
				}
			}
			for (const TSharedPtr<SettingsItemType>& Item : Items)
			{
				if (Item->GetDisplayName().ToString().Equals(Name, ESearchCase::IgnoreCase))
				{
					return Item;
				}
			}
			return nullptr;
		}

		void OpenSettings(const FOpenSettingsRequest& Request)
		{
			const TOptional<FSettingsSectionPath> Path = FindSettingsSection(Request);
			if (!Path.IsSet())
			{
				UE_LOGF(
					LogAIAssistant, Warning, "Settings section not found: %ls > %ls > %ls",
					*Request.Container, *Request.Category, *Request.Section);
				return;
			}
			// The viewer selects nothing for a section the host hides, as UEFN's restrictive mode
			// does for Editor Preferences sections off its allow-list, so opening it would leave
			// the user on an empty page. Tell them instead.
			if (!Path->bVisible)
			{
				UE_LOGF(
					LogAIAssistant, Warning,
					"Settings section %ls > %ls > %ls is hidden in this editor",
					*Request.Container, *Request.Category, *Request.Section);
				FNotificationInfo Notification(NSLOCTEXT(
					"AIAssistantHostServices", "SettingsSectionHidden",
					"The requested settings are not available in this editor."));
				Notification.ExpireDuration = 4.0f;
				FSlateNotificationManager::Get().AddNotification(Notification);
				return;
			}
			FModuleManager::GetModuleChecked<ISettingsModule>("Settings").ShowViewer(
				Path->Container, Path->Category, Path->Section);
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

		// The asset's thumbnail as a PNG data URL, or empty when it has none. A loaded asset uses its in-memory thumbnail, as
		// the Content Browser shows, which can be newer than the saved one and is the only one an unsaved asset has; otherwise
		// it is read from the package file. Neither loads the asset.
		FString GetThumbnailDataUrl(const FAssetData& Data)
		{
			const FObjectThumbnail* Thumbnail = nullptr;
			if (UObject* LoadedAsset = Data.FastGetAsset(false))
			{
				Thumbnail = ThumbnailTools::GetThumbnailForObject(LoadedAsset);
			}
			const FName FullName(*Data.GetFullName());
			FThumbnailMap Thumbnails;
			if ((!Thumbnail || Thumbnail->IsEmpty()) && ThumbnailTools::ConditionallyLoadThumbnailsForObjects({ FullName }, Thumbnails))
			{
				Thumbnail = Thumbnails.Find(FullName);
			}
			if (!Thumbnail || Thumbnail->IsEmpty())
			{
				return FString();
			}
			// The image data is BGRA, which is FColor's layout. Some thumbnails leave alpha at zero, which a PNG would
			// show as fully transparent.
			const TArray<uint8>& ImageData = Thumbnail->GetUncompressedImageData();
			TArray<FColor> Pixels;
			Pixels.SetNumUninitialized(ImageData.Num() / sizeof(FColor));
			FMemory::Memcpy(Pixels.GetData(), ImageData.GetData(), Pixels.Num() * sizeof(FColor));
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(Thumbnail->GetImageWidth(), Thumbnail->GetImageHeight(), Pixels, Png);
			if (Png.IsEmpty())
			{
				return FString();
			}
			return TEXT("data:image/png;base64,") + FBase64::Encode(Png.GetData(), static_cast<uint32>(Png.Num()));
		}

		TOptional<FAssistantAssetInfo> GetAssetInfo(const FString& AssetPath)
		{
			// Accepts the same paths as RevealAsset. A subobject reports its asset's details.
			FString FailureReason;
			const FSoftObjectPath ObjectPath(EditorScriptingHelpers::ConvertAnyPathToSubObjectPath(AssetPath, FailureReason));
			if (ObjectPath.IsNull())
			{
				return {};
			}
			IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
			const FAssetData Data = AssetRegistry.GetAssetByObjectPath(
				AssetRegistry.GetRedirectedObjectPath(ObjectPath).GetWithoutSubPath());
			if (!Data.IsValid())
			{
				return {};
			}
			FAssistantAssetInfo Info;
			Info.FullPath = AssetPath;
			Info.AssetType = Data.AssetClassPath.GetAssetName().ToString();
			Info.Thumbnail = GetThumbnailDataUrl(Data);
			return Info;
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
		HostServices.GetDroppedAssets = GetDroppedAssets;
		HostServices.RevealAsset = RevealAsset;
		HostServices.HostSignIn = MakeShared<FEditorHostSignIn>();
		HostServices.FindEditorMcpServers = FindEditorMcpServersRawJson;
		HostServices.RevealFolder = RevealFolder;
		HostServices.RevealFile = RevealFile;
		HostServices.GetAssetInfo = GetAssetInfo;

		HostServices.GetAvailableAgents = [](const TOptional<FExternalAgentLaunch>& RunningAgent) -> FAvailableAgents
		{
			return GetAvailableAgents(RunningAgent);
		};
		// The page can only ask: an external agent starts once the user confirms it in the editor.
		HostServices.SelectAgent = [](const FString& AgentId)
		{
			RequestAgentSelection(AgentId);
		};
		HostServices.OpenSettings = OpenSettings;
		return HostServices;
	}

	TOptional<FSettingsSectionPath> FindSettingsSection(const FOpenSettingsRequest& Request)
	{
		ISettingsModule* const SettingsModule =
			FModuleManager::GetModulePtr<ISettingsModule>("Settings");
		if (SettingsModule == nullptr)
		{
			return {};
		}
		// The settings editor registers auto-discovered UDeveloperSettings, which the assistant's
		// are, only once a settings window exists. Force that, as creating the window would,
		// so a fresh editor has the section to find.
		if (ISettingsEditorModule* const SettingsEditor =
			FModuleManager::GetModulePtr<ISettingsEditorModule>("SettingsEditor"))
		{
			SettingsEditor->UpdateSettings(/*bForce*/ true);
		}
		const FName ContainerName(*Request.Container, FNAME_Find);
		const TSharedPtr<ISettingsContainer> Container =
			ContainerName.IsNone() ? nullptr : SettingsModule->GetContainer(ContainerName);
		if (!Container.IsValid())
		{
			return {};
		}
		TArray<TSharedPtr<ISettingsCategory>> Categories;
		Container->GetCategories(Categories);
		const TSharedPtr<ISettingsCategory> Category =
			FindSettingsItem(Categories, Request.Category);
		if (!Category.IsValid())
		{
			return {};
		}
		// A host such as UEFN hides sections it has not allow-listed. The name still resolves,
		// and the path says whether the viewer will show it.
		TArray<TSharedPtr<ISettingsSection>> Sections;
		Category->GetSections(Sections, /*bIgnoreVisibility*/ true);
		const TSharedPtr<ISettingsSection> Section = FindSettingsItem(Sections, Request.Section);
		if (!Section.IsValid())
		{
			return {};
		}
		FSettingsSectionPath Path;
		Path.Container = Container->GetName();
		Path.Category = Category->GetName();
		Path.Section = Section->GetName();
		Path.bVisible = Category->GetSection(Section->GetName()).IsValid();
		return Path;
	}

	TOptional<FString> FindEditorMcpServersRawJson()
	{
		IModelContextProtocolModule* const Module = IModelContextProtocolModule::Get();
		if (Module == nullptr)
		{
			return {};
		}
		// While this editor's server is not running, another editor can listen on the configured
		// port, and an agent given that port would read and change the other editor's project.
		const FModelContextProtocolServer* const Server = Module->GetServer();
		const FString Url = Server != nullptr ? Server->GetUrl() : FString();
		if (Url.IsEmpty())
		{
			return {};
		}

		FString RawJson;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&RawJson);
		Writer->WriteArrayStart();
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("name"), UE::ModelContextProtocol::DefaultServerName);
		Writer->WriteValue(TEXT("type"), TEXT("http"));
		Writer->WriteValue(TEXT("url"), Url);
		// ACP requires the headers array for an HTTP server, including when the array is empty.
		Writer->WriteArrayStart(TEXT("headers"));
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
		Writer->WriteArrayEnd();
		Writer->Close();
		return RawJson;
	}
}
