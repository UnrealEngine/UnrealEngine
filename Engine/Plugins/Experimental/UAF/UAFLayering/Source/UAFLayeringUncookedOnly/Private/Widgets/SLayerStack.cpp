// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SLayerStack.h"

#include "Widgets/LayerStackListItems.h"
#include "UAFLayerStack.h"
#include "IWorkspaceEditor.h"
#include "UncookedOnlyUtils.h"
#include "UAFLayerStack_EditorData.h"
#include "Layers/UAFLayer.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "UAFLayeringStyle.h"
#include "LayeringUncookedOnlyTypes.h"
#include "ScopedTransaction.h"
#include "Layers/LayeringEditorUtils.h"
#include "Layers/UAFLayerAssetProvider.h"
#include "Layers/UAFLayerDefaultBlendProvider.h"
#include "Layers/UAFLayerContentProviderBase.h"
#include "Layers/UAFLayerBlendProviderBase.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSpacer.h"
#include "Modules/ModuleManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "StructViewerModule.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "Widgets/SLayerMemberView.h"

#define LOCTEXT_NAMESPACE "FUAFLayerStackWidget"

namespace UE::UAF::Layering
{

bool FStackModifierStructFilter::IsStructAllowed(const FStructViewerInitializationOptions&, const UScriptStruct* InStruct, TSharedRef<FStructViewerFilterFuncs>)
{
	if (InStruct == nullptr || InStruct == FUAFModifierAnimNodeDesc::StaticStruct() || !InStruct->IsChildOf(FUAFModifierAnimNodeDesc::StaticStruct()))
	{
		return false;
	}

	if (InStruct->HasMetaData(TEXT("Hidden")) || InStruct->HasMetaData(TEXT("Deprecated")))
	{
		return false;
	}

	return !AssetReferenceFilter.IsValid() || AssetReferenceFilter->PassesFilter(FAssetData(InStruct));
}

void SLayerStack::CollectChildPropertyRows(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, FName InputPropertyName, const TSharedRef<SVerticalBox>& TargetBox, int32 IndentLevel)
{
	for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
	{
		const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
		if (Handle.IsValid() && Handle->GetProperty() && Handle->GetProperty()->GetFName() == InputPropertyName)
		{
			continue;
		}

		if (Node->GetNodeType() == EDetailNodeType::Item)
		{
			// Custom rows from a customization have no property handle, so they only use the widgets they built.
			const bool bHasProperty = Handle.IsValid() && Handle->GetProperty();
			const FNodeWidgets NodeWidgets = Node->CreateNodeWidgets();
			const TSharedPtr<SWidget> NameWidget = NodeWidgets.NameWidget.IsValid() || !bHasProperty
				? NodeWidgets.NameWidget
				: Handle->CreatePropertyNameWidget();
			const TSharedPtr<SWidget> ValueWidget = NodeWidgets.ValueWidget.IsValid() || !bHasProperty
				? NodeWidgets.ValueWidget
				: Handle->CreatePropertyValueWidgetWithCustomization(nullptr);

			if (NameWidget.IsValid() && ValueWidget.IsValid())
			{
				TargetBox->AddSlot()
				.AutoHeight()
				.Padding(FMargin(12.0f * IndentLevel, 2.0f, 0.0f, 2.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(0.38f)
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 8.0f, 0.0f)
					[
						NameWidget.ToSharedRef()
					]
					+ SHorizontalBox::Slot()
					.FillWidth(0.62f)
					.VAlign(VAlign_Center)
					[
						ValueWidget.ToSharedRef()
					]
				];
			}
			else if (NodeWidgets.WholeRowWidget.IsValid())
			{
				TargetBox->AddSlot()
				.AutoHeight()
				.Padding(FMargin(12.0f * IndentLevel, 2.0f, 0.0f, 2.0f))
				[
					NodeWidgets.WholeRowWidget.ToSharedRef()
				];
			}

			// Struct and array properties only show a header row, so their members follow one level in.
			// Hidden children stay hidden, the same as in the details panel.
			// Only the modifier's own input is skipped, so a member with the same name still shows.
			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children);
			if (!Children.IsEmpty())
			{
				CollectChildPropertyRows(Children, NAME_None, TargetBox, IndentLevel + 1);
			}
		}
		else
		{
			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children);
			if (!Children.IsEmpty())
			{
				CollectChildPropertyRows(Children, InputPropertyName, TargetBox, IndentLevel);
			}
		}
	}
}

void SLayerStack::PrivateRegisterAttributes(FSlateAttributeInitializer&)
{
}

bool FLayerProviderStructFilter::IsStructAllowed(const FStructViewerInitializationOptions&, const UScriptStruct* InStruct, TSharedRef<FStructViewerFilterFuncs>)
{
	return BaseStruct != nullptr && LayeringEditor::FUAFLayeringEditorUtils::IsProviderTypeOfferedOnLayer(InStruct, BaseStruct, bIsBaseLayer);
}

