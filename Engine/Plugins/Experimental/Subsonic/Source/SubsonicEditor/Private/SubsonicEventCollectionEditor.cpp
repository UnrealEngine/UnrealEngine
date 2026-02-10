// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionEditor.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicEventCollection.h"

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	namespace EventCollectionEditorPrivate
	{
		const FName TabName_Details = "SubsonicEventCollectionEditor_Details";
	} // namespace EventCollectionEditorPrivate

	const FName FEventCollectionEditor::EditorName = "SubsonicEventCollectionEditor";

	void FEventCollectionEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu_SubsonicEventCollectionEditor", "Subsonic EventCollection Editor"));

		FDetailsViewArgs Args;
		Args.bHideSelectionTip = true;
		Args.NotifyHook = this;

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		TSharedRef<IDetailsView> NewDetailsView = PropertyModule.CreateDetailView(Args);

		InTabManager->RegisterTabSpawner(EventCollectionEditorPrivate::TabName_Details, FOnSpawnTab::CreateLambda([NewDetailsView](const FSpawnTabArgs& Args)
			{
				return SNew(SDockTab).Label(LOCTEXT("SubsonicEventCollectionDetailsTitle", "Details"))[ NewDetailsView ];
			}))
			.SetDisplayName(LOCTEXT("DetailsTab", "Details"))
			.SetGroup(WorkspaceMenuCategory.ToSharedRef())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

		DetailsView = NewDetailsView;

		FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	}

	void FEventCollectionEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

		InTabManager->UnregisterTabSpawner(EventCollectionEditorPrivate::TabName_Details);
	}

	FEventCollectionEditor::~FEventCollectionEditor()
	{
		if (GEditor)
		{
			GEditor->UnregisterForUndo(this);
		}
	}

	void FEventCollectionEditor::Init(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UE::Subsonic::USubsonicEventCollection& InEventCollection)
	{
		// Support undo/redo
		InEventCollection.SetFlags(RF_Transactional);

		if (GEditor)
		{
			GEditor->RegisterForUndo(this);
		}

		DetailsStack = FTabManager::NewStack()
			->SetSizeCoefficient(0.50f)
			->SetHideTabWell(false)
			->AddTab(EventCollectionEditorPrivate::TabName_Details, ETabState::OpenedTab);

		const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout("Standalone_SubsonicEventCollectionEditor_Layout_v1")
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
							->AddTab(EventCollectionEditorPrivate::TabName_Details, ETabState::OpenedTab)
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
				FName("SubsonicEventCollectionEditorApp"),
				StandaloneDefaultLayout,
				bCreateDefaultStandaloneMenu,
				bCreateDefaultToolbar,
				&InEventCollection,
				bToolbarFocusable,
				bUseSmallToolbarIcons);
		}

		if (DetailsView.IsValid())
		{
			DetailsView->SetObject(&InEventCollection);
		}

		RegenerateMenusAndToolbars();
	}

	UE::Subsonic::USubsonicEventCollection* FEventCollectionEditor::GetEventCollection() const
	{
		return Cast<USubsonicEventCollection>(GetEditingObject());
	}

	FName FEventCollectionEditor::GetToolkitFName() const
	{
		return FEventCollectionEditor::EditorName;
	}

	FText FEventCollectionEditor::GetBaseToolkitName() const
	{
		return LOCTEXT("AppLabel", "Subsonic Event Collection Editor");
	}

	FString FEventCollectionEditor::GetWorldCentricTabPrefix() const
	{
		return LOCTEXT("WorldCentricTabPrefix", "Subsonic Event Collection ").ToString();
	}

	FLinearColor FEventCollectionEditor::GetWorldCentricTabColorScale() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			return Style->GetColor("SubsonicEventCollection.Color");
		}

		return FLinearColor(0.3f, 0.2f, 0.5f, 0.5f);
	}

	const FSlateBrush* FEventCollectionEditor::GetDefaultTabIcon() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			if (const FSlateBrush* Brush = Style->GetBrush("SubsonicEventCollectionEditor_Icon"))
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

	FLinearColor FEventCollectionEditor::GetDefaultTabColor() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			return Style->GetColor("SubsonicEventCollection.Color");
		}

		return FAssetEditorToolkit::GetDefaultTabColor();
	}

	FName FEventCollectionEditor::GetEditorName() const
	{
		return FEventCollectionEditor::EditorName;
	}

	void FEventCollectionEditor::PostUndo(bool bSuccess)
	{
		FSlateApplication::Get().DismissAllMenus();
		FEditorUndoClient::PostUndo(bSuccess);
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE // SubsonicEditor
