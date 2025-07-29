// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCalibrationGeneratorWindow.h"

#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/SViewport.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "SSimpleComboButton.h"
#include "Widgets/Layout/SSpacer.h"
#include "Async/Async.h"

#include "ImageUtils.h"
#include "ImgMediaSource.h"
#include "ImageSequenceUtils.h"

#include "Engine/Texture2D.h"
#include "PropertyEditorModule.h"
#include "ISequencerWidgetsModule.h"

#include "JsonObjectConverter.h"
#include "HAL/FileManager.h"
#include "IDesktopPlatform.h"
#include "DesktopPlatformModule.h"
#include "EditorDirectories.h"

#include "Widgets/Docking/SDockTab.h"
#include "Framework/Docking/LayoutService.h"

#include "Interfaces/IMainFrameModule.h"

#include "ParseTakeUtils.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCalibrationGeneratorWindow"

namespace UE::MetaHuman::Private
{

TSharedRef<FJsonObject> ConfigToJson(const UMetaHumanCalibrationGeneratorConfig* InConfig)
{
	TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
	FJsonObjectConverter::UStructToJsonObject(UMetaHumanCalibrationGeneratorConfig::StaticClass(), InConfig, JsonObject);

	return JsonObject;
}

UMetaHumanCalibrationGeneratorConfig* JsonToConfig(TSharedRef<FJsonObject> InJsonObject)
{
	UMetaHumanCalibrationGeneratorConfig* OutConfigData = NewObject<UMetaHumanCalibrationGeneratorConfig>(GetTransientPackage());
	FJsonObjectConverter::JsonObjectToUStruct(InJsonObject, UMetaHumanCalibrationGeneratorConfig::StaticClass(), OutConfigData);

	return OutConfigData;
}

void SaveConfig(const UMetaHumanCalibrationGeneratorConfig* InConfig, const FString& InPath)
{
	const TUniquePtr<FArchive> Archive(IFileManager::Get().CreateFileWriter(*InPath));
	if (Archive)
	{
		const TSharedPtr<FJsonObject> JsonObject = UE::MetaHuman::Private::ConfigToJson(InConfig);

		const TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(Archive.Get(), 0);
		FJsonSerializer::Serialize(JsonObject.ToSharedRef(), JsonWriter);

		ensure(Archive->Close());
	}
}

UMetaHumanCalibrationGeneratorConfig* OpenConfig(const FString& InPath)
{
	if (IFileManager::Get().FileExists(*InPath))
	{
		const TUniquePtr<FArchive> Archive(IFileManager::Get().CreateFileReader(*InPath));
		if (Archive)
		{
			const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(Archive.Get());

			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			if (FJsonSerializer::Deserialize(JsonReader, JsonObject) && JsonObject.IsValid())
			{
				return JsonToConfig(JsonObject.ToSharedRef());
			}
		}
	}

	return nullptr;
}

static const FName CalibrationMainMenuName("MetaHuman.Calibration.MainMenu");
static const FName ImageViewerTabName("ImageViewerTab");

}

SMetaHumanCalibrationGeneratorWindow::SMetaHumanCalibrationGeneratorWindow()
	: DetailsView(nullptr)
	, CaptureData(nullptr)
	, ToolkitUICommandList(MakeShared<FUICommandList>())
{
}

