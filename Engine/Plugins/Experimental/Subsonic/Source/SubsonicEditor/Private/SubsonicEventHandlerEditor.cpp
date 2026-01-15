// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventHandlerEditor.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicEventHandler.h"

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	namespace EventHandlerEditorPrivate
	{
		const FName TabName_Details = "SubsonicEventHandlerEditor_Details";
	} // namespace EventHandlerPrivate

	const FName FEventHandlerEditor::EditorName = "SubsonicEventHandlerEditor";

	void FEventHandlerEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu_SubsonicEventHandlerEditor", "Subsonic EventHandler Editor"));

		FDetailsViewArgs Args;
		Args.bHideSelectionTip = true;
		Args.NotifyHook = this;

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		TSharedRef<IDetailsView> NewDetailsView = PropertyModule.CreateDetailView(Args);

		InTabManager->RegisterTabSpawner(EventHandlerEditorPrivate::TabName_Details, FOnSpawnTab::CreateLambda([NewDetailsView](const FSpawnTabArgs& Args)
			{
				return SNew(SDockTab).Label(LOCTEXT("SubsonicEventHandlerDetailsTitle", "Details"))[ NewDetailsView ];
			}))
			.SetDisplayName(LOCTEXT("DetailsTab", "Details"))
			.SetGroup(WorkspaceMenuCategory.ToSharedRef())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

		DetailsView = NewDetailsView;

		FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	}

	void FEventHandlerEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

		InTabManager->UnregisterTabSpawner(EventHandlerEditorPrivate::TabName_Details);
	}

	FEventHandlerEditor::~FEventHandlerEditor()
	{
		if (GEditor)
		{
			GEditor->UnregisterForUndo(this);
		}
	}

	void FEventHandlerEditor::Init(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, USubsonicEventHandler& InEventHandler)
	{
		// Support undo/redo
		InEventHandler.SetFlags(RF_Transactional);

		if (GEditor)
		{
			GEditor->RegisterForUndo(this);
		}

		DetailsStack = FTabManager::NewStack()
			->SetSizeCoefficient(0.50f)
			->SetHideTabWell(false)
			->AddTab(EventHandlerEditorPrivate::TabName_Details, ETabState::OpenedTab);

		const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout("Standalone_SubsonicEventHandlerEditor_Layout_v1")
			->AddArea
			(
				FTabManager::NewPrimaryArea()
				->SetOrientation(Orient_Vertical)
				->Split(FTabManager::NewSplitter()
					->SetOrientation(Orient_Horizontal)
					->Split
					(
						FTabManager::NewSplitter()
						->SetSizeCoefficient(0.15f)
						->SetOrientation(Orient_Vertical)
						->Split
						(
							FTabManager::NewStack()
							->SetSizeCoefficient(0.25f)
							->SetHideTabWell(false)
							->AddTab(EventHandlerEditorPrivate::TabName_Details, ETabState::OpenedTab)
						)
					)
				)
			);

		{
			constexpr bool bCreateDefaultStandaloneMenu = true;
			constexpr bool bCreateDefaultToolbar = true;
			constexpr bool bToolbarFocusable = false;
			constexpr bool bUseSmallToolbarIcons = true;

			FAssetEditorToolkit::InitAssetEditor(
				Mode,
				InitToolkitHost,
				FName("SubsonicEventHandlerEditorApp"),
				StandaloneDefaultLayout,
				bCreateDefaultStandaloneMenu,
				bCreateDefaultToolbar,
				&InEventHandler,
				bToolbarFocusable,
				bUseSmallToolbarIcons);
		}

		if (DetailsView.IsValid())
		{
			DetailsView->SetObject(&InEventHandler);
		}

		RegenerateMenusAndToolbars();
	}

	USubsonicEventHandler* FEventHandlerEditor::GetEventHandler() const
	{
		return Cast<USubsonicEventHandler>(GetEditingObject());
	}

	FName FEventHandlerEditor::GetToolkitFName() const
	{
		return FEventHandlerEditor::EditorName;
	}

	FText FEventHandlerEditor::GetBaseToolkitName() const
	{
		return LOCTEXT("AppLabel", "Subsonic EventHandler Editor");
	}

	FString FEventHandlerEditor::GetWorldCentricTabPrefix() const
	{
		return LOCTEXT("WorldCentricTabPrefix", "Subsonic Event Handler ").ToString();
	}

	FLinearColor FEventHandlerEditor::GetWorldCentricTabColorScale() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			return Style->GetColor("SubsonicEventHandler.Color");
		}

		return FLinearColor(0.3f, 0.2f, 0.5f, 0.5f);
	}

	const FSlateBrush* FEventHandlerEditor::GetDefaultTabIcon() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			if (const FSlateBrush* Brush = Style->GetBrush("SubsonicEventHandlerEditor_Icon"))
			{
				return Brush;
			}
		}

		if (const FSlateBrush* NoBrush = FAppStyle::GetBrush("NoBrush"))
		{
			return NoBrush;
		}

		static const FSlateBrush NullBrush;
		return &NullBrush;
	}

	FLinearColor FEventHandlerEditor::GetDefaultTabColor() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			return Style->GetColor("SubsonicEventHandler.Color");
		}

		return FAssetEditorToolkit::GetDefaultTabColor();
	}

	FName FEventHandlerEditor::GetEditorName() const
	{
		return FEventHandlerEditor::EditorName;
	}

	void FEventHandlerEditor::PostUndo(bool bSuccess)
	{
		FSlateApplication::Get().DismissAllMenus();
		FEditorUndoClient::PostUndo(bSuccess);
	}
}
#undef LOCTEXT_NAMESPACE // SubsonicEditor
