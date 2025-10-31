// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularRigHierarchyTreeItem.h"

#include "ControlRigBlueprintLegacy.h"
#include "Editor/Hierarchy/Views/SModularRigTreeView.h"
#include "Editor/SRigConnectorTargetWidget.h"
#include "Rigs/RigHierarchyController.h"
#include "ScopedTransaction.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"

#define LOCTEXT_NAMESPACE "SModularRigHierarchyTreeItem"

void SModularRigHierarchyTreeItem::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, TSharedRef<FModularRigHierarchyTreeElement> InRigTreeElement, TSharedPtr<SModularRigTreeView> InTreeView, bool bPinned)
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
	if (InCommitType == ETextCommit::OnEnter)
	{
		FString NewName = InText.ToString();
		const FName OldModuleName = WeakRigTreeElement.Pin()->ModuleName;

		Delegates.HandleRenameElement(OldModuleName, *NewName);
	}
}

bool SModularRigHierarchyTreeItem::OnVerifyNameChanged(const FText& InText, FText& OutErrorMessage)
{
	const FName NewName = *InText.ToString();
	const FName OldModuleName = WeakRigTreeElement.Pin()->ModuleName;
	return Delegates.HandleVerifyElementNameChanged(OldModuleName, NewName, OutErrorMessage);
}