void SLayerStack::Construct(const FArguments& InArgs)
{
	// args
	LayerStack = InArgs._LayerStack;
	WeakWorkspaceEditor = InArgs._WorkspaceEditor;
	ensure(LayerStack.IsValid());

	UUAFLayerStack_EditorData* EditorData = GetEditorData();
	if (EditorData)
	{
		EditorData->OnLayerLayoutChanged.AddSP(this, &SLayerStack::OnLayerLayoutChanged);
		EditorData->OnLayerSelectionChanged.AddSP(this, &SLayerStack::OnLayerSelectionChanged);
		EditorData->OnNewLayerAdded.AddSP(this, &SLayerStack::OnNewLayerAdded);

		FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		StackModifiersRowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
		StackModifiersRowGenerator->SetObjects({ EditorData });
		StackModifiersRowGenerator->OnRowsRefreshed().AddSP(this, &SLayerStack::RebuildStackModifiersList);
	}
	
	CacheLayersForList();

	// make commands for context menu
	CommandList = MakeShareable(new FUICommandList);

	// widget content
	ChildSlot
	[
		SNew(SBorder)
		.Padding(10.0f)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.OuterBorder")))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillContentHeight(1.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.InnerBorder")))
				]
				+ SOverlay::Slot()
				.Padding(10.0f)
				[
					// The asset drop zone is generated as the last row of the list, so it scrolls together with the layers.
					SAssignNew(LayerListView, SListView<TSharedPtr<FLayerStackListItem>>)
					.ListViewStyle(FUAFLayeringStyle::Get(), "LayerStack.ListView")
					.ListItemsSource(&CachedListItems)
					.OnGenerateRow(this, &SLayerStack::GenerateListRow)
					.OnIsSelectableOrNavigable_Lambda([](TSharedPtr<FLayerStackListItem> Item)
						{
							return Item->IsSelectableOrNavigable();
						})
					.ClearSelectionOnClick(true)
					.SelectionMode(ESelectionMode::Single)
					.OnSelectionChanged(this, &SLayerStack::OnListSelectionChanged)
					.OnContextMenuOpening(this, &SLayerStack::OnConstructContextMenu)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.VAlign(VAlign_Bottom)
			.Padding(0.0f, 8.0f, 0.0f, 0.0f)
			[
				// The stack modifiers come after the layers, because they run last, on the final pose.
				// Their bar shares the bottom row with the add layer and show graph buttons.
				SNew(SOverlay)
				+ SOverlay::Slot()
				.HAlign(HAlign_Fill)
				[
					CreateStackModifiersSection()
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Bottom)
				[
					SNew(SBox)
					.Visibility_Lambda([this]()
						{
							return IsListScrollbarNeeded() ? EVisibility::Visible : EVisibility::Collapsed;
						})
					[
						CreateAddLayerButton(EditorData)
					]
				]
				+ SOverlay::Slot()
				.VAlign(VAlign_Bottom)
				.HAlign(HAlign_Right)
				[
					SNew(SButton)
					.Text(FText::FromString(TEXT("Show Graph")))
					.Visibility_Lambda([EditorData]()
						{
							if (EditorData && EditorData->GetGenerationMode() == ELayerDataGenerationMode::AnimNodeOnly)
							{
								return EVisibility::Collapsed;
							}
							return EVisibility::Visible;
						})
					.OnClicked_Lambda([EditorData]()
						{
							if (EditorData && EditorData->CreatedGraph.IsValid())
							{
								UE::UAF::UncookedOnly::FUtils::OpenProgrammaticGraphs(EditorData, {EditorData->CreatedGraph.Get()});
							}

							return FReply::Handled();
						})
				]
			]
		]
	];

	RebuildStackModifiersList();
}

SLayerStack::~SLayerStack()
{
	if (LayerListView.IsValid())
	{
		LayerListView->ClearItemsSource();
	}
	CachedListItems.Empty();
}

