// Copyright Epic Games, Inc. All Rights Reserved.

/**
* Control Rig Edit Mode Toolkit
*/
#include "EditMode/ControlRigEditModeToolkit.h"

#include "ControlRigEditModeCommands.h"
#include "AnimDetails/AnimDetailsProxyManager.h"
#include "AnimDetails/Views/SAnimDetailsView.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "EditorModes.h"
#include "Toolkits/BaseToolkit.h"
#include "EditorModeManager.h"
#include "EditMode/SControlRigEditModeTools.h"
#include "EditMode/ControlRigEditMode.h"
#include "Modules/ModuleManager.h"
#include "EditMode/SControlRigBaseListWidget.h"
#include "EditMode/SControlRigSnapper.h"
#include "Tools/SMotionTrailOptions.h"
#include "Toolkits/AssetEditorModeUILayer.h"
#include "Widgets/Docking/SDockTab.h"
#include "EditMode/ControlRigEditModeSettings.h"
#include "EditMode/SControlRigOutliner.h"
#include "EditMode/SControlRigSpacePicker.h"
#include "LevelEditor.h"
#include "PropertyEditorModule.h"
#include "SLevelViewport.h"
#include "Models/RigSelectionViewModel.h"
#include "Sequencer/AnimLayers/SAnimLayers.h"
#include "Sequencer/AnimLayers/AnimLayers.h"
#include "Sequencer/SelectionSets/SSelectionSets.h"
#include "Sequencer/SelectionSets/SelectionSets.h"
#include "Tools/MotionTrailOptions.h"
#include "UObject/WeakObjectPtr.h"


class SAnimDetailsView;
namespace UE::ControlRigEditor
{
	class SAnimDetailsView;
}

#define LOCTEXT_NAMESPACE "FControlRigEditModeToolkit"

namespace 
{
	static const FName AnimationName(TEXT("Animation")); 
	const TArray<FName> AnimationPaletteNames = { AnimationName };
}

bool FControlRigEditModeToolkit::bMotionTrailsOn = false;
bool FControlRigEditModeToolkit::bAnimLayerTabOpen = false;
bool FControlRigEditModeToolkit::bPoseTabOpen = false;
bool FControlRigEditModeToolkit::bSnapperTabOpen = false;
bool FControlRigEditModeToolkit::bTweenOpen = false;
bool FControlRigEditModeToolkit::bConstraintsOpen = false;
bool FControlRigEditModeToolkit::bSelectionSetsOpen = false;


const FName FControlRigEditModeToolkit::PoseTabName = FName(TEXT("PoseTab"));
const FName FControlRigEditModeToolkit::MotionTrailTabName = FName(TEXT("MotionTrailTab"));
const FName FControlRigEditModeToolkit::SnapperTabName = FName(TEXT("SnapperTab"));
const FName FControlRigEditModeToolkit::AnimLayerTabName = FName(TEXT("AnimLayerTab"));
const FName FControlRigEditModeToolkit::TweenOverlayName = FName(TEXT("TweenOverlay"));
const FName FControlRigEditModeToolkit::ConstrainingTabName = FName(TEXT("ConstrainingTab"));

#if SELECTION_SETS_AS_TAB

const FName FControlRigEditModeToolkit::SelectionSetsTabName = FName(TEXT("SelectionSets"));

#else

const FName FControlRigEditModeToolkit::SelectionSetsOverlayName = FName(TEXT("SelectionSets"));

#endif
const FName FControlRigEditModeToolkit::OutlinerTabName = FName(TEXT("ControlRigOutlinerTab"));
const FName FControlRigEditModeToolkit::DetailsTabName = FName(TEXT("ControlRigDetailsTab"));
const FName FControlRigEditModeToolkit::SpacePickerTabName = FName(TEXT("ControlRigSpacePicker"));

TSharedPtr<UE::ControlRigEditor::SAnimDetailsView> FControlRigEditModeToolkit::Details = nullptr;
TSharedPtr<SControlRigOutliner> FControlRigEditModeToolkit::Outliner = nullptr;

FControlRigEditModeToolkit::~FControlRigEditModeToolkit()
{
	if (ModeTools)
	{
		ModeTools->Cleanup();
	}
}

void FControlRigEditModeToolkit::Init(const TSharedPtr<IToolkitHost>& InitToolkitHost)
{
	SAssignNew(ModeTools, SControlRigEditModeTools, SharedThis(this), EditMode);

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;

	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.bSearchInitialKeyFocus = false;
	DetailsViewArgs.DefaultsOnlyVisibility = EEditDefaultsOnlyNodeVisibility::Automatic;
	DetailsViewArgs.bShowOptions = false;
	DetailsViewArgs.bAllowMultipleTopLevelObjects = true;

	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	FModeToolkit::Init(InitToolkitHost);
}

void FControlRigEditModeToolkit::GetToolPaletteNames(TArray<FName>& InPaletteName) const
{
	InPaletteName = AnimationPaletteNames;
}

FText FControlRigEditModeToolkit::GetToolPaletteDisplayName(FName PaletteName) const
{
	if (PaletteName == AnimationName)
	{
		return FText::FromName(AnimationName);
	}
	return FText();
}

void FControlRigEditModeToolkit::BuildToolPalette(FName PaletteName, class FToolBarBuilder& ToolBarBuilder)
{
	if (PaletteName == AnimationName)
	{
		ModeTools->CustomizeToolBarPalette(ToolBarBuilder);
	}
}

void FControlRigEditModeToolkit::OnToolPaletteChanged(FName PaletteName)
{

}

void FControlRigEditModeToolkit::TryInvokeToolkitUI(const FName InName)
{
	TSharedPtr<FAssetEditorModeUILayer> ModeUILayerPtr = ModeUILayer.Pin();

	if (InName == MotionTrailTabName)
	{
		FTabId TabID(MotionTrailTabName);
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(TabID, false /*bIsActive*/);
	}
	else if (InName == AnimLayerTabName)
	{
		FTabId TabID(AnimLayerTabName);
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(TabID, false /*bIsActive*/);
	}
	else if (InName == PoseTabName)
	{
		FTabId TabID(PoseTabName);
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(TabID, false /*bIsActive*/);
	}
	else if (InName == SnapperTabName)
	{
		FTabId TabID(SnapperTabName);
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(TabID, false /*bIsActive*/);
	}
	else if (InName == OutlinerTabName)
	{
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(UAssetEditorUISubsystem::TopRightTabID);
	}
	else if (InName == SpacePickerTabName)
	{
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(UAssetEditorUISubsystem::BottomLeftTabID);
	}
	else if (InName == DetailsTabName)
	{
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(UAssetEditorUISubsystem::BottomRightTabID);
	}
	else if (InName == TweenOverlayName)
	{
		TweenOverlayManager->ToggleVisibility();
	}
	else if (InName == ConstrainingTabName)
	{
		ConstrainToolsManager->ToggleVisibility();
	}

#if SELECTION_SETS_AS_TAB
	else if (InName == SelectionSetsTabName)
	{
		FTabId TabID(SelectionSetsTabName);
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(TabID, false /*bIsActive*/);
	}
#else
	else if (InName == SelectionSetsOverlayName)
	{
		SelectionSetsOverlayManager->ToggleVisibility();
	}
#endif
	
}

bool FControlRigEditModeToolkit::IsToolkitUIActive(const FName InName) const
{
	if (InName == TweenOverlayName)
	{
		return TweenOverlayManager->IsShowingWidget();
	}
#if SELECTION_SETS_AS_TAB == 0
	else if (InName == SelectionSetsOverlayName)
	{
		return SelectionSetsOverlayManager->IsShowingWidget();
	}
#endif

	if (InName == ConstrainingTabName)
	{
		return ConstrainToolsManager->IsShowingWidget();
	}

	TSharedPtr<FAssetEditorModeUILayer> ModeUILayerPtr = ModeUILayer.Pin();
	return ModeUILayerPtr->GetTabManager()->FindExistingLiveTab(FTabId(InName)).IsValid();
}

void FControlRigEditModeToolkit::OnControlsChanged(TConstArrayView<TWeakObjectPtr<UControlRig>> InControlRigs) const
{
	if (SelectionViewModel)
	{
		SelectionViewModel->RefreshSubscriptions(InControlRigs);
	}
}

FText FControlRigEditModeToolkit::GetActiveToolDisplayName() const
{
	return ModeTools->GetActiveToolName();
}

FText FControlRigEditModeToolkit::GetActiveToolMessage() const
{

	return ModeTools->GetActiveToolMessage();
}

TSharedRef<SDockTab> SpawnPoseTab(const FSpawnTabArgs& Args, TWeakPtr<FControlRigEditModeToolkit> SharedToolkit)
{
	return SNew(SDockTab)
		[
			SNew(SControlRigBaseListWidget)
			.InSharedToolkit(SharedToolkit)
		];
}

TSharedRef<SDockTab> SpawnSnapperTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		[
			SNew(SControlRigSnapper)
		];
}

TSharedRef<SDockTab> SpawnMotionTrailTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		[
			SNew(SMotionTrailOptions)
		];
}

#if SELECTION_SETS_AS_TAB
	TSharedRef<SDockTab> SpawnSelectionSetsTab(const FSpawnTabArgs& Args, FControlRigEditMode* InEditorMode)
	{
		return SNew(SDockTab)
			[
				SNew(SSelectionSets, *InEditorMode)
			];
	}
#endif
TSharedRef<SDockTab> SpawnAnimLayerTab(const FSpawnTabArgs& Args, FControlRigEditMode* InEditorMode)
{
	return SNew(SDockTab)
		[
			SNew(SAnimLayers, *InEditorMode)
		];
}

TSharedRef<SDockTab> SpawnOutlinerTab(const FSpawnTabArgs& Args, FControlRigEditMode* InEditorMode)
{
	return SNew(SDockTab)
		[
			SAssignNew(FControlRigEditModeToolkit::Outliner, SControlRigOutliner, *InEditorMode)
		];
}

TSharedRef<SDockTab> SpawnDetailsTab(const FSpawnTabArgs& Args, FControlRigEditMode* InEditorMode)
{
	UAnimDetailsProxyManager* ProxyManager = InEditorMode ? InEditorMode->GetAnimDetailsProxyManager() : nullptr;

	if (ProxyManager)
	{
		ProxyManager->SetSuspended(false);

		const TWeakObjectPtr<UAnimDetailsProxyManager> WeakProxyManager = ProxyManager;
		return SNew(SDockTab)
			.OnTabClosed_Lambda([WeakProxyManager](TSharedRef<SDockTab> InTab)
				{
					if (WeakProxyManager.IsValid())
					{
						// For performance reasons, suspend the anim details proxy manager while its view is not spawned
						WeakProxyManager->SetSuspended(true);
					}
				})
			[
				SAssignNew(FControlRigEditModeToolkit::Details, UE::ControlRigEditor::SAnimDetailsView)
			];
	}
	else
	{
		return SNew(SDockTab)
			[
				SNullWidget::NullWidget
			];
	}
}

