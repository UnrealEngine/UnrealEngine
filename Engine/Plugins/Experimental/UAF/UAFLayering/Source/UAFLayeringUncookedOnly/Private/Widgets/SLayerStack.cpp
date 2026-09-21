// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SLayerStack.h"

#include "AnimNextAnimGraphSettings.h"
#include "UAFLayerStack.h"
#include "IWorkspaceEditor.h"
#include "LayerDragDropOp.h"
#include "UncookedOnlyUtils.h"
#include "UAFLayerStack_EditorData.h"
#include "Layers/UAFLayer.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "UAFLayeringStyle.h"
#include "SAssetDropTarget.h"
#include "LayeringUncookedOnlyTypes.h"
#include "ScopedTransaction.h"
#include "Layers/LayeringEditorUtils.h"
#include "Layers/UAFBaseLayer.h"
#include "Layers/UAFLayerAssetProvider.h"
#include "Layers/UAFLayerDefaultBlendProvider.h"
#include "Layers/UAFLayerContentProviderBase.h"
#include "Layers/UAFLayerBlendProviderBase.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Modules/ModuleManager.h"
#include "Framework/Application/SlateApplication.h"
#include "StructUtils/InstancedStruct.h"
#include "StructViewerModule.h"

#define LOCTEXT_NAMESPACE "FUAFLayerStackWidget"

namespace UE::UAF::Layering
{

void SLayerStack::PrivateRegisterAttributes(FSlateAttributeInitializer&)
{
}

bool FLayerProviderStructFilter::IsStructAllowed(const FStructViewerInitializationOptions&, const UScriptStruct* InStruct, TSharedRef<FStructViewerFilterFuncs>)
{
	if (InStruct == nullptr || BaseStruct == nullptr || InStruct == BaseStruct
		|| !InStruct->IsChildOf(BaseStruct)
		|| InStruct->HasMetaData(TEXT("Hidden")))
	{
		return false;
	}
	
	if (InStruct->IsChildOf(FUAFLayerContentProviderBase::StaticStruct()))
	{
		TInstancedStruct<FUAFLayerContentProviderBase> ContentProvider;
		ContentProvider.InitializeAsScriptStruct(InStruct);

		return LayeringEditor::FUAFLayeringEditorUtils::IsProviderSupportedOnLayer(ContentProvider.Get().GetSupportedLayers(), bIsBaseLayer);
	}

	if (InStruct->IsChildOf(FUAFLayerBlendProviderBase::StaticStruct()))
	{
		TInstancedStruct<FUAFLayerBlendProviderBase> BlendProvider;
		BlendProvider.InitializeAsScriptStruct(InStruct);

		return LayeringEditor::FUAFLayeringEditorUtils::IsProviderSupportedOnLayer(BlendProvider.Get().GetSupportedLayers(), bIsBaseLayer);
	}

	return true;
}

void SLayerStack::Construct(const FArguments& InArgs)
{
	// args
	LayerStack = InArgs._LayerStack;
	WeakWorkspaceEditor = InArgs._WorkspaceEditor;
	ensure(LayerStack.IsValid());

	UUAFLayerStack_EditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack.Get());
	EditorData->OnLayerLayoutChanged.AddSP(this, &SLayerStack::OnLayerLayoutChanged);
	EditorData->OnLayerSelectionChanged.AddSP(this, &SLayerStack::OnLayerSelectionChanged);
	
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
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					[
						SAssignNew(LayerListView, SListView<TWeakObjectPtr<UUAFLayer>>)
						.ListViewStyle(FUAFLayeringStyle::Get(), "LayerStack.ListView")
						.ListItemsSource(&CachedLayerPointers)
						.OnGenerateRow(this, &SLayerStack::GenerateLayerRow)
						.ClearSelectionOnClick(true)
						.SelectionMode(ESelectionMode::Single)
						.OnSelectionChanged(this, &SLayerStack::OnListSelectionChanged)
						.OnContextMenuOpening(this, &SLayerStack::OnConstructContextMenu)
					]
					+ SVerticalBox::Slot()
					.MinHeight(50.0f)
					.AutoHeight()
					.VAlign(VAlign_Top)
					.Padding(20.0f)
					[
						SNew(SAssetDropTarget)
						.bSupportsMultiDrop(false)
						.OnAreAssetsAcceptableForDrop_Lambda([](TArrayView<FAssetData> InAssets)
							{
								const TArray<UClass*> AllowedClasses = UAnimNextAnimGraphSettings::GetAllowedAssetClasses();
								for (const FAssetData& AssetData : InAssets)
								{
									if (AllowedClasses.Contains(AssetData.GetClass()))
									{
										return true;
									}
								}
								return false;
							})
						.OnAssetsDropped_Lambda([EditorData](const FDragDropEvent&, TArrayView<FAssetData> InAssets)
							{
								const TArray<UClass*> AllowedClasses = UAnimNextAnimGraphSettings::GetAllowedAssetClasses();
								for (const FAssetData& AssetData : InAssets)
								{
									if (AllowedClasses.Contains(AssetData.GetClass()))
									{
										EditorData->AddDefaultAssetBasedLayer(AssetData);
									}
								}
							})
						[
							SNew(SBorder)
							.VAlign(VAlign_Fill)
							.HAlign(HAlign_Fill)
							.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("Layer.AddLayerBackground")))
							.ToolTipText(LOCTEXT("AddLayerTooltip", "Adds a new layer"))
							[
								SNew(SButton)
								.ContentPadding(FMargin(10.0F))
								.ButtonStyle(FUAFLayeringStyle::Get(), "AddLayerButton")
								.ForegroundColor(FSlateColor::UseForeground())
								.HAlign(HAlign_Center)
								.VAlign(VAlign_Center)
								.OnReleased_Lambda([EditorData]()
									{
										EditorData->AddDefaultAssetBasedLayer(FAssetData());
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
							]
						]
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.VAlign(VAlign_Bottom)
			.Padding(0.0f, 20.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBorder)
					.Padding(10.0f)
					.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("LayerStack.InnerBorder")))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SBorder)
							.VAlign(VAlign_Center)
							.HAlign(HAlign_Center)
							.Padding(10.0f)
							.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("Layer.Background")))
							[
								SNew(SImage)
								.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("Layer.PoseIconBig")))
							]
						]
						+ SHorizontalBox::Slot()
						.Padding(10.0f, 10.0f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							[
								SNew(STextBlock)
								.Text(LOCTEXT("FinalCachedPoseLabel", "Layer Stack Output Pose"))
								.ToolTipText(LOCTEXT("FinalCachedPoseTooltip", "Set this to cache the final output pose of the whole layer stack"))
							]
						]
					]
				]
				+ SHorizontalBox::Slot()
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
}