TSharedRef<SWidget> SLayerStack::CreateStackModifiersSection()
{
	return SAssignNew(StackModifiersSection, SVerticalBox)
		.Visibility_Lambda([this]()
		{
			// The section stays visible while modifiers exist, so a user who switched to TraitOnly can still remove them.
			const UUAFLayerStack_EditorData* EditorData = GetEditorData();
			const bool bShowSection = EditorData && (EditorData->ShouldCreateAnimNodeData() || !EditorData->GetStackModifiers().IsEmpty());
			return bShowSection ? EVisibility::Visible : EVisibility::Collapsed;
		})
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SNew(SBorder)
			.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.Container")))
			.Padding(FMargin(0.0f))
			.Visibility_Lambda([this]()
			{
				return bStackModifiersExpanded ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(FMargin(12.0f, 8.0f))
				[
					SNew(SBox)
					.WidthOverride(76.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(LOCTEXT("StackModifiersContainerLabel", "STACK"))
							.Font(FAppStyle::GetFontStyle(TEXT("SmallFontBold")))
							.ColorAndOpacity(FStyleColors::Foreground)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(0.0f, 2.0f, 0.0f, 0.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("StackModifiersContainerHint", "Runs last, on the final pose"))
							.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
							.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierMutedText")))
							.AutoWrapText(true)
						]
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(2.0f)
					[
						SNew(SImage)
						.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.RowAccent")))
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.Padding(FMargin(8.0f))
				[
					SAssignNew(StackModifiersListBox, SVerticalBox)
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBorder)
				.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.Pill")))
				.Padding(FMargin(2.0f, 1.0f))
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "NoBorder")
					.ContentPadding(FMargin(6.0f, 4.0f))
					.ToolTipText(LOCTEXT("StackModifiersToggleTooltip", "Show or hide modifiers that wrap the entire layer stack output pose."))
					.OnClicked_Lambda([this]()
					{
						bStackModifiersExpanded = !bStackModifiersExpanded;
						return FReply::Handled();
					})
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 4.0f, 0.0f)
						[
							SNew(SImage)
							.Image_Lambda([this]()
							{
								return FUAFLayeringStyle::Get().GetBrush(bStackModifiersExpanded
									? TEXT("LayerStack.StackModifiers.CaretDown")
									: TEXT("LayerStack.StackModifiers.CaretRight"));
							})
							.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierAccent")))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 5.0f, 0.0f)
						[
							SNew(SImage)
							.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.Icon")))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 6.0f, 0.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("StackModifiersLabel", "Stack Modifiers"))
							.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierText")))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text_Lambda([this]()
							{
								const UUAFLayerStack_EditorData* EditorData = GetEditorData();
								return FText::AsNumber(EditorData ? EditorData->GetStackModifiers().Num() : 0);
							})
							.Font(FAppStyle::GetFontStyle(TEXT("NormalFontBold")))
							.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierText")))
						]
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBorder)
				.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.AddButton")))
				.Padding(FMargin(2.0f, 1.0f))
				[
					SNew(SComboButton)
					.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
					.HasDownArrow(false)
					.ContentPadding(FMargin(5.0f, 3.0f))
					.ToolTipText(LOCTEXT("AddStackModifierTooltip", "Add a modifier that wraps the final combined pose of the layer stack."))
					.OnGetMenuContent(this, &SLayerStack::CreateAddStackModifierMenu)
					.ButtonContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 2.0f, 0.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("AddStackModifierPlus", "+"))
							.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierAddPlus")))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("AddStackModifierLabel", "Mod"))
							.ColorAndOpacity(FStyleColors::Foreground)
						]
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(10.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("StackModifiersHint", "Runs last, on the final pose."))
				.Font(FAppStyle::GetFontStyle(TEXT("NormalFontItalic")))
				.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierMutedText")))
			]
		];
}

TSharedRef<SWidget> SLayerStack::CreateAddStackModifierMenu()
{
	FStructViewerInitializationOptions Options;
	Options.Mode = EStructViewerMode::StructPicker;
	Options.DisplayMode = EStructViewerDisplayMode::ListView;
	Options.NameTypeToDisplay = EStructViewerNameTypeToDisplay::DisplayName;
	const TSharedRef<FStackModifierStructFilter> StructFilter = MakeShared<FStackModifierStructFilter>();
	if (GEditor && LayerStack.IsValid())
	{
		// Same rule as the layer modifier picker: only offer structs the layer stack asset may reference.
		FAssetReferenceFilterContext AssetReferenceFilterContext;
		AssetReferenceFilterContext.AddReferencingAsset(LayerStack.Get());
		StructFilter->AssetReferenceFilter = GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext);
	}
	Options.StructFilter = StructFilter;
	Options.bShowNoneOption = false;
	Options.bAllowViewOptions = false;

	const FOnStructPicked OnPicked = FOnStructPicked::CreateSP(this, &SLayerStack::OnStackModifierStructPicked);

	return SNew(SBox)
		.WidthOverride(280.0f)
		.MaxDesiredHeight(420.0f)
		[
			FModuleManager::LoadModuleChecked<FStructViewerModule>("StructViewer").CreateStructViewer(Options, OnPicked)
		];
}

