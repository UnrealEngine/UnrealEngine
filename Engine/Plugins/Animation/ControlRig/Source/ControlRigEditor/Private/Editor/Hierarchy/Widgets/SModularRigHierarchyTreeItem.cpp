// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularRigHierarchyTreeItem.h"

#include "Editor/Hierarchy/Widgets/SModularRigHierarchyTreeView.h"
#include "Editor/SRigConnectorTargetWidget.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Rigs/RigHierarchyController.h"
#include "RigVMEditorAsset.h"
#include "ScopedTransaction.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"

#define LOCTEXT_NAMESPACE "SModularRigHierarchyTreeItem"

void SModularRigHierarchyTreeItem::Construct(
	const FArguments& InArgs,
	const TSharedRef<STableViewBase>& OwnerTable, 
	const TSharedRef<FModularRigHierarchyTreeElement>& InRigTreeElement, 
	const TSharedPtr<SModularRigHierarchyTreeView>& InTreeView, 
	bool bPinned)
{
	WeakRigTreeElement = InRigTreeElement;
	Delegates = InTreeView->GetRigTreeDelegates();

	if (InRigTreeElement->Key.IsEmpty())
	{
		SMultiColumnTableRow<TSharedPtr<FModularRigHierarchyTreeElement>>::Construct(
			SMultiColumnTableRow<TSharedPtr<FModularRigHierarchyTreeElement>>::FArguments()
			.ShowSelection(false)
			.OnCanAcceptDrop(Delegates.OnCanAcceptDrop)
			.OnAcceptDrop(Delegates.OnAcceptDrop)
			, OwnerTable);
		return;
	}

	const FString& ModuleName = InRigTreeElement->ModuleName.ToString();
	const FRigHierarchyModulePath ConnectorModulePath(ModuleName, InRigTreeElement->ConnectorName);
	ConnectorKey = FRigElementKey(ConnectorModulePath.GetPathFName(), ERigElementType::Connector);

	SMultiColumnTableRow<TSharedPtr<FModularRigHierarchyTreeElement>>::Construct(
		SMultiColumnTableRow<TSharedPtr<FModularRigHierarchyTreeElement>>::FArguments()
		.OnDragDetected(Delegates.OnDragDetected)
		.OnCanAcceptDrop(Delegates.OnCanAcceptDrop)
		.OnAcceptDrop(Delegates.OnAcceptDrop)
		.ShowWires(true), OwnerTable);
}

bool SModularRigHierarchyTreeItem::OnConnectorTargetChanged(TArray<FRigElementKey> InTargets, const FRigElementKey InConnectorKey)
{
	FScopedTransaction Transaction(LOCTEXT("ModuleHierarchyResolveConnector", "Resolve Connector"));
	Delegates.HandleResolveConnector(InConnectorKey, InTargets);
	return false;
}

void SModularRigHierarchyTreeItem::OnNameCommitted(const FText& InText, ETextCommit::Type InCommitType) const
{
	// for now only allow enter
	// because it is important to keep the unique names per pose
	if (WeakRigTreeElement.IsValid() &&
		InCommitType == ETextCommit::OnEnter)
	{
		FString NewName = InText.ToString();
		const FName OldModuleName = WeakRigTreeElement.Pin()->ModuleName;

		Delegates.HandleRenameElement(OldModuleName, *NewName);
	}
}

bool SModularRigHierarchyTreeItem::OnVerifyNameChanged(const FText& InText, FText& OutErrorMessage)
{
	if (WeakRigTreeElement.IsValid())
	{
		const FName NewName = *InText.ToString();
		const FName OldModuleName = WeakRigTreeElement.Pin()->ModuleName;
		return Delegates.HandleVerifyElementNameChanged(OldModuleName, NewName, OutErrorMessage);
	}
	{
		return false;
	}
}