SLayerStack::~SLayerStack()
{
	LayerListView->ClearItemsSource();
	CachedLayerPointers.Empty();
}

FReply SLayerStack::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Delete)
	{
		// Removes the selected layer in the layer stack, unless it is the base layer
		if (LayerListView.IsValid() && LayerStack.IsValid())
		{
			UUAFLayerStack_EditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack.Get());
			TArray<TWeakObjectPtr<UUAFLayer>> SelectedLayers = LayerListView->GetSelectedItems();
			
			if (EditorData && SelectedLayers.Num() > 0 && SelectedLayers[0].IsValid())
			{
				UUAFLayer* SelectedLayer = SelectedLayers[0].Get();
				if (!EditorData->IsBaseLayer(SelectedLayer))
				{
					EditorData->RemoveLayer(SelectedLayer);
					return FReply::Handled();
				}
			}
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

void SLayerStack::OnListSelectionChanged(TWeakObjectPtr<UUAFLayer> SelectedItem, ESelectInfo::Type SelectInfo) const
{
	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> SharedWorkspaceEditor = WeakWorkspaceEditor.Pin())
	{
		if (SelectedItem.IsValid())
		{
			SharedWorkspaceEditor->SetDetailsObjects({ SelectedItem.Get() });
		}
		else
		{
			SharedWorkspaceEditor->SetDetailsObjects({ LayerStack.Get() });
			LayerListView->ClearSelection();
		}
	}
}

