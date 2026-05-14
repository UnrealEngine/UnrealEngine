// Copyright Epic Games, Inc. All Rights Reserved.

#include "USDPregenInterchangeEditorModule.h"

#include "DesktopPlatformModule.h"
#include "EditorDirectories.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "UnrealUSDWrapper.h"
#include "USDPregenInterchangeModule.h"

#include "Engine/Engine.h"

#define LOCTEXT_NAMESPACE "USDPregenInterchangeEditor"

namespace UE::USDPregenInterchangeEditor::Private
{
	bool OpenUsdFileDialog(FString& OutSelectedFile)
	{
		IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
		if (!DesktopPlatform)
		{
			return false;
		}

		static FString LastDirectory = FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_IMPORT);
		TArray<FString> OpenedFiles;

		TArray<FString> TextExtensions;
		TArray<FString> BinaryExtensions;
		UnrealUSDWrapper::GetNativeFileFormats(TextExtensions, BinaryExtensions);

		TArray<FString> AllExtensions;
		AllExtensions.Append(TextExtensions);
		AllExtensions.Append(BinaryExtensions);

		FString JoinedExtensions = FString::Join(AllExtensions, TEXT(";*."));
		FString FileTypes = FString::Printf(TEXT("USD Files (*.%s)|*.%s"), *JoinedExtensions, *JoinedExtensions);

		bool bOpened = DesktopPlatform->OpenFileDialog(
			FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
			TEXT("Select USD file for Pregen Import"),
			LastDirectory,
			TEXT(""),
			FileTypes,
			EFileDialogFlags::None,
			OpenedFiles
		);

		if (!bOpened || OpenedFiles.IsEmpty())
		{
			return false;
		}

		OutSelectedFile = OpenedFiles[0];
		LastDirectory = FPaths::GetPath(OutSelectedFile);
		FEditorDirectories::Get().SetLastDirectory(ELastDirectory::GENERIC_IMPORT, LastDirectory);
		return true;
	}

	void OnPregenImportClicked()
	{
		FString SelectedFile;
		if (!OpenUsdFileDialog(SelectedFile))
		{
			return;
		}

		FPregenImportOptions ImportOptions;
		ImportOptions.SourceFilePath = SelectedFile;
		ImportOptions.bAutomated = false;
		ImportOptions.bAutoSavePackages = false;
		FUSDPregenInterchangeModule::ImportFile(ImportOptions);
	}
}

void FUSDPregenInterchangeEditorModule::StartupModule()
{
	auto RegisterItems = []()
	{
		if (!IsRunningCommandlet() && UToolMenus::IsToolMenuUIEnabled())
		{
			UToolMenu* ContentMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar.AddQuickMenu");
			check(ContentMenu);

			FToolMenuSection& Section = ContentMenu->FindOrAddSection("ImportAssets");
			Section.InitSection("ImportAssets", LOCTEXT("ImportAssets_Label", "Import Assets"), FToolMenuInsert());
			Section.AddMenuEntry(
				TEXT("ImportPregen"),
				LOCTEXT("ImportPregenText", "USD Pregen Import"),
				LOCTEXT("ImportPregenTooltip", "Perform an import using the USD Pregen plugin via USD Interchange"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.USDStage"),
				FUIAction(FExecuteAction::CreateLambda(&UE::USDPregenInterchangeEditor::Private::OnPregenImportClicked))
			);
		}
	};

	if (GEngine)
	{
		RegisterItems();
	}
	else
	{
		FCoreDelegates::GetOnPostEngineInit().AddLambda(RegisterItems);
	}
}

void FUSDPregenInterchangeEditorModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FUSDPregenInterchangeEditorModule, USDPregenInterchangeEditor)