void SLayerStack::OnStackModifierStructPicked(const UScriptStruct* PickedStruct)
{
	FSlateApplication::Get().DismissAllMenus();

	UUAFLayerStack_EditorData* EditorData = GetEditorData();
	if (EditorData && PickedStruct)
	{
		bStackModifiersExpanded = true;
		const int32 AddedIndex = EditorData->AddStackModifier(PickedStruct);
		if (AddedIndex != INDEX_NONE)
		{
			// The add refreshes the row generator, which rebuilds the list, and the row reads this set when it paints.
			ExpandedStackModifierIndices.Add(AddedIndex);
		}
	}
}

TSharedRef<SWidget> SLayerStack::BuildStackModifierPropertyRows(int32 ModifierIndex) const
{
	TSharedRef<SVerticalBox> PropertiesBox = SNew(SVerticalBox);

	if (!StackModifiersRowGenerator.IsValid())
	{
		return PropertiesBox;
	}

	const FProperty* StackModifiersProperty = UUAFLayerStack_EditorData::StaticClass()->FindPropertyByName(UUAFLayerStack_EditorData::GetStackModifiersPropertyName());
	const TSharedPtr<IPropertyHandle> ArrayHandle = StackModifiersProperty ? SLayerMemberView::FindPropertyInNodes(StackModifiersRowGenerator->GetRootTreeNodes(), StackModifiersProperty) : nullptr;
	const TSharedPtr<IDetailTreeNode> ArrayNode = ArrayHandle.IsValid() ? StackModifiersRowGenerator->FindTreeNode(ArrayHandle) : nullptr;
	if (!ArrayNode.IsValid())
	{
		return PropertiesBox;
	}

	// Every element is listed, so the element at ModifierIndex is the modifier at that index.
	TArray<TSharedRef<IDetailTreeNode>> ElementNodes;
	ArrayNode->GetChildren(ElementNodes, true);
	if (!ElementNodes.IsValidIndex(ModifierIndex))
	{
		return PropertiesBox;
	}

	// Fields hidden by a customization or an EditConditionHides stay hidden, the same as in the details panel.
	TArray<TSharedRef<IDetailTreeNode>> FieldNodes;
	ElementNodes[ModifierIndex]->GetChildren(FieldNodes);

	CollectChildPropertyRows(FieldNodes, GET_MEMBER_NAME_CHECKED(FUAFModifierAnimNodeDesc, Input), PropertiesBox, 0);

	if (PropertiesBox->NumSlots() == 0)
	{
		PropertiesBox->AddSlot()
		.AutoHeight()
		.Padding(FMargin(4.0f, 2.0f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("StackModifierNoProperties", "No editable properties."))
			.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierMutedText")))
		];
	}

	return PropertiesBox;
}

void SLayerStack::SwapStackModifierExpansion(int32 IndexA, int32 IndexB)
{
	const bool bWasAExpanded = ExpandedStackModifierIndices.Remove(IndexA) > 0;
	const bool bWasBExpanded = ExpandedStackModifierIndices.Remove(IndexB) > 0;
	if (bWasAExpanded)
	{
		ExpandedStackModifierIndices.Add(IndexB);
	}
	if (bWasBExpanded)
	{
		ExpandedStackModifierIndices.Add(IndexA);
	}
}

