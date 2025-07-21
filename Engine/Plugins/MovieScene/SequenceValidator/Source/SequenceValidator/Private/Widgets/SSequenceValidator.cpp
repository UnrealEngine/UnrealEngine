// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SSequenceValidator.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Views/ITypedTableView.h"
#include "IContentBrowserSingleton.h"
#include "MovieSceneSequence.h"
#include "SequenceValidatorCommands.h"
#include "SequenceValidatorStyle.h"
#include "ToolMenus.h"
#include "Validation/SequenceValidator.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SSequenceValidatorQueue.h"
#include "Widgets/SSequenceValidatorResults.h"
#include "Widgets/SSequenceValidatorRules.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "SSequenceValidator"

namespace UE::Sequencer
{

const FName SSequenceValidator::WindowName(TEXT("SequenceValidator"));
const FName SSequenceValidator::MenubarName(TEXT("SequenceValidator.Menubar"));
const FName SSequenceValidator::ToolbarName(TEXT("SequenceValidator.Toolbar"));

void SSequenceValidator::RegisterTabSpawners()
{
	TSharedRef<FSequenceValidatorStyle> ValidatorStyle = FSequenceValidatorStyle::Get();

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		SSequenceValidator::WindowName,
		FOnSpawnTab::CreateStatic(&SSequenceValidator::SpawnSequenceValidator)
	)
	.SetDisplayName(LOCTEXT("TabDisplayName", "Sequence Validator"))
	.SetTooltipText(LOCTEXT("TabTooltipText", "Open the Sequence Validator tab."))
	.SetIcon(FSlateIcon(ValidatorStyle->GetStyleSetName(), "SequenceValidator.TabIcon"))
	.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCinematicsCategory())
	.SetCanSidebarTab(false);
}

TSharedRef<SDockTab> SSequenceValidator::SpawnSequenceValidator(const FSpawnTabArgs& Args)
{
	auto NomadTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.Label(LOCTEXT("TabTitle", "Sequence Validator"));

	TSharedRef<SWidget> MainWidget = SNew(SSequenceValidator);
	NomadTab->SetContent(MainWidget);
	return NomadTab;
}

void SSequenceValidator::UnregisterTabSpawners()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(SSequenceValidator::WindowName);
	}
}

void SSequenceValidator::Construct(const FArguments& InArgs)
{
	Validator = MakeShared<FSequenceValidator>();

	// Setup commands.
	const FSequenceValidatorCommands& Commands = FSequenceValidatorCommands::Get();
	TSharedRef<FUICommandList> CommandList = MakeShareable(new FUICommandList);
	CommandList->MapAction(
			Commands.StartValidation,
			FExecuteAction::CreateSP(this, &SSequenceValidator::StartValidation),
			FCanExecuteAction::CreateSP(this, &SSequenceValidator::CanStartValidation));

	// Build all UI elements.
	TSharedRef<SWidget> MenubarContents = ConstructMenubar();
	TSharedRef<SWidget> ToolbarContents = ConstructToolbar(CommandList);

	// Main layout.
	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			MenubarContents
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			ToolbarContents
		]
		+SVerticalBox::Slot()
		.Padding(2.0)
		.FillHeight(1.f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			+SSplitter::Slot()
			[
				SAssignNew(QueueWidget, SSequenceValidatorQueue)
				.Validator(Validator)
			]
			+SSplitter::Slot()
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				+SSplitter::Slot()
				[
					SAssignNew(RulesWidget, SSequenceValidatorRules)
					.Validator(Validator)
				]
				+SSplitter::Slot()
				[
					SAssignNew(ResultsWidget, SSequenceValidatorResults)
					.Validator(Validator)
				]
			]
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			[
				SNew(STextBlock)
				.Text(this, &SSequenceValidator::GetValidationStatusText)
			]
		]
	];
}

TSharedRef<SWidget> SSequenceValidator::ConstructMenubar()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus->IsMenuRegistered(SSequenceValidator::MenubarName))
	{
		FToolMenuOwnerScoped ToolMenuOwnerScope(this);

		UToolMenu* Menubar = ToolMenus->RegisterMenu(
				SSequenceValidator::MenubarName, NAME_None, EMultiBoxType::MenuBar);
	}

	FToolMenuContext MenubarContext;
	return ToolMenus->GenerateWidget(SSequenceValidator::MenubarName, MenubarContext);
}

