// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionEditor.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionViews.h"

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	namespace EventCollectionEditorPrivate
	{
		const FName TabName_Events = "SubsonicEventCollectionEditor_Events";
		const FName TabName_Parameters = "SubsonicEventCollectionEditor_Parameters";
	} // namespace EventCollectionEditorPrivate

	const FName FEventCollectionEditor::EditorName = "SubsonicEventCollectionEditor";

	void FEventCollectionEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu_SubsonicEventCollectionEditor", "Subsonic EventCollection Editor"));

		FDetailsViewArgs Args;
		Args.bHideSelectionTip = true;
		Args.NotifyHook = this;

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		EventsDetailsView = PropertyModule.CreateDetailView(Args);
		InTabManager->RegisterTabSpawner(EventCollectionEditorPrivate::TabName_Events, FOnSpawnTab::CreateLambda([ViewRef = EventsDetailsView.ToSharedRef()](const FSpawnTabArgs& Args)
			{
				return SNew(SDockTab).Label(LOCTEXT("SubsonicEventCollectionEventsTitle", "Events"))[ ViewRef ];
			}))
			.SetDisplayName(LOCTEXT("EventsTab", "Events"))
			.SetGroup(WorkspaceMenuCategory.ToSharedRef())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

		ParametersDetailsView = PropertyModule.CreateDetailView(Args);
		InTabManager->RegisterTabSpawner(EventCollectionEditorPrivate::TabName_Parameters, FOnSpawnTab::CreateLambda([ViewRef = ParametersDetailsView.ToSharedRef()](const FSpawnTabArgs& Args)
			{
				return SNew(SDockTab).Label(LOCTEXT("SubsonicEventCollectionParametersTitle", "Parameters"))[ ViewRef ];
			}))
			.SetDisplayName(LOCTEXT("ParametersTab", "Parameters"))
			.SetGroup(WorkspaceMenuCategory.ToSharedRef())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

		FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	}

	void FEventCollectionEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

		InTabManager->UnregisterTabSpawner(EventCollectionEditorPrivate::TabName_Events);
		InTabManager->UnregisterTabSpawner(EventCollectionEditorPrivate::TabName_Parameters);
	}

	FEventCollectionEditor::~FEventCollectionEditor()
	{
		if (GEditor)
		{
			GEditor->UnregisterForUndo(this);
		}
	}

	void FEventCollectionEditor::Init(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, USubsonicEventCollection& InEventCollection)
	{
		// Support undo/redo
		InEventCollection.SetFlags(RF_Transactional);

		if (GEditor)
		{
			GEditor->RegisterForUndo(this);
		}

		ParametersStack = FTabManager::NewStack()
			->SetSizeCoefficient(0.33f)
			->SetHideTabWell(true)
			->AddTab(EventCollectionEditorPrivate::TabName_Parameters, ETabState::OpenedTab);

		EventsStack = FTabManager::NewStack()
			->SetSizeCoefficient(0.67f)
			->SetHideTabWell(true)
			->AddTab(EventCollectionEditorPrivate::TabName_Events, ETabState::OpenedTab);

		const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout("Standalone_SubsonicEventCollectionEditor_Layout_v2")
			->AddArea
			(
				FTabManager::NewPrimaryArea()
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					ParametersStack.ToSharedRef()
				)
				->Split
				(
					EventsStack.ToSharedRef()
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

		USubsonicEventCollection* EventCollection = CastChecked<USubsonicEventCollection>(GetEditingObject());
		if (EventsDetailsView.IsValid())
		{
			EventsView.Reset(NewObject<USubsonicEventsView>());
			EventsView->SetCollection(EventCollection);
			EventsDetailsView->SetObject(EventsView.Get());
		}

		if (ParametersDetailsView.IsValid())
		{
			ParametersView.Reset(NewObject<USubsonicParametersView>());
			ParametersView->SetCollection(EventCollection);
			ParametersDetailsView->SetObject(ParametersView.Get());
		}

		RegenerateMenusAndToolbars();
	}

	USubsonicEventCollection* FEventCollectionEditor::GetEventCollection() const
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