void FControlRigEditModeToolkit::RequestModeUITabs()
{
	FModeToolkit::RequestModeUITabs();
	if (ModeUILayer.IsValid())
	{
		TSharedPtr<FAssetEditorModeUILayer> ModeUILayerPtr = ModeUILayer.Pin();
		TSharedRef<FWorkspaceItem> MenuGroup = ModeUILayerPtr->GetModeMenuCategory().ToSharedRef();

		FMinorTabConfig DetailTabInfo;
		DetailTabInfo.OnSpawnTab = FOnSpawnTab::CreateStatic(&SpawnDetailsTab, &EditMode);
		DetailTabInfo.TabLabel = LOCTEXT("ControlRigDetailTab", "Anim Details");
		DetailTabInfo.TabTooltip = LOCTEXT("ControlRigDetailTabTooltip", "Show Details For Selected Controls.");
		ModeUILayerPtr->SetModePanelInfo(UAssetEditorUISubsystem::BottomRightTabID, DetailTabInfo);

		FMinorTabConfig OutlinerTabInfo;
		OutlinerTabInfo.OnSpawnTab = FOnSpawnTab::CreateStatic(&SpawnOutlinerTab, &EditMode);
		OutlinerTabInfo.TabLabel = LOCTEXT("AnimationOutlinerTab", "Anim Outliner");
		OutlinerTabInfo.TabTooltip = LOCTEXT("AnimationOutlinerTabTooltip", "Control Rig Controls");
		ModeUILayerPtr->SetModePanelInfo(UAssetEditorUISubsystem::TopRightTabID, OutlinerTabInfo);
		/* doesn't work as expected
		FMinorTabConfig SpawnSpacePickerTabInfo;
		SpawnSpacePickerTabInfo.OnSpawnTab = FOnSpawnTab::CreateStatic(&SpawnSpacePickerTab, &EditMode);
		SpawnSpacePickerTabInfo.TabLabel = LOCTEXT("ControlRigSpacePickerTab", "Control Rig Space Picker");
		SpawnSpacePickerTabInfo.TabTooltip = LOCTEXT("ControlRigSpacePickerTabTooltip", "Control Rig Space Picker");
		ModeUILayerPtr->SetModePanelInfo(UAssetEditorUISubsystem::TopLeftTabID, SpawnSpacePickerTabInfo);
		*/

		ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(SnapperTabName);
		ModeUILayerPtr->GetTabManager()->RegisterTabSpawner(SnapperTabName, FOnSpawnTab::CreateStatic(&SpawnSnapperTab))
			.SetDisplayName(LOCTEXT("ControlRigSnapperTab", "Control Rig Snapper"))
			.SetTooltipText(LOCTEXT("ControlRigSnapperTabTooltip", "Snap child objects to a parent object over a set of frames."))
			.SetGroup(MenuGroup)
			.SetIcon(FSlateIcon(TEXT("ControlRigEditorStyle"), TEXT("ControlRig.SnapperTool")));
		ModeUILayerPtr->GetTabManager()->RegisterDefaultTabWindowSize(SnapperTabName, FVector2D(300, 325));

		ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(PoseTabName);

		TWeakPtr<FControlRigEditModeToolkit> WeakToolkit = SharedThis(this);
		ModeUILayerPtr->GetTabManager()->RegisterTabSpawner(PoseTabName, FOnSpawnTab::CreateLambda([WeakToolkit](const FSpawnTabArgs& Args)
		{
			return SpawnPoseTab(Args, WeakToolkit);
		}))
			.SetDisplayName(LOCTEXT("ControlRigPoseTab", "Control Rig Pose"))
			.SetTooltipText(LOCTEXT("ControlRigPoseTabTooltip", "Show Poses."))
			.SetGroup(MenuGroup)
			.SetIcon(FSlateIcon(TEXT("ControlRigEditorStyle"), TEXT("ControlRig.PoseTool")));
		ModeUILayerPtr->GetTabManager()->RegisterDefaultTabWindowSize(PoseTabName, FVector2D(675, 625));

		ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(MotionTrailTabName);
		ModeUILayerPtr->GetTabManager()->RegisterTabSpawner(MotionTrailTabName, FOnSpawnTab::CreateStatic(&SpawnMotionTrailTab))
			.SetDisplayName(LOCTEXT("MotionTrailTab", "Motion Trail"))
			.SetTooltipText(LOCTEXT("MotionTrailTabTooltip", "Display motion trails for animated objects."))
			.SetGroup(MenuGroup)
			.SetIcon(FSlateIcon(TEXT("ControlRigEditorStyle"), TEXT("ControlRig.EditableMotionTrails")));
		ModeUILayerPtr->GetTabManager()->RegisterDefaultTabWindowSize(MotionTrailTabName, FVector2D(425, 575));

		ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(AnimLayerTabName);
		ModeUILayerPtr->GetTabManager()->RegisterTabSpawner(AnimLayerTabName, FOnSpawnTab::CreateStatic(&SpawnAnimLayerTab,&EditMode))
			.SetDisplayName(LOCTEXT("AnimLayerTab", "Anim Layers"))
			.SetTooltipText(LOCTEXT("AnimationLayerTabTooltip", "Animation layers"))
			.SetGroup(MenuGroup)
			.SetIcon(FSlateIcon(TEXT("ControlRigEditorStyle"), TEXT("ControlRig.AnimLayers")));
		ModeUILayerPtr->GetTabManager()->RegisterDefaultTabWindowSize(AnimLayerTabName, FVector2D(425, 200));

#if SELECTION_SETS_AS_TAB
		ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(SelectionSetsTabName);
		ModeUILayerPtr->GetTabManager()->RegisterTabSpawner(SelectionSetsTabName, FOnSpawnTab::CreateStatic(&SpawnSelectionSetsTab, &EditMode))
			.SetDisplayName(LOCTEXT("SelectionSetsTab", "Sets"))
			.SetTooltipText(LOCTEXT("SelectionSetsTabTooltip", "Selection Sets"))
			.SetGroup(MenuGroup)
			.SetIcon(FSlateIcon(TEXT("ControlRigEditorStyle"), TEXT("ControlRig.SelectionSet")));
		ModeUILayerPtr->GetTabManager()->RegisterDefaultTabWindowSize(SelectionSetsTabName, FVector2D(425, 200));

#endif


	}
};