TSharedRef<SWidget> SSequenceValidator::ConstructToolbar(TSharedRef<FUICommandList> InCommandList)
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus->IsMenuRegistered(SSequenceValidator::ToolbarName))
	{
		FToolMenuOwnerScoped ToolMenuOwnerScope(this);

		UToolMenu* Toolbar = ToolMenus->RegisterMenu(
				SSequenceValidator::ToolbarName, NAME_None, EMultiBoxType::SlimHorizontalToolBar);

		const FSequenceValidatorCommands& Commands = FSequenceValidatorCommands::Get();
		TSharedRef<FSequenceValidatorStyle> ValidatorStyle = FSequenceValidatorStyle::Get();

		FToolMenuSection& QueueSection = Toolbar->FindOrAddSection(TEXT("Queue"));
		QueueSection.AddEntry(FToolMenuEntry::InitComboButton(
			TEXT("Add"),
			FUIAction(),
			FNewToolMenuWidget::CreateStatic(&SSequenceValidator::GenerateAddSequenceMenu),
			LOCTEXT("AddSequence_Label", "Add"),
			LOCTEXT("AddSequence_ToolTip", "Add a sequence to the queue"),
			FSlateIcon(ValidatorStyle->GetStyleSetName(), "SequenceValidator.QueueSequence")
		));

		FToolMenuSection& ValidationSection = Toolbar->FindOrAddSection(TEXT("Validation"));
		ValidationSection.AddEntry(FToolMenuEntry::InitToolBarButton(Commands.StartValidation));
	}

	FToolMenuContext ToolbarContext(InCommandList, TSharedPtr<FExtender>());

	USequenceValidatorMenuContext* Context = NewObject<USequenceValidatorMenuContext>();
	Context->ValidatorWidget = SharedThis(this);
	ToolbarContext.AddObject(Context);

	return ToolMenus->GenerateWidget(SSequenceValidator::ToolbarName, ToolbarContext);
}

TSharedRef<SWidget> SSequenceValidator::GenerateAddSequenceMenu(const FToolMenuContext& Context)
{
	TSharedPtr<SSequenceValidator> This;
	if (USequenceValidatorMenuContext* ValidatorContext = Context.FindContext<USequenceValidatorMenuContext>())
	{
		This = ValidatorContext->ValidatorWidget.Pin();
	}

	if (!This)
	{
		return SNullWidget::NullWidget;
	}

	FAssetPickerConfig PickerConfig;
	PickerConfig.bAllowNullSelection = false;
	PickerConfig.bFocusSearchBoxWhenOpened = true;
	PickerConfig.Filter.bRecursiveClasses = true;
	PickerConfig.Filter.ClassPaths.Add(UMovieSceneSequence::StaticClass()->GetClassPathName());
	PickerConfig.SelectionMode = ESelectionMode::Single;
	PickerConfig.InitialAssetViewType = EAssetViewType::List;
	PickerConfig.OnAssetSelected = FOnAssetSelected::CreateSP(This.Get(), &SSequenceValidator::OnAddSequence);
	PickerConfig.OnAssetsActivated = FOnAssetsActivated::CreateSP(This.Get(), &SSequenceValidator::OnAddSequences);

	return IContentBrowserSingleton::Get().CreateAssetPicker(PickerConfig);
}

void SSequenceValidator::OnAddSequence(const FAssetData& SelectedAsset)
{
	if (UMovieSceneSequence* Sequence = Cast<UMovieSceneSequence>(SelectedAsset.GetAsset()))
	{
		Validator->Queue(Sequence);
	}

	QueueWidget->RequestListRefresh();
}

void SSequenceValidator::OnAddSequences(const TArray<FAssetData>& ActivatedAssets, EAssetTypeActivationMethod::Type ActivationMethod)
{
	for (const FAssetData& AssetData : ActivatedAssets)
	{
		if (UMovieSceneSequence* Sequence = Cast<UMovieSceneSequence>(AssetData.GetAsset()))
		{
			Validator->Queue(Sequence);
		}
	}

	QueueWidget->RequestListRefresh();
}

void SSequenceValidator::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (bWaitingForValidationToFinish && !Validator->IsValidating())
	{
		bWaitingForValidationToFinish = false;

		ResultsWidget->RequestListRefresh();
	}
}

void SSequenceValidator::StartValidation()
{
	bWaitingForValidationToFinish = true;
	Validator->StartValidation();
}

bool SSequenceValidator::CanStartValidation() const
{
	return !Validator->IsValidating();
}

EVisibility SSequenceValidator::GetValidationStatusVisibility() const
{
	return Validator->IsValidating() ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SSequenceValidator::GetValidationStatusText() const
{
	return Validator->IsValidating() ? 
		FText::Format(LOCTEXT("ValidationStatus_Running", "Validating {0} sequences..."), Validator->GetQueue().Num()) :
		LOCTEXT("ValidationStatus_Waiting", "Ready to validate");
}

}  // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE

