// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularRigTreeView.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "ControlRig.h"
#include "ControlRigEditorStyle.h"
#include "Editor/Hierarchy/DragDrop/ModularRigHierarchyElementDragDropOp.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "ModularRig.h"
#include "Settings/ControlRigSettings.h"

#define LOCTEXT_NAMESPACE "SModularRigTreeView"

const FName SModularRigTreeView::Column_Warnings = TEXT("Warnings");
const FName SModularRigTreeView::Column_Connector = TEXT("Connector");
const FName SModularRigTreeView::Column_ModuleName = TEXT("ModuleName");
const FName SModularRigTreeView::Column_ModuleClass = TEXT("ModuleClass");

void SModularRigTreeView::Construct(const FArguments& InArgs)
{
	Delegates = InArgs._RigTreeDelegates;
	bAutoScrollEnabled = InArgs._AutoScrollEnabled;

	FilterText = InArgs._FilterText;

	STreeView<TSharedPtr<FModularRigHierarchyTreeElement>>::FArguments SuperArgs;
	SuperArgs.HeaderRow(InArgs._HeaderRow);
	SuperArgs.TreeItemsSource(&RootElements);
	SuperArgs.SelectionMode(ESelectionMode::Multi);
	SuperArgs.OnGenerateRow(this, &SModularRigTreeView::MakeTableRowWidget, false);
	SuperArgs.OnGetChildren(this, &SModularRigTreeView::HandleGetChildrenForTree);
	SuperArgs.OnSelectionChanged(FOnModularRigTreeSelectionChanged::CreateRaw(&Delegates, &FModularRigHierarchyTreeDelegates::HandleSelectionChanged));
	SuperArgs.HighlightParentNodesForSelection(true);
	SuperArgs.AllowInvisibleItemSelection(true);  //without this we deselect everything when we filter or we collapse
	SuperArgs.OnMouseButtonClick(Delegates.OnMouseButtonClick);
	SuperArgs.OnMouseButtonDoubleClick(Delegates.OnMouseButtonDoubleClick);
	SuperArgs.OnSetExpansionRecursive(this, &SModularRigTreeView::SetExpansionRecursive);

	SuperArgs.ShouldStackHierarchyHeaders_Lambda([]() -> bool {
		return UControlRigEditorSettings::Get()->bShowStackedHierarchy;
	});
	SuperArgs.OnGeneratePinnedRow(this, &SModularRigTreeView::MakeTableRowWidget, true);
	SuperArgs.MaxPinnedItems_Lambda([]() -> int32
	{
		return FMath::Max<int32>(1, UControlRigEditorSettings::Get()->MaxStackSize);
	});

	STreeView<TSharedPtr<FModularRigHierarchyTreeElement>>::Construct(SuperArgs);

	LastMousePosition = FVector2D::ZeroVector;
	TimeAtMousePosition = 0.0;
}