void SMetaHumanCalibrationGeneratorWindow::Construct(const FArguments& InArgs, const TSharedPtr<SWindow>& OwningWindow, const TSharedRef<class SDockTab>& OwningTab)
{
	Style = InArgs._Style;

	Options.Reset(NewObject<UMetaHumanCalibrationGeneratorOptions>());

	TabManager = FGlobalTabmanager::Get()->NewTabManager(OwningTab);

	const auto& PersistLayout = [](const TSharedRef<FTabManager::FLayout>& LayoutToSave)
		{
			FLayoutSaveRestore::SaveToConfig(GEditorLayoutIni, LayoutToSave);
		};

	TabManager->SetOnPersistLayout(FTabManager::FOnPersistLayout::CreateLambda(PersistLayout));

	const TSharedRef<FWorkspaceItem> TargetSetsWorkspaceMenuCategory = 
		TabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("CalibrationGeneratorWorkspaceMenuCategory", "Calibration Generator"));
	RegisterImageViewerTabSpawner(TabManager.ToSharedRef(), TargetSetsWorkspaceMenuCategory);

	TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("CalibrationGenerator")
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.2f)
				->SetHideTabWell(false)
				->AddTab(UE::MetaHuman::Private::ImageViewerTabName, ETabState::OpenedTab)
			)
		);

	CalibrationGenerator.Reset(NewObject<UMetaHumanCalibrationGenerator>());

	FMetaHumanCalibrationWindowCommands::Register();

	RegisterCommandHandlers();

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ENameAreaSettings::HideNameArea;
	DetailsViewArgs.bAllowMultipleTopLevelObjects = true;
	DetailsViewArgs.bShowPropertyMatrixButton = false;

	ISequencerWidgetsModule& SequencerWidgets =
		FModuleManager::Get().LoadModuleChecked<ISequencerWidgetsModule>("SequencerWidgets");

	FPropertyEditorModule& PropertyEditorModule = 
		FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

	ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			[
				TabManager->RestoreFrom(Layout, OwningWindow).ToSharedRef()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SScrollBox)
				+SScrollBox::Slot()
				[
					DetailsView->AsShared()
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Right)
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.Padding(2.0f)
					.AutoWidth()
					[
						SNew(SButton)
						.ContentPadding(FCoreStyle::Get().GetMargin("StandardDialog.ContentPadding"))
						.Text(LOCTEXT("ProcessButton", "Process"))
						.HAlign(HAlign_Center)
						.OnClicked_Lambda([this, InArgs]()
						{
							Execute();
							return FReply::Handled(); 
						})
					]
				]
			]
		];

	SetConfig(NewObject<UMetaHumanCalibrationGeneratorConfig>());

	DetailsView->OnFinishedChangingProperties().AddSP(this, &SMetaHumanCalibrationGeneratorWindow::OnDetailsPropertyChanged);

	RegisterMainMenu();
}

void SMetaHumanCalibrationGeneratorWindow::SetCaptureData(UFootageCaptureData* InFootageCaptureData)
{
	CaptureData = TStrongObjectPtr<UFootageCaptureData>(InFootageCaptureData);
	ImageViewer->SetCaptureData(InFootageCaptureData);

	CalibrationGenerator->ConfigureCameras(CaptureData.Get());

	Options->PackagePath.Path = GetDefaultPackagePath();

	DetailsView->ForceRefresh();
}

void SMetaHumanCalibrationGeneratorWindow::OnClose()
{
	FMetaHumanCalibrationWindowCommands::Unregister();

	UToolMenus::Get()->RemoveMenu(UE::MetaHuman::Private::CalibrationMainMenuName);
}

FString SMetaHumanCalibrationGeneratorWindow::GetDefaultPackagePath()
{
	const FString PackagePath = FPaths::GetPath(CaptureData->GetOuter()->GetName());
	return PackagePath;
}

void SMetaHumanCalibrationGeneratorWindow::OnFrameSelectionChanged(int32 InFrame)
{
	DetailsView->ForceRefresh();
}