TSharedRef<ITableRow> SLayerStack::GenerateLayerRow(TWeakObjectPtr<UUAFLayer> Item, const TSharedRef<STableViewBase>& OwnerTable) const
{
	return SNew(STableRow<TWeakObjectPtr<UUAFLayer>>, OwnerTable)
		.Padding(3.0f)
		.Style(FUAFLayeringStyle::Get(), "LayerStack.ListViewRow")
		.ShowWires(true)
		.ShowSelection(true)
		.OnDragDetected_Lambda([Item](const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
			{
				if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
				{
					// Check if this is a base layer, we won't allow drag and drop operations on these 
					if (Item.IsValid() && !Item->IsA<UUAFBaseLayer>())
					{
						const TSharedRef<FLayerDragDropOp> DragDropOp = FLayerDragDropOp::New(Item);
						return FReply::Handled().BeginDragDrop(DragDropOp);
					}
				}

				return FReply::Unhandled();
			})
		.OnCanAcceptDrop_Lambda([](const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TWeakObjectPtr<UUAFLayer> TargetItem) -> TOptional<EItemDropZone>
			{
				TOptional<EItemDropZone> ReturnedDropZone = DropZone;
				const TSharedPtr<FLayerDragDropOp> LayerDragDropOp = DragDropEvent.GetOperationAs<FLayerDragDropOp>();
				if (LayerDragDropOp.IsValid())
				{
					// If the target is a base layer, we can only drop below it 
					if (TargetItem.IsValid() && TargetItem->IsA<UUAFBaseLayer>())
					{
						ReturnedDropZone = EItemDropZone::BelowItem;
					}
				}

				return ReturnedDropZone;
			})
		.OnAcceptDrop_Lambda([this](const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TWeakObjectPtr<UUAFLayer> TargetItem) -> FReply
			{
				const TSharedPtr<FLayerDragDropOp> LayerDragDropOp = DragDropEvent.GetOperationAs<FLayerDragDropOp>();
				if (LayerDragDropOp.IsValid() && LayerStack.IsValid() && LayerDragDropOp->DraggedLayer.IsValid())
				{
					UUAFLayerStack_EditorData* EditorData = UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack.Get());
					if (EditorData)
					{
						int32 TargetIndex = EditorData->GetIndexForLayer(TargetItem.Get(), EBaseLayerInclusion::Exclude);
						if (DropZone == EItemDropZone::BelowItem)
						{
							TargetIndex += 1;
						}
					
						EditorData->MoveLayerToIndex(LayerDragDropOp->DraggedLayer.Get(), TargetIndex);
						
						return FReply::Handled();
					}
				}
				return FReply::Unhandled();
			})
		[
			Item.IsValid() ? Item->CreateLayerWidget(SharedThis(this)) : SNullWidget::NullWidget
		];
}
	
TSharedPtr<SWidget> SLayerStack::OnConstructContextMenu() const
{
	TArray<TWeakObjectPtr<UUAFLayer>> SelectedLayers = LayerListView->GetSelectedItems();
	if (SelectedLayers.Num() == 0 || !SelectedLayers[0].IsValid())
	{
		return SNullWidget::NullWidget;
	}
	
	UUAFLayerStack_EditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack.Get());
	if (!EditorData)
	{
		return SNullWidget::NullWidget;
	}
	
	UUAFLayer* SelectedLayer = SelectedLayers[0].Get();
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
	if (PickedStruct && LayerListView.IsValid() && LayerStack.IsValid())
	{
		TArray<TWeakObjectPtr<UUAFLayer>> SelectedLayers = LayerListView->GetSelectedItems();
		if (SelectedLayers.Num() > 0 && SelectedLayers[0].IsValid())
		{
			if (UUAFLayerStack_EditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack.Get()))
			{
				if (bContentProvider)
				{
					EditorData->SetLayerContentProviderType(SelectedLayers[0].Get(), PickedStruct);
				}
				else
				{
					EditorData->SetLayerBlendProviderType(SelectedLayers[0].Get(), PickedStruct);
				}
			}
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
}

void SLayerStack::OnLayerSelectionChanged(const TWeakObjectPtr<UUAFLayer> SelectedLayer) const
{
	if (SelectedLayer.IsValid())
	{
		LayerListView->SetSelection(SelectedLayer);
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
		// Mouse-click signalling is what syncs the details panel.
		LayerListView->SetSelection(InLayer, ESelectInfo::OnMouseClick);
	}
}

void SLayerStack::CacheLayersForList()
{
	if (!LayerStack.IsValid())
	{
		CachedLayerPointers.Empty();
		return;
	}
		
	UUAFLayerStack_EditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(LayerStack.Get());
	if (!EditorData)
	{
		CachedLayerPointers.Empty();
		return;
	}
		
	const TArray<TObjectPtr<UUAFLayer>> Layers = EditorData->GetAllLayers();
	CachedLayerPointers.Reset(Layers.Num());
	for (const TObjectPtr<UUAFLayer>& Layer : Layers)
	{
		CachedLayerPointers.Add(Layer);
	}
}
	
}
#undef LOCTEXT_NAMESPACE
	