void SModularRigTreeView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	STreeView<TSharedPtr<FModularRigHierarchyTreeElement, ESPMode::ThreadSafe>>::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	const FGeometry PaintGeometry = GetPaintSpaceGeometry();
	const FVector2D MousePosition = FSlateApplication::Get().GetCursorPos();

	if(PaintGeometry.IsUnderLocation(MousePosition))
	{
		const FVector2D WidgetPosition = PaintGeometry.AbsoluteToLocal(MousePosition);

		static constexpr float SteadyMousePositionTolerance = 5.f;

		if(LastMousePosition.Equals(MousePosition, SteadyMousePositionTolerance))
		{
			TimeAtMousePosition += InDeltaTime;
		}
		else
		{
			LastMousePosition = MousePosition;
			TimeAtMousePosition = 0.0;
		}

		static constexpr float AutoScrollStartDuration = 0.5f; // in seconds
		static constexpr float AutoScrollDistance = 24.f; // in pixels
		static constexpr float AutoScrollSpeed = 150.f;

		if(TimeAtMousePosition > AutoScrollStartDuration && FSlateApplication::Get().IsDragDropping())
		{
			if((WidgetPosition.Y < AutoScrollDistance) || (WidgetPosition.Y > PaintGeometry.Size.Y - AutoScrollDistance))
			{
				if(bAutoScrollEnabled)
				{
					const bool bScrollUp = (WidgetPosition.Y < AutoScrollDistance);

					const float DeltaInSlateUnits = (bScrollUp ? -InDeltaTime : InDeltaTime) * AutoScrollSpeed; 
					ScrollBy(GetCachedGeometry(), DeltaInSlateUnits, EAllowOverscroll::No);
				}
			}
			else
			{
				const TSharedPtr<FModularRigHierarchyTreeElement>* Item = FindItemAtPosition(MousePosition);
				if(Item && Item->IsValid())
				{
					if(!IsItemExpanded(*Item))
					{
						SetItemExpansion(*Item, true);
					}
				}
			}
		}
	}

	if (bRequestRenameSelected)
	{
		RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float) {
			TArray<TSharedPtr<FModularRigHierarchyTreeElement>> SelectedItems = GetSelectedItems();
			if (SelectedItems.Num() == 1)
			{
				SelectedItems[0]->RequestRename();
			}
			return EActiveTimerReturnType::Stop;
		}));
		bRequestRenameSelected = false;
	}

	// Show the schematic viewport while drag-dropping
	const TSharedPtr<FDragDropOperation> DragDropOp = FSlateApplication::Get().GetDragDroppingContent();
	const bool bIsDragDropping = DragDropOp.IsValid() && DragDropOp->IsOfType<FModularRigHierarchyElementDragDropOp>();
	if (bIsDragDropping)
	{
		constexpr bool bForceShowSchematicViewport = true;
		ShowSchematicViewportOverride.OverrideDuringDragDrop(bForceShowSchematicViewport);
	}
}

TSharedPtr<FModularRigHierarchyTreeElement> SModularRigTreeView::FindElement(const FString& InElementKey)
{
	for (TSharedPtr<FModularRigHierarchyTreeElement> Root : RootElements)
	{
		if (TSharedPtr<FModularRigHierarchyTreeElement> Found = FindElement(InElementKey, Root))
		{
			return Found;
		}
	}

	return TSharedPtr<FModularRigHierarchyTreeElement>();
}

TSharedPtr<FModularRigHierarchyTreeElement> SModularRigTreeView::FindElement(const FString& InElementKey, TSharedPtr<FModularRigHierarchyTreeElement> CurrentItem)
{
	if (CurrentItem->Key == InElementKey)
	{
		return CurrentItem;
	}

	for (int32 ChildIndex = 0; ChildIndex < CurrentItem->Children.Num(); ++ChildIndex)
	{
		TSharedPtr<FModularRigHierarchyTreeElement> Found = FindElement(InElementKey, CurrentItem->Children[ChildIndex]);
		if (Found.IsValid())
		{
			return Found;
		}
	}

	return TSharedPtr<FModularRigHierarchyTreeElement>();
}