void FControlRigEditModeToolkit::InvokeUI()
{
	FModeToolkit::InvokeUI();

	if (ModeUILayer.IsValid())
	{
		TSharedPtr<FAssetEditorModeUILayer> ModeUILayerPtr = ModeUILayer.Pin();
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(UAssetEditorUISubsystem::TopRightTabID);
		// doesn't work as expected todo ModeUILayerPtr->GetTabManager()->TryInvokeTab(UAssetEditorUISubsystem::TopLeftTabID);
		ModeUILayerPtr->GetTabManager()->TryInvokeTab(UAssetEditorUISubsystem::BottomRightTabID);

		SelectionViewModel = MakeShared<UE::ControlRigEditor::FRigSelectionViewModel>();
		
		TweenOverlayManager = MakeUnique<UE::ControlRigEditor::FTweenOverlayManager>(GetToolkitHost(), GetToolkitCommands(), SharedThis(&EditMode));
		if (bTweenOpen)
		{
			TweenOverlayManager->ShowWidget();
		}

		ConstrainToolsManager = MakeUnique<UE::ControlRigEditor::FConstrainToolsManager>(
			ModeUILayerPtr->GetTabManager().ToSharedRef(), EditMode, SelectionViewModel.ToSharedRef()
			);
	if (bConstraintsOpen)
		{
			ConstrainToolsManager->ShowWidget();
		}
#if SELECTION_SETS_AS_TAB
		if (bSelectionSetsOpen)
		{
			TryInvokeToolkitUI(SelectionSetsTabName);
		}
		/*
		else if (TSharedPtr<ISequencer> SequencerPtr = UAIESelectionSets::GetSequencerFromAsset())
		{
			//wasn't open but there are layers in open level sequence we try to open it
			if (UAIESelectionSets* SelectionSets = UAIESelectionSets::GetSelectionSets(SequencerPtr))
			{
				if (SelectionSets && SelectionSets->bOpenUIOnOpen)
				{
					TryInvokeToolkitUI(SelectionSetsTabName);
				}
			}
		}
		*/

#else
		SelectionSetsOverlayManager = MakeUnique<UE::AIE::FSelectionSetsOverlayManager>(GetToolkitHost(), GetToolkitCommands(), SharedThis(&EditMode));
		if (bSelectionSetsOpen)
		{
			SelectionSetsOverlayManager->ShowWidget();
		}
#endif		
		if (bAnimLayerTabOpen)
		{
			TryInvokeToolkitUI(AnimLayerTabName);
		}
		else if (TSharedPtr<ISequencer> SequencerPtr = UAnimLayers::GetSequencerFromAsset())
		{
			//wasn't open but there are layers in open level sequence we try to open it
			if (UAnimLayers* AnimLayers = UAnimLayers::GetAnimLayers(SequencerPtr.Get()))
			{
				if (AnimLayers && AnimLayers->bOpenUIOnOpen)
				{
					TryInvokeToolkitUI(AnimLayerTabName);
				}
			}
		}
		if (bSnapperTabOpen)
		{
			TryInvokeToolkitUI(SnapperTabName);
		}
		if (bPoseTabOpen)
		{
			TryInvokeToolkitUI(PoseTabName);
		}

		if (bMotionTrailsOn)
		{
			if (UMotionTrailToolOptions* Settings = GetMutableDefault<UMotionTrailToolOptions>())
			{
				Settings->bShowTrails = true;
				FPropertyChangedEvent ShowTrailEvent(UMotionTrailToolOptions::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMotionTrailToolOptions, bShowTrails)));
				Settings->PostEditChangeProperty(ShowTrailEvent);
			}
		}
	}	
}

void FControlRigEditModeToolkit::ShutdownUI()
{
	FModeToolkit::ShutdownUI();
	UnregisterAndRemoveFloatingTabs();
}

