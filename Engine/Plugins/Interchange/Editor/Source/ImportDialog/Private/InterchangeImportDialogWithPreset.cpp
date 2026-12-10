// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeImportDialogWithPreset.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "InterchangeManager.h"
#include "InterchangeImportDialogLog.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "SInterchangeImportDialogWithPreset.h"
#include "Widgets/SWindow.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeImportDialogWithPreset)

namespace UE::Interchange::ImportDialog
{
	float GetMinSizeX() { return 800.f; }
	float GetMinSizeY() { return 600.f; }

	const FVector2D& DefaultClientSize()
	{
		static FVector2D DefaultClientSize(1000.0, 650.0);
		return DefaultClientSize;
	}

	const FString& GetSizeXUid()
	{
		static FString SizeXStr = TEXT("SizeX");
		return SizeXStr;
	}

	const FString& GetSizeYUid()
	{
		static FString SizeYStr = TEXT("SizeY");
		return SizeYStr;
	}

	// Kept separate from the generic Interchange dialog section since both dialogs use the same window UIDs,
	// and a size saved for one dialog's layout would otherwise be restored onto the other.
	const TCHAR* GetConfigSection()
	{
		return TEXT("InterchangeImportDialogWithPresetOptions");
	}

	void RestoreClientSize(FVector2D& OutClientSize, const FString& WindowsUniqueID)
	{
		if (GConfig->DoesSectionExist(GetConfigSection(), GEditorPerProjectIni))
		{
			FString SizeXUid = WindowsUniqueID + GetSizeXUid();
			FString SizeYUid = WindowsUniqueID + GetSizeYUid();
			GConfig->GetDouble(GetConfigSection(), *SizeXUid, OutClientSize.X, GEditorPerProjectIni);
			GConfig->GetDouble(GetConfigSection(), *SizeYUid, OutClientSize.Y, GEditorPerProjectIni);
		}
	}

	void BackupClientSize(SWindow* Window, const FString& WindowsUniqueID)
	{
		if (!Window)
		{
			return;
		}

		// Need to convert it back so that on creating the window, it will appropriately adjust for DPI scale.
		const FVector2D ClientSize = FVector2D(Window->GetClientSizeInScreen() / Window->GetDPIScaleFactor());

		FString SizeXUid = WindowsUniqueID + GetSizeXUid();
		FString SizeYUid = WindowsUniqueID + GetSizeYUid();
		GConfig->SetDouble(GetConfigSection(), *SizeXUid, ClientSize.X, GEditorPerProjectIni);
		GConfig->SetDouble(GetConfigSection(), *SizeYUid, ClientSize.Y, GEditorPerProjectIni);
	}

	FString GetWindowsUID(bool bSceneImport, bool bInvokedThroughTestPlan)
	{
		if (bInvokedThroughTestPlan)
		{
			return TEXT("TestPlanConfigurationDialog");
		}

		if (bSceneImport)
		{
			return TEXT("ImportSceneDialog");
		}

		return TEXT("ImportContentDialog");
	}

	FText GetWindowTitle(bool bIsSceneImport, bool bIsReimport, bool bInvokedThroughTestPlan)
	{
		if (bInvokedThroughTestPlan)
		{
			return NSLOCTEXT("Interchange", "PipelineConfigurationGenericTitlePipelineConfiguration", "Pipeline Configuration");
		}

		if (bIsReimport)
		{
			return NSLOCTEXT("Interchange", "PipelineConfigurationGenericTitleReimportContent", "Reimport Content");
		}

		if (bIsSceneImport)
		{
			return NSLOCTEXT("Interchange", "PipelineConfigurationGenericTitleScene", "Import Scene");
		}

		return NSLOCTEXT("Interchange", "PipelineConfigurationGenericTitleContent", "Import Content");
	}
}

EInterchangePipelineConfigurationDialogResult UInterchangeImportDialogWithPreset::ShowPipelineConfigurationDialogInternal(TSharedPtr<UE::Interchange::FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper)
{
	using namespace UE::Interchange::ImportDialog;

	if (!AsyncHelper.IsValid() || !AsyncHelper->HasValidSourceState())
	{
		return EInterchangePipelineConfigurationDialogResult::Cancel;
	}

	TSharedPtr<SWindow> ParentWindow;
	if (IMainFrameModule* MainFrame = FModuleManager::LoadModulePtr<IMainFrameModule>("MainFrame"))
	{
		ParentWindow = MainFrame->GetParentWindow();
	}

	const bool bIsSceneImport = AsyncHelper->TaskData.ImportType == UE::Interchange::EImportType::ImportType_Scene;
	const FString WindowDialogUid = GetWindowsUID(bIsSceneImport, /* bInvokedThroughTestPlan = */false);
	FVector2D ClientSize = DefaultClientSize();
	RestoreClientSize(ClientSize, WindowDialogUid);

	TSharedRef<SWindow> Window = SNew(SWindow)
		.ClientSize(FVector2f(ClientSize))
		.MinWidth(GetMinSizeX())
		.MinHeight(GetMinSizeY())
		.Title(GetWindowTitle(bIsSceneImport, AsyncHelper->TaskData.bIsReimport, /* bInvokedThroughTestPlan = */false));

	TSharedRef<SInterchangeImportDialogWithPreset> ImportWidget = SNew(SInterchangeImportDialogWithPreset)
		.OwnerWindow(Window)
		.AsyncHelper(AsyncHelper);

	Window->SetContent(ImportWidget);

	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([WindowDialogUid](const TSharedRef<SWindow>& WindowMoved)
		{
			BackupClientSize(&WindowMoved.Get(), WindowDialogUid);
		}));

	if (!ImportWidget->LaunchImport())
	{
		if (AsyncHelper->SourceDatas[0])
		{
			UE_LOGF(LogInterchangeImportDialog, Warning, "Import Dialog: Couldn't launch the import of %ls, import cancelled.", *AsyncHelper->SourceDatas[0]->GetFilename());
		}
		else
		{
			UE_LOGF(LogInterchangeImportDialog, Warning, "Import Dialog: Couldn't launch the import, import cancelled.");
		}
			
		return EInterchangePipelineConfigurationDialogResult::Cancel;
	}

	constexpr bool bIsImportDialogNonModal = false;
	FSlateApplication::Get().AddModalWindow(Window, ParentWindow, bIsImportDialogNonModal);

	if (GEditor && !ImportWidget->GetSavedPresetAssets().IsEmpty())
	{
		GEditor->SyncBrowserToObjects(ImportWidget->GetSavedPresetAssets());
	}

	if (ImportWidget->GetImportStatus() == EImportStatus::ImportRequested)
	{
		return ImportWidget->UseSameSettingsForAll() ? EInterchangePipelineConfigurationDialogResult::ImportAll : EInterchangePipelineConfigurationDialogResult::Import;
	}

	return EInterchangePipelineConfigurationDialogResult::Cancel;
}