void SLayerStack::RebuildStackModifiersList()
{
	if (!StackModifiersListBox.IsValid())
	{
		return;
	}

	StackModifiersListBox->ClearChildren();

	UUAFLayerStack_EditorData* EditorData = GetEditorData();
	if (!EditorData)
	{
		return;
	}

	const TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>& Modifiers = EditorData->GetStackModifiers();
	if (Modifiers.IsEmpty())
	{
		StackModifiersListBox->AddSlot()
		.AutoHeight()
		.Padding(FMargin(4.0f, 2.0f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoStackModifiersHint", "No stack modifiers. Click '+ Mod' to wrap the layer stack output pose."))
			.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierMutedText")))
		];
		return;
	}

	const int32 NumModifiers = Modifiers.Num();
	for (int32 ModifierIndex = 0; ModifierIndex < NumModifiers; ++ModifierIndex)
	{
		const UScriptStruct* ModifierStruct = Modifiers[ModifierIndex].GetScriptStruct();
		const FText DisplayName = ModifierStruct ? ModifierStruct->GetDisplayNameText() : LOCTEXT("InvalidStackModifier", "(Invalid Modifier)");
		const FText IndexLabel = FText::Format(LOCTEXT("StackModifierIndexLabel", "MODIFIER {0}"), FText::AsNumber(ModifierIndex + 1));

		StackModifiersListBox->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, ModifierIndex > 0 ? 4.0f : 0.0f, 0.0f, 0.0f))
		[
			SNew(SBorder)
			.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.Row")))
			.Padding(FMargin(0.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(2.0f)
					[
						SNew(SImage)
						.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.RowAccent")))
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.Padding(FMargin(8.0f, 5.0f))
				[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "NoBorder")
						.ContentPadding(FMargin(0.0f))
						.OnClicked_Lambda([this, ModifierIndex]()
						{
							if (ExpandedStackModifierIndices.Contains(ModifierIndex))
							{
								ExpandedStackModifierIndices.Remove(ModifierIndex);
							}
							else
							{
								ExpandedStackModifierIndices.Add(ModifierIndex);
							}
							return FReply::Handled();
						})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0.0f, 0.0f, 6.0f, 0.0f)
							[
								SNew(SImage)
								.Image_Lambda([this, ModifierIndex]()
								{
									return FUAFLayeringStyle::Get().GetBrush(ExpandedStackModifierIndices.Contains(ModifierIndex)
										? TEXT("LayerStack.StackModifiers.CaretDown")
										: TEXT("LayerStack.StackModifiers.CaretRight"));
								})
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0.0f, 0.0f, 8.0f, 0.0f)
							[
								SNew(SImage)
								.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.Dot")))
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0.0f, 0.0f, 8.0f, 0.0f)
							[
								SNew(STextBlock)
								.Text(IndexLabel)
								.Font(FAppStyle::GetFontStyle(TEXT("SmallFont")))
								.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor(TEXT("LayerStack.Colors.StackModifierMutedText")))
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(DisplayName)
								.Font(FAppStyle::GetFontStyle(TEXT("NormalFontBold")))
								.ColorAndOpacity(FStyleColors::Foreground)
							]
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(3.0f))
						.IsEnabled(ModifierIndex > 0)
						.ToolTipText(LOCTEXT("MoveStackModifierUpTooltip", "Move modifier earlier in the chain."))
						.OnClicked_Lambda([this, ModifierIndex]()
						{
							if (UUAFLayerStack_EditorData* EditorData = GetEditorData())
							{
								SwapStackModifierExpansion(ModifierIndex, ModifierIndex - 1);
								EditorData->MoveStackModifierUp(ModifierIndex);
							}
							return FReply::Handled();
						})
						[
							SNew(SImage)
							.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.MoveUp")))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(2.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(3.0f))
						.IsEnabled(ModifierIndex < NumModifiers - 1)
						.ToolTipText(LOCTEXT("MoveStackModifierDownTooltip", "Move modifier later in the chain."))
						.OnClicked_Lambda([this, ModifierIndex]()
						{
							if (UUAFLayerStack_EditorData* EditorData = GetEditorData())
							{
								SwapStackModifierExpansion(ModifierIndex, ModifierIndex + 1);
								EditorData->MoveStackModifierDown(ModifierIndex);
							}
							return FReply::Handled();
						})
						[
							SNew(SImage)
							.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.MoveDown")))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(FMargin(3.0f))
						.ToolTipText(LOCTEXT("RemoveStackModifierTooltip", "Remove this stack modifier."))
						.OnClicked_Lambda([this, ModifierIndex]()
						{
							if (UUAFLayerStack_EditorData* EditorData = GetEditorData())
							{
								// The rows after the removed one move up by one, so their expanded state moves with them.
								TSet<int32> UpdatedExpandedIndices;
								for (const int32 ExpandedIndex : ExpandedStackModifierIndices)
								{
									if (ExpandedIndex < ModifierIndex)
									{
										UpdatedExpandedIndices.Add(ExpandedIndex);
									}
									else if (ExpandedIndex > ModifierIndex)
									{
										UpdatedExpandedIndices.Add(ExpandedIndex - 1);
									}
								}
								ExpandedStackModifierIndices = MoveTemp(UpdatedExpandedIndices);
								EditorData->RemoveStackModifier(ModifierIndex);
							}
							return FReply::Handled();
						})
						[
							SNew(SImage)
							.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.StackModifiers.Remove")))
						]
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(16.0f, 6.0f, 4.0f, 2.0f))
				[
					SNew(SBox)
					.Visibility_Lambda([this, ModifierIndex]()
					{
						return ExpandedStackModifierIndices.Contains(ModifierIndex) ? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						BuildStackModifierPropertyRows(ModifierIndex)
					]
				]
				]
			]
		];
	}
}

FReply SLayerStack::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// Delete in the stack modifier section, its header included, must not remove the selected layer.
	const bool bStackModifierHasFocus = StackModifiersSection.IsValid() && StackModifiersSection->HasFocusedDescendants();
	if (InKeyEvent.GetKey() == EKeys::Delete && !bStackModifierHasFocus)
	{
		// Removes the selected layer in the layer stack, unless it is the base layer
		UUAFLayerStack_EditorData* EditorData = GetEditorData();
		UUAFLayer* SelectedLayer = GetSelectedLayer();
		if (EditorData && SelectedLayer && !EditorData->IsBaseLayer(SelectedLayer))
		{
			EditorData->RemoveLayer(SelectedLayer);
			return FReply::Handled();
		}
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void SLayerStack::RefreshListView() const
{
	if (LayerListView.IsValid())
	{
		LayerListView->RequestListRefresh();
	}
}

UUAFLayerStack_EditorData* SLayerStack::GetEditorData() const
{
	if (!LayerStack.IsValid())
	{
		return nullptr;
	}

	return UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack.Get());
}