void SMetaHumanCalibrationGeneratorWindow::RegisterMainMenu()
{
	UToolMenus* ToolMenus = UToolMenus::Get();

	if (ToolMenus->IsMenuRegistered(UE::MetaHuman::Private::CalibrationMainMenuName))
	{
		return;
	}

	UToolMenu* MenuBar = ToolMenus->RegisterMenu(UE::MetaHuman::Private::CalibrationMainMenuName, NAME_None, EMultiBoxType::MenuBar);
	MenuBar->StyleName = FName("WindowMenuBar");

	UToolMenu* FileMenu = MenuBar->AddSubMenu(
		"MainMenu",
		NAME_None,
		TEXT("CalibrationFileMenuPoint"), // Prevents showing other submenus that would've been registered to File, which we don't care about.
		LOCTEXT("FileMenu", "File"),
		FText::GetEmpty()
	);

	FToolMenuSection& FileOpenSection = 
		FileMenu->AddSection("FileOpen", LOCTEXT("FileOpenHeading", "Open"), FToolMenuInsert(NAME_None, EToolMenuInsertType::First));

	{
		FMetaHumanCalibrationWindowCommands& Commands = FMetaHumanCalibrationWindowCommands::Get();
		FileOpenSection.AddMenuEntry(Commands.NewConfig);
		FileOpenSection.AddMenuEntry(Commands.OpenConfig);
	}

	FToolMenuSection& FileSaveSection =
		FileMenu->AddSection("FileSave", LOCTEXT("FileSaveHeading", "Save"));

	{
		FMetaHumanCalibrationWindowCommands& Commands = FMetaHumanCalibrationWindowCommands::Get();
		FileSaveSection.AddMenuEntry(Commands.SaveConfig);
	}

	FToolMenuContext MenuContext(ToolkitUICommandList);
	MenuContext.AppendCommandList(ToolkitUICommandList);

	UMetaHumanCalibrationMenuContext* ContextObject = NewObject<UMetaHumanCalibrationMenuContext>();
	ContextObject->Widget = SharedThis(this);
	MenuContext.AddObject(ContextObject);
	
	TabManager->SetAllowWindowMenuBar(true);

	IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
	MainFrameModule.MakeMainMenu(TabManager, UE::MetaHuman::Private::CalibrationMainMenuName, MenuContext);
}

void SMetaHumanCalibrationGeneratorWindow::RegisterCommandHandlers()
{
	FMetaHumanCalibrationWindowCommands& Commands = FMetaHumanCalibrationWindowCommands::Get();

	ToolkitUICommandList->MapAction(Commands.NewConfig,
									FExecuteAction::CreateSP(this, &SMetaHumanCalibrationGeneratorWindow::NewConfig), nullptr);
	ToolkitUICommandList->MapAction(Commands.OpenConfig,
									FExecuteAction::CreateSP(this, &SMetaHumanCalibrationGeneratorWindow::OpenConfig), nullptr);
	ToolkitUICommandList->MapAction(Commands.SaveConfig,
									FExecuteAction::CreateSP(this, &SMetaHumanCalibrationGeneratorWindow::SaveConfig), nullptr);
}

void SMetaHumanCalibrationGeneratorWindow::SetConfig(UMetaHumanCalibrationGeneratorConfig* InConfig)
{
	Config.Reset(InConfig);
	if (CaptureData)
	{
		CalibrationGenerator->Reset(Config.Get(), CaptureData.Get());
	}
	else
	{
		CalibrationGenerator->Init(Config.Get());
	}

	TArray<UObject*> DetailsViewObjects = { Config.Get(), Options.Get() };
	DetailsView->SetObjects(DetailsViewObjects, true);
}

void SMetaHumanCalibrationGeneratorWindow::NewConfig()
{
	SetConfig(NewObject<UMetaHumanCalibrationGeneratorConfig>());
}