bool SModularRigTreeView::AddElement(FString InKey, FString InParentKey, bool bApplyFilterText)
{
	if(ElementMap.Contains(InKey))
	{
		return false;
	}

	if (!InKey.IsEmpty())
	{
		const FString ModulePath = InKey;

		bool bFilteredOutElement = false;
		const FString FilterTextString = FilterText.Get().ToString();
		if(!FilterTextString.IsEmpty())
		{
			FString StringToSearch = InKey;
			(void)FRigHierarchyModulePath(StringToSearch).Split(nullptr, &StringToSearch);
			
			if(!StringToSearch.Contains(FilterTextString, ESearchCase::IgnoreCase))
			{
				bFilteredOutElement = true;
			}
		}

		TArray<FRigHierarchyModulePath> FilteredConnectors;
		if (const UModularRig* ModularRig = Delegates.GetModularRig())
		{
			const FModularRigModel& Model = ModularRig->GetModularRigModel();
			
			if (const FRigModuleInstance* Module = ModularRig->FindModule(*ModulePath))
			{
				if (const UControlRig* ModuleRig = Module->GetRig())
				{
					const UControlRig* CDO = ModuleRig->GetClass()->GetDefaultObject<UControlRig>();
					const TArray<FRigModuleConnector>& Connectors = CDO->GetRigModuleSettings().ExposedConnectors;

					for (const FRigModuleConnector& Connector : Connectors)
					{
						if (Connector.IsPrimary())
						{
							continue;
						}

						const FRigHierarchyModulePath Key(ModulePath, Connector.Name);
						bool bShouldFilterByConnectorType = true;

						if(!FilterTextString.IsEmpty())
						{
							const bool bMatchesFilter = Connector.Name.Contains(FilterTextString, ESearchCase::IgnoreCase);
							if(bFilteredOutElement)
							{
								if(!bMatchesFilter)
								{
									continue;
								}
							}
							bShouldFilterByConnectorType = !bMatchesFilter;
						}

						if(bShouldFilterByConnectorType)
						{
							if(Delegates.ShouldAlwaysShowConnector(Key.GetPathFName()))
							{
								bShouldFilterByConnectorType = false;
							}
						}

						if(bShouldFilterByConnectorType)
						{
							const UControlRigEditorSettings* Settings = GetDefault<UControlRigEditorSettings>();

							const bool bIsConnected = Model.Connections.HasConnection(FRigElementKey(Key.GetPathFName(), ERigElementType::Connector));

							const bool bShowUnresolvedConnectors = Settings->HasAnyModularRigHierarchyConnectorVisibilityFlags(EModularRigHierarchyEditorConnectorVisibilityFlags::ShowUnresolvedConnectors);
							const bool bShowOptionalConnectors = Settings->HasAnyModularRigHierarchyConnectorVisibilityFlags(EModularRigHierarchyEditorConnectorVisibilityFlags::ShowOptionalConnectors);
							const bool bShowSecondaryConnectors = Settings->HasAnyModularRigHierarchyConnectorVisibilityFlags(EModularRigHierarchyEditorConnectorVisibilityFlags::ShowSecondaryConnectors);

							if (bIsConnected || !bShowUnresolvedConnectors)
							{
								if (Connector.IsOptional())
								{
									if (!bShowOptionalConnectors)
									{
										continue;
									}
								}
								else if (Connector.IsSecondary())
								{
									if (!bShowSecondaryConnectors)
									{
										continue;
									}
								}
							}
						}

						FilteredConnectors.Add(Key);
					}
				}
			}
		}
		
		if(bFilteredOutElement && bApplyFilterText && FilteredConnectors.IsEmpty())
		{
			return false;
		}
		
		TSharedPtr<FModularRigHierarchyTreeElement> NewItem = MakeShared<FModularRigHierarchyTreeElement>(InKey, SharedThis(this), true);

		ElementMap.Add(InKey, NewItem);
		if (!InParentKey.IsEmpty())
		{
			ParentMap.Add(InKey, InParentKey);

			TSharedPtr<FModularRigHierarchyTreeElement>* FoundItem = ElementMap.Find(InParentKey);
			check(FoundItem);
			FoundItem->Get()->Children.Add(NewItem);
		}
		else
		{
			RootElements.Add(NewItem);
		}

		SetItemExpansion(NewItem, true);

		for (const FString& Key : FilteredConnectors)
		{
			TSharedPtr<FModularRigHierarchyTreeElement> ConnectorItem = MakeShared<FModularRigHierarchyTreeElement>(Key, SharedThis(this), false);
			NewItem.Get()->Children.Add(ConnectorItem);
			ElementMap.Add(Key, ConnectorItem);
			ParentMap.Add(Key, InKey);
		}
	}

	return true;
}

