// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaNavigationToolProvider.h"
#include "AvaSequence.h"
#include "AvaSequencer.h"
#include "AvaSequencerUtils.h"
#include "Engine/Level.h"
#include "IAvaSceneInterface.h"
#include "IAvaSequenceProvider.h"
#include "ISequencer.h"
#include "ISettingsModule.h"
#include "ISourceControlModule.h"
#include "Commands/AvaSequencerCommands.h"
#include "DragDrop/NavigationToolAvaSequenceDropHandler.h"
#include "Framework/Commands/GenericCommands.h"
#include "NavigationTool/Columns/AvaNavigationToolStatusColumn.h"
#include "NavigationTool/NavigationToolAvaSequence.h"
#include "Settings/AvaSequencerSettings.h"
#include "Tools/NavigationTool/Columns/NavigationToolColorColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolColumnExtender.h"
#include "Tools/NavigationTool/Columns/NavigationToolCommentColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolHBiasColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolInTimeColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolItemsColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolLabelColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolLengthColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolLockColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolMarkerVisibilityColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolOutTimeColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolPlayheadColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolRevisionControlColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolStartFrameOffsetColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolTakeColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolDeactiveStateColumn.h"
#include "Tools/NavigationTool/Filters/Filters/NavigationToolBuiltInFilterParams.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/ItemActions/NavigationToolAddItem.h"
#include "Tools/NavigationTool/Items/NavigationToolItemParameters.h"
#include "Tools/NavigationTool/NavigationToolSettings.h"

#define LOCTEXT_NAMESPACE "AvaNavigationToolProvider"

namespace UE::AvaSequencer
{

const FName FAvaNavigationToolProvider::Identifier = TEXT("MotionDesign");

const FText FAvaNavigationToolProvider::MotionDesignColumnViewName = LOCTEXT("MotionDesignColumnViewName", "Motion Design");

const FName FAvaNavigationToolProvider::ToolbarSectionName = TEXT("MotionDesign");
const FName FAvaNavigationToolProvider::ContextMenuSectionName = TEXT("MotionDesignActions");

FAvaNavigationToolProvider::FAvaNavigationToolProvider(const TSharedRef<FAvaSequencer>& InAvaSequencer)
	: WeakAvaSequencer(InAvaSequencer)
	, ToolCommands(MakeShared<FUICommandList>())
{
}

FName FAvaNavigationToolProvider::GetIdentifier() const
{
	return Identifier;
}

TSet<TSubclassOf<UMovieSceneSequence>> FAvaNavigationToolProvider::GetSupportedSequenceClasses() const
{
	return { UAvaSequence::StaticClass() };
}

FText FAvaNavigationToolProvider::GetDefaultColumnView() const
{
	return MotionDesignColumnViewName;
}

FNavigationToolSaveState* FAvaNavigationToolProvider::GetSaveState(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const
{
#if WITH_EDITOR
	if (IAvaSceneInterface* const AvaScene = GetSceneInterface(InTool))
	{
		return &AvaScene->GetNavigationToolSaveState();
	}
#endif
	return nullptr;
}

void FAvaNavigationToolProvider::SetSaveState(const UE::Sequencer::NavigationTool::INavigationTool& InTool, const FNavigationToolSaveState& InSaveState) const
{
#if WITH_EDITOR
	if (IAvaSceneInterface* const AvaScene = GetSceneInterface(InTool))
	{
		AvaScene->GetNavigationToolSaveState() = InSaveState;
	}
#endif
}

void FAvaNavigationToolProvider::BindCommands(const TSharedRef<FUICommandList>& InCommandList)
{
	const TSharedPtr<FAvaSequencer> AvaSequencer = WeakAvaSequencer.Pin();
	if (!AvaSequencer.IsValid())
	{
		return;
	}

	InCommandList->Append(ToolCommands);

	const TSharedRef<FAvaSequencer> AvaSequencerRef = AvaSequencer.ToSharedRef();
	const FAvaSequencerCommands& AvaSequencerCommands = FAvaSequencerCommands::Get();
	const FGenericCommands& GenericCommands = FGenericCommands::Get();

	ToolCommands->MapAction(GenericCommands.Duplicate
		, FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::DuplicateSequences)
		, FCanExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::CanDuplicateSequences));

	ToolCommands->MapAction(GenericCommands.Delete
		, FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::DeleteSequence)
		, FCanExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::CanDeleteSequence));

	ToolCommands->MapAction(GenericCommands.Rename
		, FExecuteAction::CreateSP(this, &FAvaNavigationToolProvider::RelabelSequence)
		, FCanExecuteAction::CreateSP(this, &FAvaNavigationToolProvider::CanRelabelSequence));

	ToolCommands->MapAction(AvaSequencerCommands.AddNew
		, FExecuteAction::CreateSP(this, &FAvaNavigationToolProvider::AddSequenceToSelection)
		, FCanExecuteAction::CreateSP(this, &FAvaNavigationToolProvider::CanAddSequenceToSelection));

	ToolCommands->MapAction(AvaSequencerCommands.PlaySelected
		, FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::PlaySequences)
		, FCanExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::CanPlaySequences));

	ToolCommands->MapAction(AvaSequencerCommands.ContinueSelected
		, FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::ContinueSequences)
		, FCanExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::CanContinueSequences));

	ToolCommands->MapAction(AvaSequencerCommands.StopSelected
		, FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::StopSequences)
		, FCanExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::CanStopSequences));

	ToolCommands->MapAction(AvaSequencerCommands.ExportSequence
		, FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::ExportSequences)
		, FCanExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::CanExportSequences));

	ToolCommands->MapAction(AvaSequencerCommands.SpawnSequencePlayer
		, FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::SpawnPlayers)
		, FCanExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::CanSpawnPlayers));
}

void FAvaNavigationToolProvider::OnActivate()
{
	ExtendToolToolBar();
	ExtendToolItemContextMenu();

	//DragDropInitializedDelegate = UE::Sequencer::NavigationTool::FNavigationToolExtender::OnItemDragDropOpInitialized()
	//	.AddSP(this, &FAvaNavigationToolProvider::ExtendToolItemDragDropOp);
}

void FAvaNavigationToolProvider::OnDeactivate()
{
	RemoveToolToolBarExtension();
	RemoveToolItemContextMenuExtension();

	//UE::Sequencer::NavigationTool::FNavigationToolExtender::OnItemDragDropOpInitialized()
	//	.Remove(DragDropInitializedDelegate);
}

void FAvaNavigationToolProvider::OnExtendColumns(UE::Sequencer::NavigationTool::FNavigationToolColumnExtender& OutExtender)
{
	using namespace UE::Sequencer::NavigationTool;

	// Support built in columns
	OutExtender.AddColumn<FNavigationToolPlayheadColumn>();
	OutExtender.AddColumn<FNavigationToolDeactiveStateColumn>();
	OutExtender.AddColumn<FNavigationToolMarkerVisibilityColumn>();
	OutExtender.AddColumn<FNavigationToolLockColumn>();
	OutExtender.AddColumn<FNavigationToolColorColumn>();
	OutExtender.AddColumn<FNavigationToolLabelColumn>();
	OutExtender.AddColumn<FNavigationToolItemsColumn>();
	OutExtender.AddColumn<FNavigationToolInTimeColumn>();
	OutExtender.AddColumn<FNavigationToolOutTimeColumn>();
	OutExtender.AddColumn<FNavigationToolLengthColumn>();
	OutExtender.AddColumn<FNavigationToolHBiasColumn>();
	OutExtender.AddColumn<FNavigationToolStartFrameOffsetColumn>();
	OutExtender.AddColumn<FNavigationToolTakeColumn>();
	OutExtender.AddColumn<FNavigationToolCommentColumn>();

	ISourceControlModule& SourceControlModule = ISourceControlModule::Get();
	if (SourceControlModule.IsEnabled())
	{
		OutExtender.AddColumn<FNavigationToolRevisionControlColumn>();
	}

	// Add Motion Design specific columns
	OutExtender.AddColumn<FAvaNavigationToolStatusColumn>();

	FNavigationToolProvider::OnExtendColumns(OutExtender);
}

void FAvaNavigationToolProvider::OnExtendColumnViews(TSet<FNavigationToolColumnView>& OutColumnViews)
{
	using namespace UE::Sequencer::NavigationTool;

	FNavigationToolColumnView& MotionDesignColumnView = OutColumnViews
		.FindOrAdd(FNavigationToolColumnView(MotionDesignColumnViewName));

	MotionDesignColumnView.VisibleColumns =
		{
			FNavigationToolColorColumn::StaticColumnId(),
			FNavigationToolLabelColumn::StaticColumnId(),
			FNavigationToolItemsColumn::StaticColumnId(),
			FAvaNavigationToolStatusColumn::StaticColumnId()
		};

	FNavigationToolProvider::OnExtendColumnViews(OutColumnViews);
}

