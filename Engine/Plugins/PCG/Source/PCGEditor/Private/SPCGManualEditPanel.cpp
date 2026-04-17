// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPCGManualEditPanel.h"

#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGSettings.h"

#include "PCGComponentVisualizer.h"
#include "PCGEditorModule.h"
#include "PCGEditorStyle.h"

#include "Editor.h"
#include "UnrealEdGlobals.h"
#include "Editor/UnrealEdEngine.h"
#include "Overlay/SDraggableBoxOverlay.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBackgroundBlur.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "SPCGManualEditPanel"

void SPCGManualEditPanel::Construct(const FArguments& InArgs)
{
	Graph = InArgs._Graph;

	// Initialize delta type options
	DeltaTypeOptions = FPCGEditorModule::GetConstDeltaViewportExtensionRegistry().GetRegisteredDeltaTypes();

	ChildSlot
	[
		SNew(SVerticalBox)
		// Header with graph name
		+ SVerticalBox::Slot()
	   .AutoHeight()
	   .Padding(4.0f, 2.0f, 4.0f, 4.0f)
		[
			SNew(STextBlock)
		   .Text_Lambda([this]() -> FText
			{
				if (UPCGGraph* PCGGraph = Graph.Get())
				{
					return FText::Format(LOCTEXT("ManualEditHeaderFormat", "Viewport Editing ({0})"), FText::FromString(PCGGraph->GetName()));
				}
				else
				{
					return LOCTEXT("ManualEditHeaderNoGraph", "Viewport Editing");
				}
			})
		   .TextStyle(FAppStyle::Get(), "NormalText.Important")
		]
		// Node list
		+ SVerticalBox::Slot()
	   .FillHeight(1.0f)
	   .Padding(2.0f)
		[
			SAssignNew(NodeListView, SListView<TSharedPtr<FPCGManualEditNodeEntry>>)
		   .ListItemsSource(&NodeEntries)
		   .OnGenerateRow(this, &SPCGManualEditPanel::OnGenerateRow)
		   .OnSelectionChanged(this, &SPCGManualEditPanel::OnListSelectionChanged)
		   .SelectionMode(ESelectionMode::SingleToggle)
		]
		// Separator
		+ SVerticalBox::Slot()
	   .AutoHeight()
	   .Padding(4.0f, 2.0f)
		[
			SNew(SSeparator)
		   .Visibility_Lambda([this]()
			{
				return GetActiveNode() != nullptr ? EVisibility::Visible : EVisibility::Collapsed;
			})
		]
		// Configuration section (shown when a node is selected)
		+ SVerticalBox::Slot()
	   .AutoHeight()
	   .Padding(4.0f, 6.0f)
		[
			SAssignNew(ConfigurationSection, SVerticalBox)
		   .Visibility(EVisibility::Collapsed)
			// Delta Type row
			+ SVerticalBox::Slot()
		   .AutoHeight()
		   .Padding(0.0f, 2.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
			   .AutoWidth()
			   .VAlign(VAlign_Center)
			   .Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(STextBlock)
				   .Text(LOCTEXT("DeltaTypeLabel", "Delta Type:"))
				   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				]
				+ SHorizontalBox::Slot()
			   .FillWidth(1.0f)
			   .VAlign(VAlign_Center)
				[
					SNew(SComboButton)
				   .OnGetMenuContent(this, &SPCGManualEditPanel::GenerateDeltaTypeMenu)
				   .ButtonContent()
					[
						SNew(STextBlock)
					   .Text(this, &SPCGManualEditPanel::GetCurrentDeltaTypeLabel)
					   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					]
				]
			]
			// PRS signature checkboxes
			+ SVerticalBox::Slot()
		   .AutoHeight()
			[
				SAssignNew(SignatureSlot, SVerticalBox)
			   .Visibility(EVisibility::Collapsed)
			]
			// Dynamic extension widget slot
			+ SVerticalBox::Slot()
		   .AutoHeight()
			[
				SAssignNew(DeltaTypeWidgetSlot, SVerticalBox)
			]
		]
	];

	RefreshNodeList();
}

void SPCGManualEditPanel::RefreshNodeList()
{
	// Preserve current selection
	const UPCGNode* PreviouslySelectedNode = GetActiveNode();

	NodeEntries.Empty();

	const UPCGGraph* PCGGraph = Graph.Get();
	if (!PCGGraph)
	{
		if (NodeListView.IsValid())
		{
			NodeListView->RequestListRefresh();
		}
		return;
	}

	// @todo_pcg: GetNodes only returns top-level nodes.Investigate for subgraph support.
	const TArray<UPCGNode*>& Nodes = PCGGraph->GetNodes();

	for (const UPCGNode* Node : Nodes)
	{
		if (!Node || !Node->GetSettingsInterface())
		{
			continue;
		}

		const UPCGSettingsInterface* Settings = Node->GetSettingsInterface();

		const bool bIsMarked = Settings->bMarkedForManualEditing;
		const bool bIsTemporarilyMarked = Settings->bTemporaryManualEditingEnabled;

		// Only show nodes that are marked for editing or currently V-key activated
		if (!bIsMarked && !bIsTemporarilyMarked)
		{
			continue;
		}

		TSharedPtr<FPCGManualEditNodeEntry> Entry = MakeShared<FPCGManualEditNodeEntry>();
		Entry->Node = Node;
		Entry->bIsMarked = bIsMarked;
		Entry->bIsTemporary = bIsTemporarilyMarked && !bIsMarked;
		Entry->bIsActive = Settings->bTemporaryManualEditingEnabled;

		Entry->DisplayName = Node->GetNodeTitle(EPCGNodeTitleType::ListView);

		NodeEntries.Add(Entry);
	}

	if (NodeListView.IsValid())
	{
		NodeListView->RequestListRefresh();

		// Temporarily enabled nodes take priority for selection. Fall back to restoring the previous selection otherwise.
		TSharedPtr<FPCGManualEditNodeEntry> EntryToSelect;
		for (const TSharedPtr<FPCGManualEditNodeEntry>& Entry : NodeEntries)
		{
			if (Entry->bIsActive)
			{
				EntryToSelect = Entry;
				break;
			}

			if (!EntryToSelect && PreviouslySelectedNode && Entry->Node == PreviouslySelectedNode)
			{
				EntryToSelect = Entry;
			}
		}

		if (EntryToSelect)
		{
			EntryToSelect->bIsActive = true;
			NodeListView->SetSelection(EntryToSelect, ESelectInfo::Direct);
		}
	}

	UpdateConfigurationSection();
}

void SPCGManualEditPanel::OnListSelectionChanged(TSharedPtr<FPCGManualEditNodeEntry> SelectedEntry, const ESelectInfo::Type SelectInfo)
{
	if (SelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	const UPCGGraph* PCGGraph = Graph.Get();
	if (!PCGGraph)
	{
		return;
	}

	// SingleToggle fires with an invalid entry when the user clicks an already-selected node to deselect it.
	const bool bIsDeselection = !SelectedEntry.IsValid() || !SelectedEntry->Node.IsValid();

	// Clear any active visualizer selection before switching nodes, otherwise the proxy/gizmo from the old node
	// persists and attaches to the newly selected node's data.
	if (GUnrealEd)
	{
		if (TSharedPtr<FComponentVisualizer> Visualizer = GUnrealEd->FindComponentVisualizer(UPCGComponent::StaticClass()->GetFName()))
		{
			if (FPCGComponentVisualizer* PCGVisualizer = static_cast<FPCGComponentVisualizer*>(Visualizer.Get()))
			{
				PCGVisualizer->ClearActiveSelection();
			}
		}
	}

	// Activate the selected node
	if (!bIsDeselection)
	{
		OnNodeSelected.ExecuteIfBound(SelectedEntry->Node.Get());
	}

	// The user either clicked the temp node again, toggling it back off, or a different node, which will supercede it.
	for (const UPCGNode* Node : PCGGraph->GetNodes())
	{
		if (UPCGSettingsInterface* Settings = Node ? Node->GetSettingsInterface() : nullptr)
		{
			Settings->bTemporaryManualEditingEnabled = false;
		}
	}

	// Refresh entries to update active state
	RefreshNodeList();

	// Redraw viewports to trigger visualizer update
	if (GEditor)
	{
		GEditor->RedrawAllViewports();
	}
}

TSharedRef<ITableRow> SPCGManualEditPanel::OnGenerateRow(TSharedPtr<FPCGManualEditNodeEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable)
{
	// Active node: green, Marked but not active: light blue, Unmarked: default
	FLinearColor TextColor = FLinearColor::White;
	if (Entry->bIsActive)
	{
		TextColor = FLinearColor::Green;
	}
	else if (Entry->bIsMarked)
	{
		TextColor = FLinearColor(0.4f, 0.7f, 1.0f); // Light blue to match badge
	}

	TSharedPtr<STableRow<TSharedPtr<FPCGManualEditNodeEntry>>> Row;

	SAssignNew(Row, STableRow<TSharedPtr<FPCGManualEditNodeEntry>>, OwnerTable)
	[
		SNew(SHorizontalBox)
		// Node name
		+ SHorizontalBox::Slot()
	   .FillWidth(1.0f)
	   .VAlign(VAlign_Center)
	   .Padding(4.0f, 2.0f)
		[
			SNew(STextBlock)
		   .Text(Entry->DisplayName)
		   .ColorAndOpacity(TextColor)
		]
		// Jump to node in graph editor
		+ SHorizontalBox::Slot()
	   .AutoWidth()
	   .VAlign(VAlign_Center)
	   .Padding(2.0f, 0.0f)
		[
			SNew(SButton)
		   .ButtonStyle(FAppStyle::Get(), "SimpleButton")
		   .ContentPadding(FMargin(1, 0))
		   .ToolTipText(LOCTEXT("JumpToNodeTooltip", "Focus on this node in the graph editor"))
		   .Visibility_Lambda([WeakRow = TWeakPtr<SWidget>(Row)]()
			{
				TSharedPtr<SWidget> PinnedRow = WeakRow.Pin();
				return (PinnedRow.IsValid() && PinnedRow->IsHovered()) ? EVisibility::Visible : EVisibility::Hidden;
			})
		   .OnClicked_Lambda([this, WeakNode = Entry->Node]() -> FReply
			{
				if (const UPCGNode* Node = WeakNode.Get())
				{
					OnJumpToNode.ExecuteIfBound(Node);
				}
				return FReply::Handled();
			})
			[
				SNew(SImage)
			   .Image(FPCGEditorStyle::Get().GetBrush("PCG.Editor.JumpTo"))
			   .ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
		// Active indicator
		+ SHorizontalBox::Slot()
	   .AutoWidth()
	   .VAlign(VAlign_Center)
	   .Padding(2.0f, 0.0f)
		[
			SNew(STextBlock)
		   .Text(Entry->bIsActive ? LOCTEXT("ActiveIndicator", "LIVE") : FText::GetEmpty())
		   .ColorAndOpacity(FLinearColor::Green)
		   .Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
		]
	];

	return Row.ToSharedRef();
}

TSharedRef<SWidget> SPCGManualEditPanel::CreateOverlayWidget()
{
	TSharedRef<SPCGManualEditPanel> Self = SharedThis(this);

	SAssignNew(OverlayWidget, UE::ToolWidgets::SDraggableBoxOverlay)
   .HAlign(HAlign_Right)
   .VAlign(VAlign_Top)
   .InitialAlignmentOffset(FVector2f(20.0f, 60.0f))
   .IsDraggable(true)
	[
		SNew(SBackgroundBlur)
	   .BlurStrength(8.0f)
	   .CornerRadius(FVector4(8.0f, 8.0f, 8.0f, 8.0f))
		[
			SNew(SBorder)
		   .BorderImage(FPCGEditorStyle::Get().GetBrush("PCG.OverlayBackgroundBrush"))
		   .Padding(4.0f)
			[
				SNew(SBorder)
			   .BorderImage(FPCGEditorStyle::Get().GetBrush("PCG.OverlayInnerPanelBrush"))
			   .Padding(6.0f)
				[
					SNew(SBox)
				   .MinDesiredWidth(250.0f)
				   .MinDesiredHeight(120.0f)
				   .MaxDesiredWidth(350.0f)
				   .MaxDesiredHeight(500.0f)
					[
						Self
					]
				]
			]
		]
	];

	return StaticCastSharedRef<SWidget>(OverlayWidget.ToSharedRef());
}

TSharedPtr<SWidget> SPCGManualEditPanel::GetOverlayWidget() const
{
	return OverlayWidget;
}

TSharedPtr<const FPCGManualEditNodeConfiguration> SPCGManualEditPanel::GetConfigurationForActiveNode() const
{
	const UPCGNode* ActiveNode = GetActiveNode();
	if (!ActiveNode)
	{
		return nullptr;
	}

	const TSharedPtr<FPCGManualEditNodeConfiguration>* Found = NodeConfigurationMap.Find(TWeakObjectPtr<const UPCGNode>(ActiveNode));
	return Found ? *Found : nullptr;
}

TSharedPtr<FPCGManualEditNodeConfiguration> SPCGManualEditPanel::GetOrCreateConfigurationForNode(const TWeakObjectPtr<const UPCGNode> Node)
{
	TSharedPtr<FPCGManualEditNodeConfiguration>& Configuration = NodeConfigurationMap.FindOrAdd(Node);
	if (!Configuration)
	{
		Configuration = MakeShared<FPCGManualEditNodeConfiguration>();
	}

	if (!Configuration->DeltaType && DeltaTypeOptions.Num() > 0)
	{
		Configuration->DeltaType = DeltaTypeOptions[0];
	}

	return Configuration;
}

const UPCGNode* SPCGManualEditPanel::GetActiveNode() const
{
	if (!NodeListView.IsValid())
	{
		return nullptr;
	}

	TArray<TSharedPtr<FPCGManualEditNodeEntry>> SelectedItems = NodeListView->GetSelectedItems();
	if (SelectedItems.Num() > 0 && SelectedItems[0].IsValid() && SelectedItems[0]->Node.IsValid())
	{
		return SelectedItems[0]->Node.Get();
	}

	return nullptr;
}

void SPCGManualEditPanel::SetDeltaContext(UPCGComponent* InComponent, const FPCGSourceDataStorageKey& InStorageKey)
{
	ActivePCGComponent = InComponent;
	ActiveStorageKey = InStorageKey;

	if (ActiveExtension)
	{
		FPCGDeltaViewportContext Context = BuildExtensionContext();
		ActiveExtension->RefreshLists(Context);
	}
}

void SPCGManualEditPanel::SetSelectionState(
	const bool bHasSelection,
	const FPCGDeltaKey& SelectedKey,
	const FTransform& InSelectionTransform,
	const int32 InSelectedElementIndex,
	const int32 InOriginalElementIndex)
{
	bSelectionActive = bHasSelection;
	SelectionDeltaKey = SelectedKey;
	SelectionTransform = InSelectionTransform;
	SelectedElementIndex = InSelectedElementIndex;
	OriginalElementIndex = InOriginalElementIndex;

	if (ActiveExtension)
	{
		ActiveExtension->UpdateContext(BuildExtensionContext());
	}
}

void SPCGManualEditPanel::RefreshActiveExtensionLists()
{
	if (ActiveExtension)
	{
		ActiveExtension->RefreshLists(BuildExtensionContext());
	}
}

void SPCGManualEditPanel::SetVisualizerActions(const FPCGDeltaViewportCallbacks& InActions)
{
	VisualizerCallbacks = InActions;
}

void SPCGManualEditPanel::UpdateConfigurationSection()
{
	if (!ConfigurationSection.IsValid())
	{
		return;
	}

	if (const UPCGNode* ActiveNode = GetActiveNode())
	{
		// Ensure configuration exists for this node
		GetOrCreateConfigurationForNode(ActiveNode);

		ConfigurationSection->SetVisibility(EVisibility::SelfHitTestInvisible);

		// Look up the extension for the current delta type
		TSharedPtr<const FPCGManualEditNodeConfiguration> Configuration = GetConfigurationForActiveNode();
		IPCGDeltaViewportExtension* Extension = nullptr;
		if (Configuration && Configuration->DeltaType)
		{
			Extension = FPCGEditorModule::GetMutableDeltaViewportExtensionRegistry().GetExtension(Configuration->DeltaType);
		}

		// Swap extension widget if the type changed
		if (Extension != ActiveExtension)
		{
			ActiveExtension = Extension;

			// Signature checkboxes + tolerance are always visible when a node is selected.
			if (SignatureSlot.IsValid())
			{
				SignatureSlot->ClearChildren();
				SignatureSlot->SetVisibility(EVisibility::SelfHitTestInvisible);
				SignatureSlot->AddSlot()
				   .AutoHeight()
				   .Padding(0.0f, 2.0f, 0.0f, 0.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
					   .AutoWidth()
					   .VAlign(VAlign_Center)
						[
							SNew(SBox)
						   .MinDesiredWidth(60.0f)
							[
								SNew(STextBlock)
							   .Text(LOCTEXT("SignatureLabel", "Signature:"))
							   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
							]
						]
						+ SHorizontalBox::Slot()
					   .AutoWidth()
					   .VAlign(VAlign_Center)
					   .Padding(0.0f, 0.0f, 4.0f, 0.0f)
						[
							SNew(SCheckBox)
						   .IsChecked_Lambda([this]() -> ECheckBoxState
							{
								TSharedPtr<const FPCGManualEditNodeConfiguration> NodeConfiguration = GetConfigurationForActiveNode();
								return (NodeConfiguration && NodeConfiguration->bSignaturePosition) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							})
						   .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
							{
								if (const UPCGNode* Node = GetActiveNode())
								{
									GetOrCreateConfigurationForNode(Node)->bSignaturePosition = (NewState == ECheckBoxState::Checked);
								}
							})
							[
								SNew(STextBlock)
							   .Text(LOCTEXT("SignaturePositionCheckbox", "Pos"))
							   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
							]
						]
						+ SHorizontalBox::Slot()
					   .AutoWidth()
					   .VAlign(VAlign_Center)
					   .Padding(0.0f, 0.0f, 4.0f, 0.0f)
						[
							SNew(SCheckBox)
						   .IsChecked_Lambda([this]() -> ECheckBoxState
							{
								TSharedPtr<const FPCGManualEditNodeConfiguration> NodeConfiguration = GetConfigurationForActiveNode();
								return (NodeConfiguration && NodeConfiguration->bSignatureRotation) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							})
						   .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
							{
								if (const UPCGNode* Node = GetActiveNode())
								{
									GetOrCreateConfigurationForNode(Node)->bSignatureRotation = (NewState == ECheckBoxState::Checked);
								}
							})
							[
								SNew(STextBlock)
							   .Text(LOCTEXT("SignatureRotationCheckbox", "Rot"))
							   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
							]
						]
						+ SHorizontalBox::Slot()
					   .AutoWidth()
					   .VAlign(VAlign_Center)
					   .Padding(0.0f, 0.0f, 8.0f, 0.0f)
						[
							SNew(SCheckBox)
						   .IsChecked_Lambda([this]() -> ECheckBoxState
							{
								TSharedPtr<const FPCGManualEditNodeConfiguration> NodeConfiguration = GetConfigurationForActiveNode();
								return (NodeConfiguration && NodeConfiguration->bSignatureScale) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							})
						   .OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
							{
								if (const UPCGNode* Node = GetActiveNode())
								{
									GetOrCreateConfigurationForNode(Node)->bSignatureScale = (NewState == ECheckBoxState::Checked);
								}
							})
							[
								SNew(STextBlock)
							   .Text(LOCTEXT("SignatureScaleCheckbox", "Sca"))
							   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
							]
						]
						+ SHorizontalBox::Slot()
					   .AutoWidth()
					   .VAlign(VAlign_Center)
						[
							SNew(SBox)
						   .MinDesiredWidth(50.0f)
						   .MaxDesiredWidth(60.0f)
							[
								SNew(SSpinBox<double>)
							   .MinValue(1.0)
							   .MaxValue(1000.0)
							   .Value_Lambda([this]() -> double
								{
									TSharedPtr<const FPCGManualEditNodeConfiguration> NodeConfiguration = GetConfigurationForActiveNode();
									return NodeConfiguration ? NodeConfiguration->SignatureTolerance : 10.0;
								})
							   .OnValueChanged_Lambda([this](const double NewValue)
								{
									if (const UPCGNode* Node = GetActiveNode())
									{
										GetOrCreateConfigurationForNode(Node)->SignatureTolerance = NewValue;
									}
								})
							   .Font(FCoreStyle::GetDefaultFontStyle("Regular", 7))
							]
						]
					];
			}

			if (DeltaTypeWidgetSlot.IsValid())
			{
				DeltaTypeWidgetSlot->ClearChildren();

				if (ActiveExtension)
				{
					DeltaTypeWidgetSlot->AddSlot()
					   .AutoHeight()
						[
							ActiveExtension->CreateWidget(VisualizerCallbacks)
						];
				}
			}
		}

		// Push current context to the extension
		if (ActiveExtension)
		{
			FPCGDeltaViewportContext Context = BuildExtensionContext();
			ActiveExtension->UpdateContext(Context);
			ActiveExtension->RefreshLists(Context);
		}
	}
	else
	{
		ConfigurationSection->SetVisibility(EVisibility::Collapsed);
	}
}

void SPCGManualEditPanel::OnDeltaTypeChanged(const UScriptStruct* InType, ESelectInfo::Type SelectInfo)
{
	if (const UPCGNode* Node = GetActiveNode())
	{
		GetOrCreateConfigurationForNode(Node)->DeltaType = InType;

		if (VisualizerCallbacks.ClearSelection)
		{
			VisualizerCallbacks.ClearSelection();
		}

		UpdateConfigurationSection();
	}
}

TSharedRef<SWidget> SPCGManualEditPanel::GenerateDeltaTypeMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, nullptr);

	for (const UScriptStruct* Type : DeltaTypeOptions)
	{
		FText Label;
		if (const IPCGDeltaViewportExtension* Extension = FPCGEditorModule::GetConstDeltaViewportExtensionRegistry().GetExtension(Type))
		{
			Label = Extension->GetDisplayName();
		}

		MenuBuilder.AddMenuEntry(
			Label,
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SPCGManualEditPanel::OnDeltaTypeChanged, Type, ESelectInfo::OnMouseClick))
			);
	}

	return MenuBuilder.MakeWidget();
}

FText SPCGManualEditPanel::GetCurrentDeltaTypeLabel() const
{
	TSharedPtr<const FPCGManualEditNodeConfiguration> Configuration = GetConfigurationForActiveNode();

	if (const UScriptStruct* DeltaType = Configuration ? Configuration->DeltaType : nullptr)
	{
		if (const IPCGDeltaViewportExtension* Extension = FPCGEditorModule::GetConstDeltaViewportExtensionRegistry().GetExtension(DeltaType))
		{
			return Extension->GetDisplayName();
		}
	}

	return FText::GetEmpty();
}

FPCGDeltaViewportContext SPCGManualEditPanel::BuildExtensionContext()
{
	FPCGDeltaViewportContext Context;
	Context.bSelectionActive = bSelectionActive;
	Context.SelectionDeltaKey = SelectionDeltaKey;
	Context.SelectionTransform = SelectionTransform;
	Context.SelectedElementIndex = SelectedElementIndex;
	Context.OriginalElementIndex = OriginalElementIndex;
	Context.ActivePCGComponent = ActivePCGComponent;
	Context.ActiveStorageKey = ActiveStorageKey;
	Context.NodeConfiguration = GetConfigurationForActiveNode();

	return Context;
}

#undef LOCTEXT_NAMESPACE