bool SLayerStack::IsLayerSelected(const UUAFLayer* InLayer) const
{
	return InLayer && GetSelectedLayer() == InLayer;
}

bool SLayerStack::IsListScrollbarNeeded() const
{
	return LayerListView.IsValid() && LayerListView->IsScrollbarNeeded();
}

void SLayerStack::OnListSelectionChanged(TSharedPtr<FLayerStackListItem> SelectedItem, ESelectInfo::Type SelectInfo) const
{
	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> SharedWorkspaceEditor = WeakWorkspaceEditor.Pin())
	{
		if (UUAFLayer* SelectedLayer = SelectedItem.IsValid() ? SelectedItem->GetLayer() : nullptr)
		{
			SharedWorkspaceEditor->SetDetailsObjects({ SelectedLayer });
		}
		else
		{
			SharedWorkspaceEditor->SetDetailsObjects({ LayerStack.Get() });
			LayerListView->ClearSelection();
		}
	}
}

TSharedRef<ITableRow> SLayerStack::GenerateListRow(TSharedPtr<FLayerStackListItem> Item, const TSharedRef<STableViewBase>& OwnerTable) const
{
	return Item->GenerateRow(OwnerTable, SharedThis(this));
}

TSharedPtr<SWidget> SLayerStack::OnConstructContextMenu() const
{
	UUAFLayer* SelectedLayer = GetSelectedLayer();
	if (!SelectedLayer)
	{
		return SNullWidget::NullWidget;
	}

	UUAFLayerStack_EditorData* EditorData = GetEditorData();
	if (!EditorData)
	{
		return SNullWidget::NullWidget;
	}

	const int32 LayerIndex = EditorData->GetIndexForLayer(SelectedLayer);
	const int32 NumLayers = EditorData->GetNumLayers();
	const bool bIsBaseLayer = EditorData->IsBaseLayer(SelectedLayer);
	
	constexpr bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, CommandList);
	MenuBuilder.BeginSection("LayerStackLayout", LOCTEXT("LayerStackLayoutLabel", "Layer Stack Layout"));
	{
		const bool bCanMoveLayerUp = LayerIndex > 1;
		const bool bCanMoveLayerDown = LayerIndex > 0 && LayerIndex < NumLayers - 1;

		if (bCanMoveLayerUp)
		{
			MenuBuilder.AddMenuEntry(
			LOCTEXT("MoveLayerUpLabel", "Move Layer Up"),
			LOCTEXT("MoveLayerUpTooltip", "Moves layer up in the execution order."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([EditorData, SelectedLayer, this]()
				{
					EditorData->MoveLayerUp(SelectedLayer);
				})),
			NAME_None,
			EUserInterfaceActionType::Button);
		}
		
		if (bCanMoveLayerDown)
		{
			MenuBuilder.AddMenuEntry(
			LOCTEXT("MoveLayerDownLabel", "Move Layer Down"),
			LOCTEXT("MoveLayerDownTooltip", "Moves layer down in the execution order."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([EditorData, SelectedLayer, this]()
				{
					EditorData->MoveLayerDown(SelectedLayer);
				})),
			NAME_None,
			EUserInterfaceActionType::Button);
		}
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("LayerOperation", LOCTEXT("LayerOperationLabel", "Layer Operations"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("RenameLayerLabel", "Rename Layer"),
			LOCTEXT("RenameLayerTooltip", "Renames the selected layer."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([SelectedLayer]()
				{
					if (SelectedLayer)
					{
						SelectedLayer->RequestRename();
					}
				})),
			NAME_None,
			EUserInterfaceActionType::Button);
	
		if (!bIsBaseLayer)
		{
			if (SelectedLayer->GetLayerState() == EUAFLayerState::Disabled)
			{
				MenuBuilder.AddMenuEntry(
				LOCTEXT("EnableLayerLabel", "Enable Layer"),
				LOCTEXT("EnableLayerTooltip", "Enables the selected layer."),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([EditorData, SelectedLayer]()
					{
						EditorData->SetLayerState(SelectedLayer, EUAFLayerState::Enabled);
					})),
				NAME_None,
				EUserInterfaceActionType::Button);
			}
			else
			{
				MenuBuilder.AddMenuEntry(
				LOCTEXT("DisableLayerLabel", "Disable Layer"),
				LOCTEXT("DisableLayerTooltip", "Disables the selected layer."),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([EditorData, SelectedLayer]()
					{
						EditorData->SetLayerState(SelectedLayer, EUAFLayerState::Disabled);
					})),
				NAME_None,
				EUserInterfaceActionType::Button);
			}
		
			MenuBuilder.AddMenuEntry(
				LOCTEXT("DeleteLayerLabel", "Remove Layer"),
				LOCTEXT("DeleteLayerTooltip", "Removes the selected layer."),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([EditorData, SelectedLayer]()
					{
						EditorData->RemoveLayer(SelectedLayer);
					})),
				NAME_None,
				EUserInterfaceActionType::Button);
		
		}
	}
	MenuBuilder.EndSection();


	// Context menu entry to change a layers providers.
	MenuBuilder.BeginSection("LayerProviders", LOCTEXT("LayerProvidersLabel", "Layer Providers"));
	
	MenuBuilder.AddSubMenu(
		LOCTEXT("ContentProviderTypeLabel", "Content Type"),
		LOCTEXT("ContentProviderTypeTooltip", "Changes the content provider type of this layer."),
		FNewMenuDelegate::CreateLambda([this, bIsBaseLayer](FMenuBuilder& SubMenuBuilder)
		{
			const TSharedRef<SWidget> StructViewer = CreateProviderStructViewer(FUAFLayerContentProviderBase::StaticStruct(), /*bContentProvider=*/true, bIsBaseLayer);
			SubMenuBuilder.AddWidget(StructViewer, FText::GetEmpty(), /*bNoIndent=*/true);
		}));

	// The base layer does not have a blend provider
	if (!bIsBaseLayer)
	{
		MenuBuilder.AddSubMenu(
			LOCTEXT("BlendProviderTypeLabel", "Blend Type"),
			LOCTEXT("BlendProviderTypeTooltip", "Changes the blend provider type of this layer."),
			FNewMenuDelegate::CreateLambda([this, bIsBaseLayer](FMenuBuilder& SubMenuBuilder)
			{
				const TSharedRef<SWidget> StructViewer = CreateProviderStructViewer(FUAFLayerBlendProviderBase::StaticStruct(), /*bContentProvider=*/false, bIsBaseLayer);
				SubMenuBuilder.AddWidget(StructViewer, FText::GetEmpty(), /*bNoIndent=*/true);
			}));
	}

	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SLayerStack::CreateProviderStructViewer(const UScriptStruct* BaseStruct, bool bContentProvider, bool bIsBaseLayer) const
{
	const TSharedRef<FLayerProviderStructFilter> Filter = MakeShared<FLayerProviderStructFilter>();
	Filter->BaseStruct = BaseStruct;
	Filter->bIsBaseLayer = bIsBaseLayer;

	FStructViewerInitializationOptions Options;
	Options.Mode = EStructViewerMode::StructPicker;
	Options.DisplayMode = EStructViewerDisplayMode::ListView;
	Options.NameTypeToDisplay = EStructViewerNameTypeToDisplay::DisplayName;
	Options.StructFilter = Filter;
	Options.bShowNoneOption = false;
	Options.bAllowViewOptions = false;

	const FOnStructPicked OnPicked = FOnStructPicked::CreateSP(this, &SLayerStack::OnProviderStructPicked, bContentProvider);
	
	return SNew(SBox)
		.WidthOverride(280.0f)
		.MaxDesiredHeight(400.0f)
		[
			FModuleManager::LoadModuleChecked<FStructViewerModule>("StructViewer").CreateStructViewer(Options, OnPicked)
		];
}