FReply SModularRigHierarchyTreeItem::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const bool bShouldOpenContextMenu = MouseEvent.GetEffectingButton() == EKeys::RightMouseButton;
	const bool bOnContextMenuOpeningIsBound = Delegates.OnContextMenuOpening.IsBound();

	if (bShouldOpenContextMenu && 
		bOnContextMenuOpeningIsBound)
	{
		const TSharedPtr<SWidget> MenuContent = Delegates.OnContextMenuOpening.Execute();

		if (MenuContent.IsValid())
		{
			const FVector2f& SummonLocation = MouseEvent.GetScreenSpacePosition();
			const FWidgetPath& WidgetPath = MouseEvent.GetEventPath() ? *MouseEvent.GetEventPath() : FWidgetPath();
			
			FSlateApplication::Get().PushMenu(
				AsShared(), 
				WidgetPath, 
				MenuContent.ToSharedRef(), 
				SummonLocation, 
				FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
			);

			return FReply::Handled();
		}
	}

	return SMultiColumnTableRow<TSharedPtr<FModularRigHierarchyTreeElement>>::OnMouseButtonUp(MyGeometry, MouseEvent);
}

TSharedRef<SWidget> SModularRigHierarchyTreeItem::GenerateWidgetForColumn(const FName& ColumnName)
{
	if (ColumnName == SModularRigHierarchyTreeView::Column_ModuleName)
	{
		return CreateModuleNameWidget();
	}
	if (ColumnName == SModularRigHierarchyTreeView::Column_Warnings)
	{
		return CreateWarningsWidget();
	}
	if (ColumnName == SModularRigHierarchyTreeView::Column_Connector)
	{
		return CreateConnectorWidget();
	}
	if (ColumnName == SModularRigHierarchyTreeView::Column_ModuleClass)
	{
		return CreateModuleClassWidget();
	}
	else
	{
		ensureMsgf(0, TEXT("Unhandled collumn name, creating null widget for Column %s"), *ColumnName.ToString());
		return SNullWidget::NullWidget;
	}
}

TSharedRef<SWidget> SModularRigHierarchyTreeItem::CreateModuleNameWidget()
{
	constexpr float TopPadding = 2.f;
		
	TSharedPtr<SInlineEditableTextBlock> InlineWidget;
		
	const TSharedRef<SWidget> Widget = 
		SNew(SHorizontalBox)
		.ToolTipText(GetModuleNameTooltip())

		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(6, TopPadding, 0, 0)
		.VAlign(VAlign_Fill)
		[
			SNew(SExpanderArrow, SharedThis(this))
			.IndentAmount(12)
			.ShouldDrawWires(true)
		]

		+SHorizontalBox::Slot()
		.MaxWidth(25)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.f, TopPadding, 3.f, 0.f))
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.MaxHeight(25)
			[
				SNew(SImage)
				.Image_Lambda([this]() -> const FSlateBrush*
				{
					if (WeakRigTreeElement.IsValid())
					{
						return WeakRigTreeElement.Pin()->IconBrush;
					}

					return nullptr;
				})
				.ColorAndOpacity_Lambda([this]()
				{
					if (WeakRigTreeElement.IsValid())
					{
						return WeakRigTreeElement.Pin()->IconColor;
					}

					return FSlateColor::UseForeground();
				})
				.DesiredSizeOverride(FVector2D(16.0, 16.0))
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0, TopPadding, 0, 0)
		[
			SAssignNew(InlineWidget, SInlineEditableTextBlock)
			.Text(this, &SModularRigHierarchyTreeItem::GetModuleName, true)
			.MaximumLength(NAME_SIZE-1)
			.OnVerifyTextChanged(this, &SModularRigHierarchyTreeItem::OnVerifyNameChanged)
			.OnTextCommitted(this, &SModularRigHierarchyTreeItem::OnNameCommitted)
			.MultiLine(false)
			.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
			.ColorAndOpacity_Lambda([this]()
			{
				if(WeakRigTreeElement.IsValid())
				{
					return WeakRigTreeElement.Pin()->TextColor;
				}
				return FSlateColor::UseForeground();
			})
		];

	if(WeakRigTreeElement.IsValid())
	{
		WeakRigTreeElement.Pin()->OnRenameRequested.BindSP(InlineWidget.Get(), &SInlineEditableTextBlock::EnterEditingMode);
	}

	return Widget;
}