TSharedRef<SWidget> SModularRigHierarchyTreeItem::GenerateWidgetForColumn(const FName& ColumnName)
{
	if(ColumnName == SModularRigTreeView::Column_Module)
	{
		static constexpr float TopPadding = 2.f;
		
		TSharedPtr< SInlineEditableTextBlock > InlineWidget;
		
		const TSharedRef<SWidget> Widget = 
			SNew(SHorizontalBox)
			.ToolTipText(GetItemTooltip())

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
					if(WeakRigTreeElement.IsValid())
					{
						return WeakRigTreeElement.Pin()->IconBrush;
					}
					return nullptr;
				})
				.ColorAndOpacity_Lambda([this]()
				{
					if(WeakRigTreeElement.IsValid())
					{
						return WeakRigTreeElement.Pin()->IconColor;
					}
					return FSlateColor::UseForeground();
				})
				.DesiredSizeOverride(FVector2D(16, 16))
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0, TopPadding, 0, 0)
		[
			SAssignNew(InlineWidget, SInlineEditableTextBlock)
			.Text(this, &SModularRigHierarchyTreeItem::GetName, true)
			.MaximumLength(NAME_SIZE-1)
			.OnVerifyTextChanged(this, &SModularRigHierarchyTreeItem::OnVerifyNameChanged)
			.OnTextCommitted(this, &SModularRigHierarchyTreeItem::OnNameCommitted)
			.MultiLine(false)
			//.Font(IDetailLayoutBuilder::GetDetailFont())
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
	if (ColumnName == SModularRigTreeView::Column_Tags)
	{
		TSharedRef<SWidget> Widget = SNew(SImage)
		.ToolTipText(GetItemTooltip())
		.Visibility_Lambda([this]() -> EVisibility
		{
			if (WeakRigTreeElement.IsValid())
			{
				if (!WeakRigTreeElement.Pin()->bIsPrimary)
				{
					return EVisibility::Hidden;
				}
			
				if (const UModularRig* ModularRig = Delegates.GetModularRig())
				{
					if (const FRigModuleInstance* Module = ModularRig->FindModule(WeakRigTreeElement.Pin()->ModuleName))
					{
						if (const UControlRig* ModuleRig = Module->GetRig())
						{
							if (const UControlRigBlueprint* ModuleBlueprint = Cast<UControlRigBlueprint>(ModuleRig->GetClass()->ClassGeneratedBy))
							{
								for (const FRigVMTag& Tag : ModuleBlueprint->GetAssetVariant().Tags)
								{
									if (Tag.bMarksSubjectAsInvalid)
									{
										return EVisibility::Visible;
									}
								}
							}
						}
					}
				}
			}
			return EVisibility::Hidden;
		})
		.ToolTipText_Lambda([this]() -> FText
		{
			TArray<FString> ToolTip;
			if (WeakRigTreeElement.IsValid())
			{
				if (const UModularRig* ModularRig = Delegates.GetModularRig())
				{
					if (const FRigModuleInstance* Module = ModularRig->FindModule(WeakRigTreeElement.Pin()->ModuleName))
					{
						if (const UControlRigBlueprint* ModuleBlueprint = Cast<UControlRigBlueprint>(Module->GetRig()->GetClass()->ClassGeneratedBy))
						{
							for (const FRigVMTag& Tag : ModuleBlueprint->GetAssetVariant().Tags)
							{
								if (Tag.bMarksSubjectAsInvalid)
								{
									ToolTip.Add(FString::Printf(TEXT("%s: %s"), *Tag.Label, *Tag.ToolTip.ToString()));
									ToolTip.Add(TEXT("Right click on the module to swap it to a newer variant.")); 
								}
							}
						}
					}
				}
			}

			return FText::FromString(FString::Join(ToolTip, TEXT("\n")));
		})
		.Image_Lambda([this]() -> const FSlateBrush*
		{
			const FSlateBrush* WarningBrush = FAppStyle::Get().GetBrush("Icons.WarningWithColor");
			return WarningBrush;
		})
		.DesiredSizeOverride(FVector2D(16, 16));

		return Widget;
	}
	if(ColumnName == SModularRigTreeView::Column_Connector)
	{
		bool bIsArrayConnector = false;
		if (const UModularRig* ModularRig = Delegates.GetModularRig())
		{
			if (URigHierarchy* Hierarchy = ModularRig->GetHierarchy())
			{
				if (const FRigConnectorElement* ConnectorElement = Cast<FRigConnectorElement>(Hierarchy->Find(ConnectorKey)))
				{
					bIsArrayConnector = ConnectorElement->IsArrayConnector();
				}
			}
		}

		TSharedPtr<SVerticalBox> ComboButtonBox;
		
		FRigHierarchyTreeDelegates RigTreeDelegates;
		RigTreeDelegates.OnGetHierarchy = FOnGetRigTreeHierarchy::CreateLambda([this]()
		{
			return Delegates.GetModularRig()->GetHierarchy();
		});

		return 
			SNew(SRigConnectorTargetWidget)
			.ToolTipText(GetItemTooltip())
			.Outer(const_cast<UModularRig*>(Delegates.GetModularRig()))
			.ConnectorKey(ConnectorKey)
			.IsArray(bIsArrayConnector)
			.Targets(GetTargetKeys())
			.OnSetTargetArray(FRigConnectorTargetWidget_SetTargetArray::CreateSP(this, &SModularRigHierarchyTreeItem::OnConnectorTargetChanged, ConnectorKey))
			.RigTreeDelegates(RigTreeDelegates);
	}
	if(ColumnName == SModularRigTreeView::Column_Buttons)
	{
		return 			
			SNew(SHorizontalBox)
			.ToolTipText(GetItemTooltip())

			// Reset button
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SAssignNew(ResetConnectorButton, SButton)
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
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SAssignNew(UseSelectedButton, SButton)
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
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SAssignNew(SelectElementButton, SButton)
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
			];
	}
	return SNullWidget::NullWidget;
}

FText SModularRigHierarchyTreeItem::GetName(bool bUseShortName) const
{
	if(bUseShortName)
	{
		return (FText::FromName(WeakRigTreeElement.Pin()->ShortName));
	}
	return (FText::FromName(WeakRigTreeElement.Pin()->ModuleName));
}

FText SModularRigHierarchyTreeItem::GetItemTooltip() const
{
	const FText Tooltip = [this]()
		{	
			constexpr bool bShortName = false;
			const FText FullName = GetName(bShortName);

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
	const FText ShortName = GetName(bShortName);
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

#undef LOCTEXT_NAMESPACE