void SLayerStack::OnProviderStructPicked(const UScriptStruct* PickedStruct, bool bContentProvider) const
{
	UUAFLayer* SelectedLayer = GetSelectedLayer();
	UUAFLayerStack_EditorData* EditorData = GetEditorData();
	if (PickedStruct && SelectedLayer && EditorData)
	{
		if (bContentProvider)
		{
			EditorData->SetLayerContentProviderType(SelectedLayer, PickedStruct);
		}
		else
		{
			EditorData->SetLayerBlendProviderType(SelectedLayer, PickedStruct);
		}
	}

	FSlateApplication::Get().DismissAllMenus();
}

void SLayerStack::OnLayerLayoutChanged()
{
	// Dismiss any open transient menus that may be parented under the row widgets we are about to regenerate.
	// Closing them now, while the rows are still valid, avoids any potential touching of freed state during a deferred teardown.
	FSlateApplication::Get().DismissAllMenus();
	
	CacheLayersForList();
	LayerListView->RebuildList();

	// SetObjects broadcasts OnRowsRefreshed, which rebuilds the stack modifier list.
	UUAFLayerStack_EditorData* EditorData = GetEditorData();
	if (StackModifiersRowGenerator.IsValid() && EditorData != nullptr)
	{
		StackModifiersRowGenerator->SetObjects({ EditorData });
	}
	else
	{
		RebuildStackModifiersList();
	}
}