bool SModularRigTreeView::AddElement(const FRigModuleInstance* InElement, bool bApplyFilterText)
{
	check(InElement);
	
	if (ElementMap.Contains(InElement->Name.ToString()))
	{
		return false;
	}

	const UModularRig* ModularRig = Delegates.GetModularRig();

	if(!AddElement(InElement->Name.ToString(), FString(), bApplyFilterText))
	{
		return false;
	}

	if (ElementMap.Contains(InElement->Name.ToString()))
	{
		if(ModularRig)
		{
			const FName ParentModuleName = ModularRig->GetParentModuleName(InElement->Name);
			if (!ParentModuleName.IsNone())
			{
				if(const FRigModuleInstance* ParentElement = ModularRig->FindModule(ParentModuleName))
				{
					AddElement(ParentElement, false);

					if(ElementMap.Contains(ParentModuleName.ToString()))
					{
						ReparentElement(InElement->Name.ToString(), ParentModuleName.ToString());
					}
				}
			}
		}
	}

	return true;
}

void SModularRigTreeView::AddSpacerElement()
{
	AddElement(FString(), FString());
}

bool SModularRigTreeView::ReparentElement(const FString InKey, const FString InParentKey)
{
	if (InKey.IsEmpty() || InKey == InParentKey)
	{
		return false;
	}

	TSharedPtr<FModularRigHierarchyTreeElement>* FoundItem = ElementMap.Find(InKey);
	if (FoundItem == nullptr)
	{
		return false;
	}

	if (const FString* ExistingParentKey = ParentMap.Find(InKey))
	{
		if (*ExistingParentKey == InParentKey)
		{
			return false;
		}

		if (TSharedPtr<FModularRigHierarchyTreeElement>* ExistingParent = ElementMap.Find(*ExistingParentKey))
		{
			(*ExistingParent)->Children.Remove(*FoundItem);
		}

		ParentMap.Remove(InKey);
	}
	else
	{
		if (InParentKey.IsEmpty())
		{
			return false;
		}

		RootElements.Remove(*FoundItem);
	}

	if (!InParentKey.IsEmpty())
	{
		ParentMap.Add(InKey, InParentKey);

		TSharedPtr<FModularRigHierarchyTreeElement>* FoundParent = ElementMap.Find(InParentKey);
		if(FoundParent)
		{
			FoundParent->Get()->Children.Add(*FoundItem);
		}
	}
	else
	{
		RootElements.Add(*FoundItem);
	}

	return true;
}

void SModularRigTreeView::RefreshTreeView(bool bRebuildContent)
{
	TMap<FString, bool> ExpansionState;
	TArray<FName> Selection;

	if(bRebuildContent)
	{
		for (TPair<FString, TSharedPtr<FModularRigHierarchyTreeElement>> Pair : ElementMap)
		{
			ExpansionState.FindOrAdd(Pair.Key) = IsItemExpanded(Pair.Value);
		}

		// internally save expansion states before rebuilding the tree, so the states can be restored later
		SaveAndClearSparseItemInfos();

		RootElements.Reset();
		ElementMap.Reset();
		ParentMap.Reset();

		Selection = GetSelectedModuleNames();
	}

	if(bRebuildContent)
	{
		const UModularRig* ModularRig = Delegates.GetModularRig();
		if(ModularRig)
		{
			ModularRig->ForEachModule([&](const FRigModuleInstance* Element)
			{
				AddElement(Element, true);
				return true;
			});

			ModularRig->GetModularRigModel().ForEachModule([&](const FRigModuleReference* Reference)
			{
				if (!ModularRig->FindModule(Reference->Name))
				{
					AddElement(Reference->Name.ToString());
				}
				return true;
			});

			// expand all elements upon the initial construction of the tree
			if (ExpansionState.Num() < ElementMap.Num())
			{
				for (const TPair<FString, TSharedPtr<FModularRigHierarchyTreeElement>>& Element : ElementMap)
				{
					if (!ExpansionState.Contains(Element.Key))
					{
						SetItemExpansion(Element.Value, true);
					}
				}
			}

			for (const auto& Pair : ElementMap)
			{
				RestoreSparseItemInfos(Pair.Value);
			}

			if (RootElements.Num() > 0)
			{
				AddSpacerElement();
			}
		}
	}
	else
	{
		if (RootElements.Num()> 0)
		{
			// elements may be added at the end of the list after a spacer element
			// we need to remove the spacer element and re-add it at the end
			RootElements.RemoveAll([](TSharedPtr<FModularRigHierarchyTreeElement> InElement)
			{
				return InElement.Get()->Key == FString();
			});
			AddSpacerElement();
		}
	}

	RequestTreeRefresh();
	{
		TGuardValue<bool> Guard(Delegates.bSuspendSelectionDelegate, true);
		ClearSelection();

		if(!Selection.IsEmpty())
		{
			TArray<TSharedPtr<FModularRigHierarchyTreeElement>> SelectedElements;
			for(const FName& SelectedModuleName : Selection)
			{
				if(const TSharedPtr<FModularRigHierarchyTreeElement> ElementToSelect = FindElement(SelectedModuleName.ToString()))
				{
					SelectedElements.Add(ElementToSelect);
				}
			}
			if(!SelectedElements.IsEmpty())
			{
				SetSelection(SelectedElements);
			}
		}
	}
}