TSharedRef<SWidget> SModularRigHierarchyTreeItem::CreateWarningsWidget()
{
	TSharedRef<SWidget> Widget = SNew(SImage)
	.ToolTipText(GetModuleNameTooltip())
	.Visibility_Lambda([this]()
		{
			if (!WeakRigTreeElement.IsValid() ||
				!WeakRigTreeElement.Pin()->bIsPrimary)
			{
				return EVisibility::Hidden;
			}

			if (const TScriptInterface<const IRigVMEditorAssetInterface> ModuleAsset = GetModuleRigVMAsset())
			{
				const bool bMarkSubjectAsInvalid = ModuleAsset->GetAssetVariant().Tags.ContainsByPredicate(
					[](const FRigVMTag& AssetTag)
					{
						return AssetTag.bMarksSubjectAsInvalid;
					});

				if (bMarkSubjectAsInvalid)
				{
					return EVisibility::Visible;
				}
			}

			if (const UModularRig* ModularRig = Delegates.GetModularRig())
			{
				if (!ModularRig->FindModule(WeakRigTreeElement.Pin()->ModuleName))
				{
					if (const FRigModuleReference* Reference = ModularRig->GetModularRigModel().FindModule(WeakRigTreeElement.Pin()->ModuleName))
					{
						return EVisibility::Visible;
					}
				}
			}

			return EVisibility::Hidden;
		})
	.ToolTipText_Lambda([this]()
	{
		TArray<FString> ToolTip;

		if (const TScriptInterface<const IRigVMEditorAssetInterface> ModuleAsset = GetModuleRigVMAsset())
		{
			for (const FRigVMTag& AssetTag : ModuleAsset->GetAssetVariant().Tags)
			{
				if (AssetTag.bMarksSubjectAsInvalid)
				{
					ToolTip.Add(FString::Printf(TEXT("%s: %s"), *AssetTag.Label, *AssetTag.ToolTip.ToString()));
					ToolTip.Add(TEXT("Right click on the module to swap it to a newer variant."));
				}
			}
		}

		if (const UModularRig* ModularRig = Delegates.GetModularRig())
		{
			if (!ModularRig->FindModule(WeakRigTreeElement.Pin()->ModuleName))
			{
				if (const FRigModuleReference* Reference = ModularRig->GetModularRigModel().FindModule(WeakRigTreeElement.Pin()->ModuleName))
				{
					ToolTip.Add(FString::Printf(TEXT("Could not find RigModule class %s."), *Reference->Class.ToString())); 
				}
			}
		}

		return FText::FromString(FString::Join(ToolTip, TEXT("\n")));
	})
	.Image_Lambda([this]() -> const FSlateBrush*
	{
		if (WeakRigTreeElement.IsValid())
		{
			if (const UModularRig* ModularRig = Delegates.GetModularRig())
			{
				if (const FRigModuleInstance* Module = ModularRig->FindModule(WeakRigTreeElement.Pin()->ModuleName))
				{
					const FSlateBrush* WarningBrush = FAppStyle::Get().GetBrush("Icons.WarningWithColor");
					return WarningBrush;
				}

				if (const FRigModuleReference* Reference = ModularRig->GetModularRigModel().FindModule(WeakRigTreeElement.Pin()->ModuleName))
				{
					const FSlateBrush* ErrorBrush = FAppStyle::Get().GetBrush("Icons.ErrorWithColor");
					return ErrorBrush;
				}
			}
		}

		return nullptr;
	})
	.DesiredSizeOverride(FVector2D(16, 16));

	return Widget;
}