void FControlRigEditModeToolkit::UnregisterAndRemoveFloatingTabs()
{
	if (FSlateApplication::IsInitialized())
	{
		if (TweenOverlayManager)
		{
			bTweenOpen = TweenOverlayManager->IsShowingWidget();
			TweenOverlayManager.Reset();
		}

		if (ConstrainToolsManager)
		{
			bConstraintsOpen = ConstrainToolsManager->IsShowingWidget();
			ConstrainToolsManager.Reset();
		}
		
		SelectionViewModel.Reset();
#if SELECTION_SETS_AS_TAB == 0
		if (SelectionSetsOverlayManager)
		{
			bSelectionSetsOpen = SelectionSetsOverlayManager->IsShowingWidget();
			if (bSelectionSetsOpen)
			{
				SelectionSetsOverlayManager->DestroyWidget();
			}
			SelectionSetsOverlayManager.Reset();
		}
#endif
		
		if (ModeUILayer.IsValid())
		{
			TSharedPtr<FAssetEditorModeUILayer> ModeUILayerPtr = ModeUILayer.Pin();

			bMotionTrailsOn = false;
			if (UMotionTrailToolOptions* Settings = GetMutableDefault<UMotionTrailToolOptions>())
			{
				if (Settings->bShowTrails)
				{
					bMotionTrailsOn = true;
					Settings->bShowTrails = false;
					FPropertyChangedEvent ShowTrailEvent(UMotionTrailToolOptions::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMotionTrailToolOptions, bShowTrails)));
					Settings->PostEditChangeProperty(ShowTrailEvent);
				}
			}

			ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(MotionTrailTabName);
#if SELECTION_SETS_AS_TAB
			TSharedPtr<SDockTab> SelectionSetTab = ModeUILayerPtr->GetTabManager()->FindExistingLiveTab(FTabId(SelectionSetsTabName));
			if (SelectionSetTab)
			{
				bSelectionSetsOpen = true;
				SelectionSetTab->RequestCloseTab();
			}
			else
			{
				bSelectionSetsOpen = false;
			}
			if (TSharedPtr<ISequencer> SequencerPtr = UAIESelectionSets::GetSequencerFromAsset())
			{
				//wasn't open but there are layers in open level sequence we try to open it
				if (UAIESelectionSets* SelectionSets = UAIESelectionSets::GetSelectionSets(SequencerPtr))
				{
					/*
					if (SelectionSets && SelectionSets->bOpenUIOnOpen)
					{
						AnimLayers->bOpenUIOnOpen = bAnimLayerTabOpen;
					}
					*/
				}
			}
			ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(SelectionSetsTabName);

#endif
			TSharedPtr<SDockTab> AnimLayerTab = ModeUILayerPtr->GetTabManager()->FindExistingLiveTab(FTabId(AnimLayerTabName));
			if (AnimLayerTab)
			{
				bAnimLayerTabOpen = true;
				AnimLayerTab->RequestCloseTab();
			}
			else
			{
				bAnimLayerTabOpen = false;
			}
			if (TSharedPtr<ISequencer> SequencerPtr = UAnimLayers::GetSequencerFromAsset())
			{
				if (UAnimLayers* AnimLayers = UAnimLayers::GetAnimLayers(SequencerPtr.Get()))
				{
					AnimLayers->bOpenUIOnOpen = bAnimLayerTabOpen;
				}
			}
			ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(AnimLayerTabName);

			TSharedPtr<SDockTab> SnapperTab = ModeUILayerPtr->GetTabManager()->FindExistingLiveTab(FTabId(SnapperTabName));
			if (SnapperTab)
			{
				bSnapperTabOpen = true;
				SnapperTab->RequestCloseTab();
			}
			else
			{
				bSnapperTabOpen = false;
			}
			ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(SnapperTabName);
		
			TSharedPtr<SDockTab> PoseTab = ModeUILayerPtr->GetTabManager()->FindExistingLiveTab(FTabId(PoseTabName));
			if (PoseTab)
			{
				bPoseTabOpen = true;
				PoseTab->RequestCloseTab();
			}
			else
			{
				bPoseTabOpen = false;
			}
			ModeUILayerPtr->GetTabManager()->UnregisterTabSpawner(PoseTabName);
		}
	}
}

#undef LOCTEXT_NAMESPACE