TSharedRef<ITableRow> SModularRigTreeView::MakeTableRowWidget(TSharedPtr<FModularRigHierarchyTreeElement> InItem,
	const TSharedRef<STableViewBase>& OwnerTable, bool bPinned)
{
	return InItem->MakeTreeRowWidget(OwnerTable, InItem.ToSharedRef(), SharedThis(this), bPinned);
}

void SModularRigTreeView::HandleGetChildrenForTree(TSharedPtr<FModularRigHierarchyTreeElement> InItem,
	TArray<TSharedPtr<FModularRigHierarchyTreeElement>>& OutChildren)
{
	OutChildren = InItem.Get()->Children;
}

TArray<FName> SModularRigTreeView::GetSelectedModuleNames() const
{
	TArray<FName> ModuleNames;
	TArray<TSharedPtr<FModularRigHierarchyTreeElement>> SelectedElements = GetSelectedItems();
	for(const TSharedPtr<FModularRigHierarchyTreeElement>& SelectedElement : SelectedElements)
	{
		if (SelectedElement.IsValid())
		{
			ModuleNames.AddUnique(SelectedElement->ModuleName);
		}
	}
	return ModuleNames;
}

void SModularRigTreeView::SetSelection(const TArray<TSharedPtr<FModularRigHierarchyTreeElement>>& InSelection) 
{
	ClearSelection();
	SetItemSelection(InSelection, true, ESelectInfo::Direct);
}

const TSharedPtr<FModularRigHierarchyTreeElement>* SModularRigTreeView::FindItemAtPosition(FVector2D InScreenSpacePosition) const
{
	if (ItemsPanel.IsValid() && SListView<TSharedPtr<FModularRigHierarchyTreeElement>>::HasValidItemsSource())
	{
		FArrangedChildren ArrangedChildren(EVisibility::Visible);
		const int32 Index = FindChildUnderPosition(ArrangedChildren, InScreenSpacePosition);
		if (ArrangedChildren.IsValidIndex(Index))
		{
			TSharedRef<SModularRigHierarchyTreeItem> ItemWidget = StaticCastSharedRef<SModularRigHierarchyTreeItem>(ArrangedChildren[Index].Widget);
			if (ItemWidget->WeakRigTreeElement.IsValid())
			{
				const FString Key = ItemWidget->WeakRigTreeElement.Pin()->Key;
				const TSharedPtr<FModularRigHierarchyTreeElement>* ResultPtr = SListView<TSharedPtr<FModularRigHierarchyTreeElement>>::GetItems().FindByPredicate([Key](const TSharedPtr<FModularRigHierarchyTreeElement>& Item) -> bool
					{
						return Item->Key == Key;
					});

				if (ResultPtr)
				{
					return ResultPtr;
				}
			}
		}
	}
	return nullptr;
}