TSharedRef<SWidget> SModularRigHierarchyTreeItem::CreateConnectorWidget()
{
	const bool bIsArrayConnector = [this]()
		{
			const UModularRig* ModularRig = Delegates.GetModularRig();
			const URigHierarchy* Hierarchy = ModularRig ? ModularRig->GetHierarchy() : nullptr;
			const FRigBaseElement* Element = Hierarchy ? Hierarchy->Find(ConnectorKey) : nullptr;

			if (const FRigConnectorElement* ConnectorElement = Cast<FRigConnectorElement>(Element))
			{
				return ConnectorElement->IsArrayConnector();
			}

			return false;
		}();
		
	FRigHierarchyTreeDelegates RigTreeDelegates;
	RigTreeDelegates.OnGetHierarchy = FOnGetRigTreeHierarchy::CreateLambda(
		[WeakThis = AsWeak(), this]() -> const URigHierarchy*
		{
			if (WeakThis.IsValid())
			{
				const UModularRig* ModularRig = Delegates.GetModularRig();
				if (ModularRig)
				{
					return ModularRig->GetHierarchy();
				}
			}

			return nullptr;
		});

	const TSharedRef<SWidget> Widget = 
		SNew(SHorizontalBox)
		.ToolTipText(GetModuleNameTooltip())

		// Connector 
		+ SHorizontalBox::Slot()
		.FillContentWidth(0.f, 1.f)
		.Padding(2.f, 0.f, 0.f, 0.f)
		[
			SNew(SRigConnectorTargetWidget)
			.Clipping(EWidgetClipping::ClipToBoundsAlways)
			.ToolTipText(GetModuleNameTooltip())
			.Outer(const_cast<UModularRig*>(Delegates.GetModularRig()))
			.ConnectorKey(ConnectorKey)
			.IsArray(bIsArrayConnector)
			.Targets(GetTargetKeys())
			.OnSetTargetArray(FRigConnectorTargetWidget_SetTargetArray::CreateSP(this, &SModularRigHierarchyTreeItem::OnConnectorTargetChanged, ConnectorKey))
			.RigTreeDelegates(RigTreeDelegates)
		]

		// Reset button
		+SHorizontalBox::Slot()
		.Padding(4.f, 0.f)
		.FillContentWidth(1.f, 0.f)
		.HAlign(HAlign_Right)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SAssignNew(ResetConnectorButton, SButton)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ButtonStyle( FAppStyle::Get(), "NoBorder" )
				.ButtonColorAndOpacity_Lambda([this]()
				{
					return ResetConnectorButton.IsValid() && ResetConnectorButton->IsHovered()
						? FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.8))
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.4));
				})
				.OnClicked_Lambda([this]()
				{
					Delegates.HandleDisconnectConnector(ConnectorKey);
					return FReply::Handled();
				})
				.ContentPadding(1.f)
				.ToolTipText(NSLOCTEXT("ControlRigModuleDetails", "Reset_Connector", "Reset Connector"))
				[
					SNew(SImage)
					.ColorAndOpacity_Lambda( [this]()
					{
						return ResetConnectorButton.IsValid() && ResetConnectorButton->IsHovered()
						? FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.8))
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.4));
					})
					.Image(FSlateIcon(FAppStyle::Get().GetStyleSetName(), "PropertyWindow.DiffersFromDefault").GetIcon())
				]
			]

			// Use button
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SAssignNew(UseSelectedButton, SButton)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ButtonStyle( FAppStyle::Get(), "NoBorder" )
				.ButtonColorAndOpacity_Lambda([this]()
				{
					return UseSelectedButton.IsValid() && UseSelectedButton->IsHovered()
						? FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.8))
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.4));
				})
				.OnClicked_Lambda([this]()
				{
					if (const UModularRig* ModularRig = Delegates.GetModularRig())
					{
						const TArray<FRigElementKey>& Selected = ModularRig->GetHierarchy()->GetSelectedKeys();
						if (Selected.Num() > 0)
						{
							Delegates.HandleResolveConnector(ConnectorKey, Selected);
						}
					}
					return FReply::Handled();
				})
				.ContentPadding(1.f)
				.ToolTipText(NSLOCTEXT("ControlRigModuleDetails", "Use_Selected", "Use Selected"))
				[
					SNew(SImage)
					.ColorAndOpacity_Lambda( [this]()
					{
						return UseSelectedButton.IsValid() && UseSelectedButton->IsHovered()
						? FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.8))
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.4));
					})
					.Image(FAppStyle::GetBrush("Icons.CircleArrowLeft"))
				]
			]
		
			// Select in hierarchy button
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SAssignNew(SelectElementButton, SButton)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ButtonStyle( FAppStyle::Get(), "NoBorder" )
				.ButtonColorAndOpacity_Lambda([this]()
				{
					return SelectElementButton.IsValid() && SelectElementButton->IsHovered()
						? FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.8))
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.4));
				})
				.OnClicked_Lambda([this]()
				{
					if (const UModularRig* ModularRig = Delegates.GetModularRig())
					{
						const FRigElementKeyRedirector& Redirector = ModularRig->GetElementKeyRedirector();
						if (const FRigElementKeyRedirector::FKeyArray* TargetKeys = Redirector.FindExternalKey(ConnectorKey))
						{
							bool bClearSelection = true;
							for(const FRigElementKey& TargetKey : *TargetKeys)
							{
								ModularRig->GetHierarchy()->GetController()->SelectElement(TargetKey, true, bClearSelection);
								bClearSelection = false;
							}
						}
					}
					return FReply::Handled();
				})
				.ContentPadding(1.f)
				.ToolTipText(NSLOCTEXT("ControlRigModuleDetails", "Select_Element", "Select Element"))
				[
					SNew(SImage)
					.ColorAndOpacity_Lambda( [this]()
					{
						return SelectElementButton.IsValid() && SelectElementButton->IsHovered()
						? FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.8))
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.4));
					})
					.Image(FAppStyle::GetBrush("Icons.Search"))
				]
			]
		];

	return Widget;
}