void FAvaNavigationToolProvider::OnExtendItemChildren(UE::Sequencer::NavigationTool::INavigationTool& InTool
	, const UE::Sequencer::NavigationTool::FNavigationToolItemPtr& InParentItem
	, TArray<UE::Sequencer::NavigationTool::FNavigationToolItemPtr>& OutChildren
	, const bool bInRecursive)
{
	using namespace UE::Sequencer::NavigationTool;

	FNavigationToolProvider::OnExtendItemChildren(InTool, InParentItem, OutChildren, bInRecursive);

	// Only extending root item
	if (InParentItem->GetItemId() != FNavigationToolItemId::RootId)
	{
		return;
	}

	IAvaSequenceProvider* const SequenceProvider = GetSequenceProvider(InTool);
	if (!SequenceProvider)
	{
		return;
	}

	TArray<TWeakObjectPtr<UAvaSequence>> RootWeakSequences = SequenceProvider->GetRootSequences();

	// Remove invalid sequences and sort
	RootWeakSequences.RemoveAll([](const TWeakObjectPtr<UAvaSequence>& InRoot)
		{
			return !InRoot.IsValid();
		});
	RootWeakSequences.Sort([](const TWeakObjectPtr<UAvaSequence>& InA, const TWeakObjectPtr<UAvaSequence>& InB)
		{
			return InA->GetDisplayName().CompareTo(InB->GetDisplayName()) > 0;
		});

	const TSharedRef<FAvaNavigationToolProvider> Provider = SharedThis(this);

	// Add child sequence items
	for (const TWeakObjectPtr<UAvaSequence>& RootSequenceWeak : RootWeakSequences)
	{
		UAvaSequence* const RootSequence = RootSequenceWeak.Get();
		if (IsValid(RootSequence))
		{
			const FNavigationToolItemPtr NewItem = InTool.FindOrAdd<FNavigationToolAvaSequence>(Provider
				, InParentItem, RootSequence);
			const FNavigationToolItemFlagGuard Guard(NewItem, ENavigationToolItemFlags::IgnorePendingKill);
			OutChildren.Add(NewItem);
			if (bInRecursive)
			{
				NewItem->FindChildren(OutChildren, bInRecursive);
			}
		}
	}
}

void FAvaNavigationToolProvider::OnExtendBuiltInFilters(TArray<FNavigationToolBuiltInFilterParams>& OutFilterParams)
{
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateSequenceFilter());
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateTrackFilter());
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateBindingFilter());
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateMarkerFilter());

	FNavigationToolProvider::OnExtendBuiltInFilters(OutFilterParams);
}

IAvaSceneInterface* FAvaNavigationToolProvider::GetSceneInterface(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const
{
	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		return FAvaSequencerUtils::GetSceneInterface(Sequencer.ToSharedRef());
	}
	return nullptr;
}