void SModularRigTreeView::SetExpansionRecursive(TSharedPtr<FModularRigHierarchyTreeElement> InElement, bool bShouldBeExpanded)
{
	SetItemExpansion(InElement, bShouldBeExpanded);

	for (int32 ChildIndex = 0; ChildIndex < InElement->Children.Num(); ++ChildIndex)
	{
		SetExpansionRecursive(InElement->Children[ChildIndex], bShouldBeExpanded);
	}
}

TPair<const FSlateBrush*, FSlateColor> FModularRigHierarchyTreeElement::GetBrushAndColor(const UModularRig* InModularRig)
{
	const FSlateBrush* Brush = nullptr;
	FLinearColor Color = FSlateColor(EStyleColor::Foreground).GetColor(FWidgetStyle());
	float Opacity = 1.f;

	if (const FRigModuleInstance* ConnectorModule = InModularRig->FindModule(ModuleName))
	{
		const FModularRigModel& Model = InModularRig->GetModularRigModel();
		const FRigHierarchyModulePath ConnectorPath(ModuleName.ToString(), ConnectorName);
		bool bIsConnected = Model.Connections.HasConnection(FRigElementKey(ConnectorPath.GetPathFName(), ERigElementType::Connector));
		bool bConnectionWarning = !bIsConnected;
		
		if (const UControlRig* ModuleRig = ConnectorModule->GetRig())
		{
			const FRigModuleConnector* Connector = ModuleRig->GetRigModuleSettings().ExposedConnectors.FindByPredicate([this](FRigModuleConnector& Connector)
			{
				return Connector.Name == ConnectorName;
			});
			if (Connector)
			{
				if (Connector->IsPrimary())
				{
					if (bIsConnected)
					{
						const FSoftObjectPath IconPath = ModuleRig->GetRigModuleSettings().Icon;
						const TSharedPtr<FSlateBrush>* ExistingBrush = IconPathToBrush.Find(IconPath);
						if(ExistingBrush && ExistingBrush->IsValid())
						{
							Brush = ExistingBrush->Get();
						}
						else
						{
							if(UTexture2D* Icon = Cast<UTexture2D>(IconPath.TryLoad()))
							{
								const TSharedPtr<FSlateBrush> NewBrush = MakeShareable(new FSlateBrush(UWidgetBlueprintLibrary::MakeBrushFromTexture(Icon, 16.0f, 16.0f)));
								IconPathToBrush.FindOrAdd(IconPath) = NewBrush;
								Icons.Add(TStrongObjectPtr<UTexture2D>(Icon));
								Brush = NewBrush.Get();
							}
						}
					}
					else
					{
						Brush = FControlRigEditorStyle::Get().GetBrush("ControlRig.ConnectorWarning");
					}
				}
				else if (Connector->Settings.bOptional)
				{
					bConnectionWarning = false;
					if (!bIsConnected)
					{
						Opacity = 0.7;
						Color = FSlateColor(EStyleColor::Hover2).GetColor(FWidgetStyle());
					}
					Brush = FControlRigEditorStyle::Get().GetBrush("ControlRig.ConnectorOptional");
				}
				else
				{
					Brush = FControlRigEditorStyle::Get().GetBrush("ControlRig.ConnectorSecondary");
				}
			}
		}

		if (bConnectionWarning)
		{
			Color = FSlateColor(EStyleColor::Warning).GetColor(FWidgetStyle());
		}
	}
	if (!Brush)
	{
		Brush = FControlRigEditorStyle::Get().GetBrush("ControlRig.Tree.RigidBody");
	}

	// Apply opacity
	Color = Color.CopyWithNewOpacity(Opacity);
	
	return TPair<const FSlateBrush*, FSlateColor>(Brush, Color);
}

#undef LOCTEXT_NAMESPACE