void SLayerStack::OnLayerSelectionChanged(const TWeakObjectPtr<UUAFLayer> SelectedLayer) const
{
	if (const TSharedPtr<FLayerStackListItem> SelectedItem = FindListItemForLayer(SelectedLayer.Get()))
	{
		LayerListView->SetSelection(SelectedItem);
	}
	else
	{
		LayerListView->ClearSelection();
	}
}


void SLayerStack::SelectLayer(UUAFLayer* InLayer) const
{
	if (LayerListView.IsValid() && InLayer != nullptr)
	{
		if (const TSharedPtr<FLayerStackListItem> NewItem = FindListItemForLayer(InLayer))
		{
			// Mouse-click signalling is what syncs the details panel.
			LayerListView->SetSelection(NewItem, ESelectInfo::OnMouseClick);
		}
	}
}

void SLayerStack::OnNewLayerAdded(const TWeakObjectPtr<UUAFLayer> NewLayer) const
{
	const TSharedPtr<FLayerStackListItem> NewItem = FindListItemForLayer(NewLayer.Get());
	if (!NewItem.IsValid())
	{
		return;
	}

	LayerListView->SetSelection(NewItem);

	// Target the row after the new layer so the drop zone below it scrolls into view too
	const int32 NewItemIndex = CachedListItems.Find(NewItem);
	const int32 ScrollTargetIndex = FMath::Min(NewItemIndex + 1, CachedListItems.Num() - 1);
	LayerListView->RequestScrollIntoView(CachedListItems[ScrollTargetIndex]);
}

void SLayerStack::CacheLayersForList()
{
	UUAFLayerStack_EditorData* EditorData = GetEditorData();
	if (!EditorData)
	{
		CachedListItems.Empty();
		return;
	}

	const TArray<TObjectPtr<UUAFLayer>> Layers = EditorData->GetAllLayers();
	TArray<TSharedPtr<FLayerStackListItem>> NewListItems;
	NewListItems.Reserve(Layers.Num() + 1);
	for (const TObjectPtr<UUAFLayer>& Layer : Layers)
	{
		// Reuse existing items so the list view keeps the selection across layout changes
		TSharedPtr<FLayerStackListItem> Item = FindListItemForLayer(Layer);
		if (!Item.IsValid())
		{
			Item = MakeShared<FLayerStackLayerItem>(Layer);
		}
		NewListItems.Add(Item);
	}

	if (!AssetDropZoneItem.IsValid())
	{
		AssetDropZoneItem = MakeShared<FLayerStackAssetDropZoneItem>();
	}
	NewListItems.Add(AssetDropZoneItem);

	CachedListItems = MoveTemp(NewListItems);
}

UUAFLayer* SLayerStack::GetSelectedLayer() const
{
	if (LayerListView.IsValid())
	{
		const TArray<TSharedPtr<FLayerStackListItem>> SelectedItems = LayerListView->GetSelectedItems();
		if (SelectedItems.Num() > 0 && SelectedItems[0].IsValid())
		{
			return SelectedItems[0]->GetLayer();
		}
	}
	return nullptr;
}

TSharedPtr<FLayerStackListItem> SLayerStack::FindListItemForLayer(const UUAFLayer* InLayer) const
{
	if (InLayer)
	{
		for (const TSharedPtr<FLayerStackListItem>& Item : CachedListItems)
		{
			if (Item->GetLayer() == InLayer)
			{
				return Item;
			}
		}
	}
	return nullptr;
}

TSharedRef<SWidget> SLayerStack::CreateAddLayerButton(UUAFLayerStack_EditorData* EditorData)
{
	return SNew(SBorder)
		.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("Layer.WhiteBackground")))
		.BorderBackgroundColor(FStyleColors::AccentGreen)
		[
			SNew(SButton)
			.ContentPadding(FMargin(20.0f, 5.0f))
			.ButtonStyle(FUAFLayeringStyle::Get(), "AddLayerButton")
			.ForegroundColor(FStyleColors::White)
			.ToolTipText(LOCTEXT("AddLayerTooltip", "Adds a new layer"))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.OnReleased_Lambda([WeakEditorData = TWeakObjectPtr<UUAFLayerStack_EditorData>(EditorData)]()
				{
					if (UUAFLayerStack_EditorData* PinnedEditorData = WeakEditorData.Get())
					{
						PinnedEditorData->AddDefaultAssetBasedLayer(FAssetData());
					}
				})
			.Content()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.Padding(5.0f)
				.AutoWidth()
				[
					SNew(SImage)
					.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("Layer.AddLayerIcon")))
				]
				+ SHorizontalBox::Slot()
				.Padding(5.0f)
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AddLayerLabel", "Add Layer"))
				]
			]
		];
}

}
#undef LOCTEXT_NAMESPACE
