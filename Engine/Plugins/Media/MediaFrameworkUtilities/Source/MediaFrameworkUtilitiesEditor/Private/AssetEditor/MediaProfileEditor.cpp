// Copyright Epic Games, Inc. All Rights Reserved.


#include "MediaProfileEditor.h"

#include "PropertyEditorModule.h"
#include "SMediaProfileSourcesTreeView.h"
#include "Modules/ModuleManager.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "MediaProfileEditor"

const FName FMediaProfileEditor::AppName =  FName(TEXT("MediaProfileEditor"));
const FName FMediaProfileEditor::MediaOutputTabId =  FName(TEXT("MediaOutput"));
const FName FMediaProfileEditor::MediaTreeTabId =  FName(TEXT("MediaTree"));
const FName FMediaProfileEditor::DetailsTabId =  FName(TEXT("Details"));
const FName FMediaProfileEditor::TimecodeTabId =  FName(TEXT("Timecode"));

TSharedRef<FMediaProfileEditor> FMediaProfileEditor::CreateMediaProfileEditor(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UMediaProfile* InMediaProfile)
{
	TSharedRef<FMediaProfileEditor> NewEditor = MakeShared<FMediaProfileEditor>();
	NewEditor->Initialize(Mode, InitToolkitHost, InMediaProfile);
	return NewEditor;
}

void FMediaProfileEditor::Initialize(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UMediaProfile* InMediaProfile)
{
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseOtherEditors(InMediaProfile, this);
	MediaProfileBeingEdited = InMediaProfile;

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DatabaseDetailsArgs;
	DetailsView = PropertyModule.CreateDetailView(DatabaseDetailsArgs);
	DetailsView->SetObject(InMediaProfile);
	
	const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout("Standalone_MediaProfileEditor_Layout")
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.8f)
					->SetHideTabWell(true)
					->AddTab(MediaOutputTabId, ETabState::OpenedTab)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(0.2f)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.4f)
						->AddTab(MediaTreeTabId, ETabState::OpenedTab)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.6f)
						->AddTab(DetailsTabId, ETabState::OpenedTab)
						->AddTab(TimecodeTabId, ETabState::OpenedTab)
					)
				)
			)
		);

	const bool bCreateDefaultStandaloneMenu = true;
	const bool bCreateDefaultToolbar = true;
	InitAssetEditor(Mode, InitToolkitHost, AppName, StandaloneDefaultLayout, bCreateDefaultStandaloneMenu, bCreateDefaultToolbar, InMediaProfile);

	// TODO: Not sure this is the best place for this, but for now, when we open a media profile, automatically make it the active media profile
	IMediaProfileManager::Get().SetCurrentMediaProfile(InMediaProfile);
}

void FMediaProfileEditor::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenuCategory", "Media Profile Editor"));
	
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(MediaOutputTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_MediaOutput))
		.SetDisplayName(LOCTEXT("MediaOutputTabDisplayName", "Media Output"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(MediaTreeTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_MediaTree))
		.SetDisplayName(LOCTEXT("MediaTreeTabDisplayName", "Media"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_Details))
		.SetDisplayName(LOCTEXT("DetailsTabDisplayName", "Details"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

	InTabManager->RegisterTabSpawner(TimecodeTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_Timecode))
		.SetDisplayName(LOCTEXT("TimecodeTabDisplayName", "Timecode/Genlock"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());
}

void FMediaProfileEditor::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner(MediaOutputTabId);
	InTabManager->UnregisterTabSpawner(MediaTreeTabId);
	InTabManager->UnregisterTabSpawner(DetailsTabId);
	InTabManager->UnregisterTabSpawner(TimecodeTabId);
}

FName FMediaProfileEditor::GetToolkitFName() const
{
	return FName("MediaProfileEditor");
}

FText FMediaProfileEditor::GetBaseToolkitName() const
{
	return LOCTEXT("MediaProfileEditorLabel", "Media Profile Editor");
}

FText FMediaProfileEditor::GetToolkitName() const
{
	return FText::FromString(MediaProfileBeingEdited->GetName());
}

FText FMediaProfileEditor::GetToolkitToolTipText() const
{
	return FAssetEditorToolkit::GetToolTipTextForObject(MediaProfileBeingEdited);
}

FString FMediaProfileEditor::GetWorldCentricTabPrefix() const
{
	return TEXT("MediaProfileEditor");
}

FLinearColor FMediaProfileEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor::White;
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_MediaOutput(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("MediaOutputTabLabel", "Media Output"))
		[
			SNullWidget::NullWidget
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_MediaTree(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("MediaTreeTabLabel", "Media"))
		[
			SNew(SMediaProfileSourcesTreeView, MediaProfileBeingEdited)
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_Details(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("DetailsTabLabel", "Details"))
		[
			DetailsView.ToSharedRef()
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_Timecode(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("TimecodeTabLabel", "Timecode/Genlock"))
		[
			SNullWidget::NullWidget
		];
}

#undef LOCTEXT_NAMESPACE