void SMetaHumanCalibrationGeneratorWindow::OpenConfig()
{
	TArray<FString> OpenFileNames;

	const FString FileDescription = TEXT("MetaHuman Calibration Generator Config");
	const FString Extensions = TEXT("json");
	const FString FileTypes = FString::Printf(TEXT("%s (*.%s)|*.%s"), *FileDescription, *Extensions, *Extensions);

	const FString DefaultFile = TEXT("MetaHumanCalibrationConfig");

	FString DefaultOpenPath = FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_OPEN);

	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	const void* ParentWindowWindowHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
	const bool bFileSelected = DesktopPlatform->OpenFileDialog(
		ParentWindowWindowHandle,
		LOCTEXT("MetaHumanCalibrationOpenTitle", "Open").ToString(),
		DefaultOpenPath,
		DefaultFile,
		FileTypes,
		EFileDialogFlags::None,
		OpenFileNames);

	if (bFileSelected && OpenFileNames.Num() > 0)
	{
		UMetaHumanCalibrationGeneratorConfig* NewConfig = UE::MetaHuman::Private::OpenConfig(OpenFileNames[0]);
		if (NewConfig)
		{
			SetConfig(NewConfig);
		}
	}
}

void SMetaHumanCalibrationGeneratorWindow::SaveConfig()
{
	const FString FileDescription = TEXT("MetaHuman Calibration Generator Config");
	const FString Extensions = TEXT("json");
	const FString FileTypes = FString::Printf(TEXT("%s (*.%s)|*.%s"), *FileDescription, *Extensions, *Extensions);

	const FString DefaultFile = TEXT("MetaHumanCalibrationConfig");

	TArray<FString> SaveFileNames;

	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	const void* ParentWindowWindowHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);

	const bool bFileSelected = DesktopPlatform->SaveFileDialog(
		ParentWindowWindowHandle,
		LOCTEXT("MetaHumanCalibrationSaveAsTitle", "Save As").ToString(),
		FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_SAVE),
		DefaultFile,
		FileTypes,
		EFileDialogFlags::None,
		SaveFileNames);

	if (bFileSelected && SaveFileNames.Num() > 0)
	{
		UE::MetaHuman::Private::SaveConfig(Config.Get(), SaveFileNames[0]);
	}
}

void SMetaHumanCalibrationGeneratorWindow::OnDetailsPropertyChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	if (InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationGeneratorConfig, BoardPatternWidth) ||
		InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationGeneratorConfig, BoardPatternHeight) ||
		InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationGeneratorConfig, BoardSquareSize))
	{
		CalibrationGenerator->Reset(Config.Get(), CaptureData.Get());
	}
}

void SMetaHumanCalibrationGeneratorWindow::Execute()
{
	AsyncTask(ENamedThreads::AnyThread,
			  [this]()
			  {
				  CalibrationGenerator->Process(CaptureData.Get(), Options.Get());
			  });
}

void SMetaHumanCalibrationGeneratorWindow::RegisterImageViewerTabSpawner(TSharedRef<FTabManager> InTabManager, const TSharedRef<FWorkspaceItem> InWorkspaceItem)
{
	const auto& ImageViewerTabSpawner = [this](const FSpawnTabArgs& SpawnTabArgs) -> TSharedRef<SDockTab>
		{
			const TSharedRef<SDockTab> DockTab = SNew(SDockTab)
				.Label(LOCTEXT("ImageViewerTabLabel", "Image Viewer"))
				.CanEverClose(false)
				.OnCanCloseTab_Lambda([]()
									  {
										  return false;
									  });

			ImageViewer = SNew(SMetaHumanCalibrationImageViewer, SpawnTabArgs.GetOwnerWindow(), DockTab)
				.Style(Style)
				.Options(Options)
				.FrameSelected(this, &SMetaHumanCalibrationGeneratorWindow::OnFrameSelectionChanged);

			DockTab->SetContent(
				ImageViewer.ToSharedRef()
			);

			return DockTab;
		};

	FTabSpawnerEntry& TabSpawnerEntry = InTabManager->RegisterTabSpawner(UE::MetaHuman::Private::ImageViewerTabName, FOnSpawnTab::CreateLambda(ImageViewerTabSpawner))
		.SetDisplayName(LOCTEXT("ImageViewerTabSpawner", "Image Viewer Sources"));

	InWorkspaceItem->AddItem(TabSpawnerEntry.AsShared());
}

#undef LOCTEXT_NAMESPACE