IAvaSequenceProvider* FAvaNavigationToolProvider::GetSequenceProvider(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const
{
	if (const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer())
	{
		return FAvaSequencerUtils::GetSequenceProvider(Sequencer.ToSharedRef());
	}
	return nullptr;
}

void FAvaNavigationToolProvider::ExtendToolToolBar()
{
	UToolMenu* const ToolMenu = UToolMenus::Get()->ExtendMenu(UE::Sequencer::NavigationTool::GetToolBarMenuName());
	if (!IsValid(ToolMenu))
	{
		return;
	}

	FToolMenuSection& MotionDesignSection = ToolMenu->FindOrAddSection(ToolbarSectionName);

	const FAvaSequencerCommands& AvaSequencerCommands = FAvaSequencerCommands::Get();
	const FName SequencerToolbarStyleName = TEXT("SequencerToolbar");

	FSlimHorizontalToolBarBuilder ToolBarBuilder(ToolCommands, FMultiBoxCustomization::None, nullptr, true);
	ToolBarBuilder.SetLabelVisibility(EVisibility::Collapsed);

	FToolMenuEntry SequenceAddNewEntry = FToolMenuEntry::InitToolBarButton(AvaSequencerCommands.AddNew
		, TAttribute<FText>(), TAttribute<FText>()
		, FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("AnimationEditor.SetKey")));
	SequenceAddNewEntry.StyleNameOverride = SequencerToolbarStyleName;
	SequenceAddNewEntry.SetCommandList(ToolCommands);
	MotionDesignSection.AddEntry(SequenceAddNewEntry);

	FToolMenuEntry SequencePlaySelectedEntry = FToolMenuEntry::InitToolBarButton(AvaSequencerCommands.PlaySelected
		, TAttribute<FText>(), TAttribute<FText>()
		, FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Toolbar.Play")));
	SequencePlaySelectedEntry.StyleNameOverride = SequencerToolbarStyleName;
	SequencePlaySelectedEntry.SetCommandList(ToolCommands);
	MotionDesignSection.AddEntry(SequencePlaySelectedEntry);

	FToolMenuEntry SequenceContinueSelectedEntry = FToolMenuEntry::InitToolBarButton(AvaSequencerCommands.ContinueSelected
		, TAttribute<FText>(), TAttribute<FText>()
		, FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.JumpToEvent")));
	SequenceContinueSelectedEntry.StyleNameOverride = SequencerToolbarStyleName;
	SequenceContinueSelectedEntry.SetCommandList(ToolCommands);
	MotionDesignSection.AddEntry(SequenceContinueSelectedEntry);

	FToolMenuEntry SequenceStopSelectedEntry = FToolMenuEntry::InitToolBarButton(AvaSequencerCommands.StopSelected
		, TAttribute<FText>(), TAttribute<FText>()
		, FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Toolbar.Stop")));
	SequenceStopSelectedEntry.StyleNameOverride = SequencerToolbarStyleName;
	SequenceStopSelectedEntry.SetCommandList(ToolCommands);
	MotionDesignSection.AddEntry(SequenceStopSelectedEntry);
}

void FAvaNavigationToolProvider::ExtendToolItemContextMenu()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus)
	{
		return;
	}

	UToolMenu* const ExtendedMenu = ToolMenus->ExtendMenu(UE::Sequencer::NavigationTool::GetItemContextMenuName());
	if (!IsValid(ExtendedMenu))
	{
		return;
	}

	const FAvaSequencerCommands& SequencerCommands = FAvaSequencerCommands::Get();

	FToolMenuSection& MotionDesignSection = ExtendedMenu->FindOrAddSection(ContextMenuSectionName
		, LOCTEXT("MotionDesign", "Motion Design Actions")
		, FToolMenuInsert(TEXT("ToolActions"), EToolMenuInsertType::Before));

	MotionDesignSection.AddSubMenu(TEXT("ApplyPreset")
		, LOCTEXT("ApplyPresetLabel", "Apply Preset")
		, LOCTEXT("ApplyPresetTooltip", "Apply a Preset to the Selected Sequences")
		, FNewToolMenuDelegate::CreateSP(this, &FAvaNavigationToolProvider::GeneratePresetMenu));
	MotionDesignSection.AddMenuEntry(SequencerCommands.SpawnSequencePlayer);
	MotionDesignSection.AddMenuEntry(SequencerCommands.ExportSequence);

	const FGenericCommands& GenericCommands = FGenericCommands::Get();
	FToolMenuSection& GenericSection = ExtendedMenu->FindOrAddSection(TEXT("GenericActions"), LOCTEXT("GenericActionsHeader", "Generic Actions"));

	GenericSection.AddMenuEntry(GenericCommands.Duplicate);
	GenericSection.AddMenuEntry(GenericCommands.Delete);
	GenericSection.AddMenuEntry(GenericCommands.Rename);
}

void FAvaNavigationToolProvider::RemoveToolToolBarExtension()
{
	UToolMenu* const Menu = UToolMenus::Get()->FindMenu(UE::Sequencer::NavigationTool::GetToolBarMenuName());
	if (IsValid(Menu))
	{
		Menu->RemoveSection(ToolbarSectionName);
	}
}

void FAvaNavigationToolProvider::RemoveToolItemContextMenuExtension()
{
	UToolMenu* const Menu = UToolMenus::Get()->FindMenu(UE::Sequencer::NavigationTool::GetItemContextMenuName());
	if (IsValid(Menu))
	{
		Menu->RemoveSection(ContextMenuSectionName);
	}
}

void FAvaNavigationToolProvider::ExtendToolItemDragDropOp(UE::Sequencer::NavigationTool::FNavigationToolItemDragDropOp& InDragDropOp)
{
	InDragDropOp.AddDropHandler<UE::Sequencer::NavigationTool::FNavigationToolAvaSequenceDropHandler>(WeakAvaSequencer);
}

void FAvaNavigationToolProvider::OnSequenceAdded(UAvaSequence* const InAvaSequence)
{
	const TSharedPtr<FAvaSequencer> AvaSequencer = StaticCastSharedPtr<FAvaSequencer>(WeakAvaSequencer.Pin());
	if (!AvaSequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = AvaSequencer->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<UE::Sequencer::NavigationTool::INavigationTool> NavigationTool = Sequencer->GetNavigationTool();
	if (!NavigationTool.IsValid())
	{
		return;
	}

	NavigationTool->RequestRefresh();
}

void FAvaNavigationToolProvider::GeneratePresetMenu(UToolMenu* const InToolMenu)
{
	const UAvaSequencerSettings* const SequencerSettings = GetDefault<UAvaSequencerSettings>();
	if (!IsValid(SequencerSettings))
	{
		return;
	}

	const TSharedPtr<FAvaSequencer> AvaSequencer = WeakAvaSequencer.Pin();
	if (!AvaSequencer.IsValid())
	{
		return;
	}

	const TSharedRef<FAvaSequencer> AvaSequencerRef = AvaSequencer.ToSharedRef();

	// Default Presets
	const TConstArrayView<FAvaSequencePreset> DefaultPresets = SequencerSettings->GetDefaultSequencePresets();
	if (!DefaultPresets.IsEmpty())
	{
		FToolMenuSection& DefaultPresetSection = InToolMenu->FindOrAddSection(TEXT("DefaultPresets"), LOCTEXT("DefaultPresetsLabel", "Default Presets"));
		for (const FAvaSequencePreset& Preset : DefaultPresets)
		{
			DefaultPresetSection.AddMenuEntry(Preset.PresetName
				, FText::FromName(Preset.PresetName)
				, FText::FromName(Preset.PresetName)
				, FSlateIcon()
				, FToolUIActionChoice(FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::ApplyDefaultPresetToSelection, Preset.PresetName)));
		}
	}

	// Custom Presets
	const TSet<FAvaSequencePreset>& CustomPresets = SequencerSettings->GetCustomSequencePresets();
	if (!CustomPresets.IsEmpty())
	{
		FToolMenuSection& CustomPresetSection = InToolMenu->FindOrAddSection(TEXT("CustomPresets"), LOCTEXT("CustomPresetsLabel", "Custom Presets"));
		for (const FAvaSequencePreset& Preset : CustomPresets)
		{
			CustomPresetSection.AddMenuEntry(Preset.PresetName
				, FText::FromName(Preset.PresetName)
				, FText::FromName(Preset.PresetName)
				, FSlateIcon()
				, FToolUIActionChoice(FExecuteAction::CreateSP(AvaSequencerRef, &FAvaSequencer::ApplyCustomPresetToSelection, Preset.PresetName)));
		}
	}

	// Settings
	FToolMenuSection& SettingsSection = InToolMenu->FindOrAddSection(TEXT("Settings"));
	SettingsSection.AddSeparator(NAME_None);
	SettingsSection.AddMenuEntry(TEXT("OpenSettings")
		, LOCTEXT("OpenSettingsLabel", "Open Settings")
		, LOCTEXT("OpenSettingsTooltip", "Opens the Settings to customize the sequence presets")
		, FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Settings")
		, FExecuteAction::CreateLambda([]
		{
			ISettingsModule& SettingsModule = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"));
			const UAvaSequencerSettings* const AvaSequencerSettings = GetDefault<UAvaSequencerSettings>();
			if (IsValid(AvaSequencerSettings))
			{
				SettingsModule.ShowViewer(AvaSequencerSettings->GetContainerName(), AvaSequencerSettings->GetCategoryName(), AvaSequencerSettings->GetSectionName());
			}
		}));
}

bool FAvaNavigationToolProvider::CanRelabelSequence() const
{
	using namespace UE::Sequencer::NavigationTool;

	const TSharedPtr<IAvaSequencer> AvaSequencer = WeakAvaSequencer.Pin();
	if (!AvaSequencer.IsValid())
	{
		return false;
	}

	const TSharedPtr<INavigationTool> NavigationTool = AvaSequencer->GetSequencer()->GetNavigationTool();
	if (!NavigationTool.IsValid())
	{
		return false;
	}

	const TArray<FNavigationToolItemPtr> SelectedItems = NavigationTool->GetSelectedItems();

	return SelectedItems.Num() == 1 && AvaSequencer->GetProvider().CanEditOrPlaySequences();
}

void FAvaNavigationToolProvider::RelabelSequence()
{
	using namespace UE::Sequencer::NavigationTool;

	const TSharedPtr<IAvaSequencer> AvaSequencer = WeakAvaSequencer.Pin();
	if (!AvaSequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<INavigationTool> NavigationTool = AvaSequencer->GetSequencer()->GetNavigationTool();
	if (!NavigationTool.IsValid())
	{
		return;
	}

	const TArray<FNavigationToolItemPtr> SelectedItems = NavigationTool->GetSelectedItems();
	if (SelectedItems.Num() != 1)
	{
		return;
	}

	const FNavigationToolAvaSequence* const AvaSequenceItem = SelectedItems[0]->CastTo<FNavigationToolAvaSequence>();
	if (!AvaSequenceItem)
	{
		return;
	}

	// @Todo: Implement BeginRename function in base classes
	//AvaSequenceItem->BeginRename();
}

bool FAvaNavigationToolProvider::CanAddSequenceToSelection() const
{
	using namespace UE::Sequencer::NavigationTool;

	const TSharedPtr<IAvaSequencer> AvaSequencer = WeakAvaSequencer.Pin();
	if (!AvaSequencer.IsValid())
	{
		return false;
	}

	const TSharedPtr<INavigationTool> NavigationTool = AvaSequencer->GetSequencer()->GetNavigationTool();
	if (!NavigationTool.IsValid())
	{
		return false;
	}

	const TArray<FNavigationToolItemPtr> SelectedItems = NavigationTool->GetSelectedItems();

	return SelectedItems.Num() <= 1 && AvaSequencer->GetProvider().CanEditOrPlaySequences();
}

void FAvaNavigationToolProvider::AddSequenceToSelection()
{
	using namespace UE::Sequencer::NavigationTool;

	const TSharedPtr<FAvaSequencer> AvaSequencer = WeakAvaSequencer.Pin();
	if (!AvaSequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<INavigationTool> NavigationTool = AvaSequencer->GetSequencer()->GetNavigationTool();
	if (!NavigationTool.IsValid())
	{
		return;
	}

	TSharedPtr<FNavigationToolAvaSequence> ParentSequenceItem;
	UAvaSequence* ParentSequence = nullptr;

	const TArray<FNavigationToolItemPtr> SelectedItems = NavigationTool->GetSelectedItems();
	if (SelectedItems.Num() == 1)
	{
		if (FNavigationToolAvaSequence* const AvaSequenceItem = SelectedItems[0]->CastTo<FNavigationToolAvaSequence>())
		{
			ParentSequenceItem = SharedThis(AvaSequenceItem);
			ParentSequence = AvaSequenceItem->GetAvaSequence();
		}
	}

	UAvaSequence* const NewSequence = AvaSequencer->AddSequence(ParentSequence);
	if (!IsValid(NewSequence))
	{
		return;
	}

	FNavigationToolAddItemParams AddChildItemParams;
	AddChildItemParams.Item = NavigationTool->FindOrAdd<FNavigationToolAvaSequence>(SharedThis(this)
		, AddChildItemParams.RelativeItem, NewSequence);
	AddChildItemParams.RelativeItem = ParentSequenceItem.IsValid()
		? ParentSequenceItem.ToSharedRef() : NavigationTool->GetTreeRoot();
	AddChildItemParams.RelativeDropZone = EItemDropZone::OntoItem;
	AddChildItemParams.Flags = ENavigationToolAddItemFlags::Select | ENavigationToolAddItemFlags::Transact;
	AddChildItemParams.SelectionFlags = ENavigationToolItemSelectionFlags::SignalSelectionChange
		| ENavigationToolItemSelectionFlags::ScrollIntoView;

	NavigationTool->EnqueueItemAction<FNavigationToolAddItem>(AddChildItemParams);
}

} // UE::AvaSequencer

#undef LOCTEXT_NAMESPACE