TSharedRef<SWidget> SModularRigHierarchyTreeItem::CreateModuleClassWidget()
{
	return
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f, 0.f, 0.f)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Text(this, &SModularRigHierarchyTreeItem::GetModuleAssetName)
			.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		];
}

FText SModularRigHierarchyTreeItem::GetModuleNameTooltip() const
{
	const FText Tooltip = [this]()
		{	
			constexpr bool bShortName = false;
			const FText FullName = GetModuleName(bShortName);

			const UModularRig* ModularRig = Delegates.GetModularRig();
			URigHierarchy* Hierarchy = ModularRig ? ModularRig->GetHierarchy() : nullptr;
			const FRigConnectorElement* ConnectorElement = Hierarchy ? Cast<FRigConnectorElement>(Hierarchy->Find(ConnectorKey)) : nullptr;
			if (ConnectorElement &&
				!ConnectorElement->Settings.Description.IsEmpty())
			{
				const FText& ConnectorDescription = FText::FromString(ConnectorElement->Settings.Description);
				return FText::Format(FText::FromString("{0} - {1}"), FullName, ConnectorDescription);
			}
			else
			{
				return FullName;
			}
		}();

	constexpr bool bShortName = true;
	const FText ShortName = GetModuleName(bShortName);
	if (Tooltip.EqualTo(ShortName))
	{
		return FText();
	}
	else
	{
		return Tooltip;
	}
}

TArray<FRigElementKey> SModularRigHierarchyTreeItem::GetTargetKeys() const
{
	TArray<FRigElementKey> Result;
	if (const UModularRig* ModularRig = Delegates.GetModularRig())
	{
		Result = ModularRig->GetModularRigModel().Connections.FindTargetsFromConnector(ConnectorKey);
	}
	return Result;
}

FText SModularRigHierarchyTreeItem::GetModuleName(bool bUseShortName) const
{
	if (WeakRigTreeElement.IsValid())
	{
		if (bUseShortName)
		{
			return (FText::FromName(WeakRigTreeElement.Pin()->ShortName));
		}
		return (FText::FromName(WeakRigTreeElement.Pin()->ModuleName));
	}

	return FText::GetEmpty();
}

FText SModularRigHierarchyTreeItem::GetModuleAssetName() const
{
	const TScriptInterface<const IRigVMAssetInterface> AssetInterface = GetModuleRigVMAsset();
	const UObject* AssetObject = AssetInterface ? AssetInterface.GetObject() : nullptr;
	if (AssetObject)
	{
		return FText::FromString(AssetObject->GetName());
	}

	return FText::GetEmpty();
}

const TScriptInterface<const IRigVMEditorAssetInterface> SModularRigHierarchyTreeItem::GetModuleRigVMAsset() const
{
	const UModularRig* ModularRig = Delegates.GetModularRig();

	const FRigModuleInstance* Module = ModularRig && WeakRigTreeElement.IsValid() ? 
		ModularRig->FindModule(WeakRigTreeElement.Pin()->ModuleName) : 
		nullptr;

	const UControlRig* ModuleRig = Module ? Module->GetRig() : nullptr;
	
	if (ModuleRig &&
		ModuleRig->GetClass()->ClassGeneratedBy &&
		ModuleRig->GetClass()->ClassGeneratedBy->Implements<URigVMEditorAssetInterface>())
	{
		return TScriptInterface<const IRigVMEditorAssetInterface>(ModuleRig->GetClass()->ClassGeneratedBy);
	}

	if (ModuleRig)
	{
		if (TScriptInterface<IRigVMRuntimeAssetInterface> GeneratedByAsset = ModuleRig->GetGeneratedByAsset())
		{
			return TScriptInterface<const IRigVMEditorAssetInterface>(GeneratedByAsset->GetEditorOnlyData());
		}
	}

	return nullptr;
}

#undef LOCTEXT_NAMESPACE
