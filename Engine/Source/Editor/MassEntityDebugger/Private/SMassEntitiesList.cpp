// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMassEntitiesList.h"
#include "MassDebuggerModel.h"
#include "MassEntityTypes.h"
#include "SMassBitSet.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Views/SListView.h"
#include "MassArchetypeData.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "UObject/StructOnScope.h"
#include "IStructureDetailsView.h"
#include "ISinglePropertyView.h"
#include "IPropertyRowGenerator.h"
#include "IDetailTreeNode.h"
#include "DetailTreeNode.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "SMassDebugger"

//----------------------------------------------------------------------//
// SMassEntitiesList
//----------------------------------------------------------------------//
void SMassEntitiesList::Construct(const FArguments& InArgs, TSharedRef<FMassDebuggerModel> InDebuggerModel)
{
#if WITH_MASSENTITY_DEBUG
	EntityGrid = SNew(SGridPanel);
	FragmentSelectBox = SNew(SBox);

	DebuggerModel = InDebuggerModel;

	EntityScroll = SNew(SScrollBar)
		.AlwaysShowScrollbar(true)
		.Orientation(EOrientation::Orient_Vertical);
	EntityScroll->SetOnUserScrolled(FOnUserScrolled::CreateSP(this, &SMassEntitiesList::OnUserScrolled));
	
	ChildSlot
	[
		SNew(SBorder)
		.Padding(5.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			[
				FragmentSelectBox.ToSharedRef()
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SScrollBox)
					.Orientation(Orient_Horizontal)
					+SScrollBox::Slot()
					[
						EntityGrid.ToSharedRef()
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(10.0f)
				[
					EntityScroll.ToSharedRef()
				]
			]
		]
	];

	SetEntities(InArgs._Entities);
#else
	ChildSlot
	[
		SNew(STextBlock)
			.Text(LOCTEXT("MassEntityDebuggingNotEnabled", "Mass Entity Debugging Not Enabled for this configuration"))
	];
#endif
}

void SMassEntitiesList::OnUserScrolled(float InScrollOffsetFraction)
{
	float Top = float(GridRows.Num()) * (InScrollOffsetFraction);
	int NewTop = (int)Top;
	SetTopIndex(NewTop);
}

void SMassEntitiesList::BuildGrid()
{
#if WITH_MASSENTITY_DEBUG
	EntityGrid->ClearChildren();

	PopulateGridColumns();
	PrepareRowData();
	PopulateEntityData();
#endif
}

void SMassEntitiesList::AddPropertyRecursive(TSharedPtr<SHorizontalBox> HBox, TSharedPtr<SVerticalBox> VBox, TSharedPtr<IPropertyHandle> Prop, bool bShowName)
{
#if WITH_MASSENTITY_DEBUG
		uint32 NumChildren = 0;
		Prop->GetNumChildren(NumChildren);
		if (NumChildren > 0)
		{
			VBox = SNew(SVerticalBox);
			HBox->AddSlot()
			.AutoWidth()
			.HAlign(EHorizontalAlignment::HAlign_Center)
			.VAlign(EVerticalAlignment::VAlign_Top)
			[
				VBox.ToSharedRef()
			];
			if (bShowName)
			{
				VBox->AddSlot()
				.AutoHeight()
				.HAlign(EHorizontalAlignment::HAlign_Center)
				.VAlign(EVerticalAlignment::VAlign_Top)
				[
					Prop->CreatePropertyNameWidget()
				];
			}

			for (uint32 i = 0; i < NumChildren; i++)
			{
				AddPropertyRecursive(HBox, VBox, Prop->GetChildHandle(i), true);
			}
		}
		else
		{
			if (bShowName)
			{
				VBox->AddSlot()
				.AutoHeight()
				.HAlign(EHorizontalAlignment::HAlign_Left)
				.VAlign(EVerticalAlignment::VAlign_Top)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(EHorizontalAlignment::HAlign_Left)
					.VAlign(EVerticalAlignment::VAlign_Top)
					[
						Prop->CreatePropertyNameWidget()
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(EHorizontalAlignment::HAlign_Left)
					.VAlign(EVerticalAlignment::VAlign_Top)
					[
						Prop->CreatePropertyValueWidget()
					]
				];
			}
			else
			{
				VBox->AddSlot()
				.HAlign(EHorizontalAlignment::HAlign_Left)
				.VAlign(EVerticalAlignment::VAlign_Top)
				[
					Prop->CreatePropertyValueWidget()
				];
			}
		}
#endif
}

void SMassEntitiesList::PopulateEntityData()
{
#if WITH_MASSENTITY_DEBUG
	for (int i = 0; i < NumGridRowsDrawn; i++)
	{
		FillGridRow(i);
	}
#endif
}

void SMassEntitiesList::SetEntities(const TArray<FMassEntityHandle>& InEntities)
{
#if WITH_MASSENTITY_DEBUG
	EntityScroll->SetState(0.0f, (float)NumGridRowsDrawn / FMath::Max(1.f, (float)InEntities.Num()));
	TopIndex = 0;
	AvailableFragmentNames.Reset();
	// ensure that the selected fragments are preserved even if they're not present on the new set of entites:
	AvailableFragmentNames.Append(SelectedFragmentNames);
	
	GridRows.Reset();
	GridRows.SetNum(InEntities.Num(), EAllowShrinking::No);

	if (DebuggerModel.IsValid() && DebuggerModel->Environment.IsValid() && DebuggerModel->Environment->EntityManager.IsValid())
	{
		const FMassEntityManager& EntityManager = *(DebuggerModel->Environment->EntityManager.Pin());
		TSet<FMassArchetypeHandle> SearchedArchetypes;

		for (int i = 0; i < InEntities.Num(); i++)
		{
			const FMassEntityHandle& Entity = InEntities[i];
			GridRows[i].Entity = Entity;

			FMassArchetypeHandle ArchetypeHandle = EntityManager.GetArchetypeForEntity(Entity);
			
			if (ArchetypeHandle.IsValid() && !SearchedArchetypes.Contains(ArchetypeHandle))
			{
				SearchedArchetypes.Add(ArchetypeHandle);
				EntityManager.ForEachArchetypeFragmentType(ArchetypeHandle, [this](const UScriptStruct* FragmentType)
				{
					AvailableFragmentNames.AddUnique(FragmentType->GetFName());
				});
			}

		}
	}

	AvailableFragmentNames.Sort([](const FName& A, const FName& B) { return A.Compare(B) < 0; });

	CreateFragmentSelectDropdown();
	PrepareRowData();
	BuildGrid();
#endif
}

void SMassEntitiesList::PrepareRowData()
{
#if WITH_MASSENTITY_DEBUG
	if (!DebuggerModel.IsValid() || !DebuggerModel->Environment.IsValid() || !DebuggerModel->Environment->GetEntityManager().IsValid())
	{
		return;
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const FMassEntityManager& EntityManager = *(DebuggerModel->Environment->GetEntityManager());

	FPropertyRowGeneratorArgs GeneratorArgs;
	GeneratorArgs.bShouldShowHiddenProperties = true;

	int FragmentDisplayCount = SelectedFragmentTypes.Num();

	int MaxRow = FMath::Min(TopIndex + NumGridRowsDrawn, GridRows.Num());
	for (int RowIndex = TopIndex; RowIndex < MaxRow; RowIndex++)
	{
		FGridRow& Row = GridRows[RowIndex];
		if (Row.bDirty)
		{
			Row.bDirty = false;
			Row.FragmentInfo.SetNum(FragmentDisplayCount);

			for (int i = 0; i < FragmentDisplayCount; i++)
			{
				if (Row.FragmentInfo[i].StructType != SelectedFragmentTypes[i])
				{
					Row.FragmentInfo[i].StructType = SelectedFragmentTypes[i];
					Row.FragmentInfo[i].StructData = FMassDebugger::GetFragmentData(EntityManager, SelectedFragmentTypes[i], Row.Entity);

					if (Row.FragmentInfo[i].StructData.IsValid())
					{
						Row.FragmentInfo[i].PropertyRowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(GeneratorArgs);
						Row.FragmentInfo[i].PropertyRowGenerator->SetStructure(Row.FragmentInfo[i].StructData);
					}
				}
			}
		}
	}
#endif
}

TSharedPtr<IPropertyHandle> FindPropertyHandle(const FProperty* Property, TArray<TSharedRef<IDetailTreeNode>>& NodesToSearch)
{
#if WITH_MASSENTITY_DEBUG
	TArray<TSharedRef<IDetailTreeNode>> Children;
	while (NodesToSearch.Num() > 0)
	{
		TSharedRef<IDetailTreeNode> CurNode = NodesToSearch.Pop(EAllowShrinking::No);
		if (CurNode->GetNodeType() == EDetailNodeType::Item)
		{
			TSharedPtr<IPropertyHandle> PropertyHandle = CurNode->CreatePropertyHandle();
			if (PropertyHandle.IsValid() && PropertyHandle->GetProperty() == Property)
			{
				return PropertyHandle;
			}
		}

		CurNode->GetChildren(Children, true);
		NodesToSearch.Append(Children);
	}
#endif
	return nullptr;
}

SMassEntitiesList::FFragmentColumn* SMassEntitiesList::GetFragmentColumn(const UScriptStruct* StructType)
{
#if WITH_MASSENTITY_DEBUG
	for (FFragmentColumn& Column : GridColumns)
	{
		if (Column.StructType == StructType)
		{
			return &Column;
		}
	}
#endif
	return nullptr;
}

void SMassEntitiesList::FillGridRow(int RowIndex)
{
#if WITH_MASSENTITY_DEBUG
	int32 GridRow = RowIndex * 2 + NumHeaderRows;
	RowIndex += TopIndex;
	if (RowIndex >= GridRows.Num() || RowIndex < 0)
	{
		return;
	}
	FGridRow& Row = GridRows[RowIndex];
	FMassEntityHandle Entity = Row.Entity;
	TWeakPtr<FMassDebuggerModel> WeakModel = DebuggerModel.ToWeakPtr();
	TWeakPtr<const FMassEntityManager> WeakEntityManager = DebuggerModel->Environment->GetEntityManager().ToWeakPtr();

	// Add the Entity Handle to the grid
	EntityGrid->AddSlot(0, GridRow)
	[
		SNew(SButton)
		.VAlign(VAlign_Fill)
		.HAlign(HAlign_Fill)
		.Text(FText::FromString(Entity.DebugGetDescription()))
		.OnClicked_Lambda([WeakEntityManager, Entity]()
		{
			if (Entity.IsValid() && WeakEntityManager.IsValid())
			{
				FMassDebugger::SelectEntity(*WeakEntityManager.Pin(), Entity);
			}
			return FReply::Handled();
		})
	];

	TArray<TSharedRef<IDetailTreeNode>> NodesToSearch;
	NodesToSearch.Reserve(100);

	//for every selected fragment type
	for (FGridRow::FFragmentInfo& FragmentInf : Row.FragmentInfo)
	{
		if (FragmentInf.PropertyRowGenerator.IsValid())
		{
			const UScriptStruct* FragmentType = FragmentInf.StructType;

			// the entity for this row has this fragment
			SMassEntitiesList::FFragmentColumn* Column = GetFragmentColumn(FragmentInf.StructType);
			if (Column)
			{
				EntityGrid->AddSlot(Column->ColumnNum, GridRow)
				.HAlign(EHorizontalAlignment::HAlign_Center)
				.VAlign(EVerticalAlignment::VAlign_Top)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(4.0f)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "FlatButton")
							.ContentPadding(4.0f)
							.OnClicked_Lambda([Entity, FragmentType, WeakModel]()
							{
								TSharedPtr<FMassDebuggerModel> Model = WeakModel.Pin();
								if (Model.IsValid() && Model->Environment.IsValid() && Model->Environment->EntityManager.IsValid())
								{
									FMassDebugger::SetFragmentWriteBreak(*Model->Environment->EntityManager.Pin().Get(), FragmentType, Entity);
								}
								return FReply::Handled();
							})
							[
								SNew(SImage)
								.Image(FAppStyle::Get().GetBrush("GenericStop"))
								.DesiredSizeOverride(FVector2D(16, 16))
							]
						]
					]
				];

				NodesToSearch = FragmentInf.PropertyRowGenerator->GetRootTreeNodes();

				// loop through the properties on this fragment and fill in those columns
				for (FFragmentColumn::FPropertyColumn& PropColumn : Column->PropertyColumns)
				{
					// some of the properties we want to find might be nested in categories so we need to search the tree
					TSharedPtr<IPropertyHandle> PropertyHandle = FindPropertyHandle(PropColumn.Property, NodesToSearch);
					if (PropertyHandle.IsValid())
					{
						// Found a top-level property on the fragment

						TSharedPtr<SHorizontalBox> HBox = SNew(SHorizontalBox);
						TSharedPtr<SVerticalBox> VBox = SNew(SVerticalBox);
						HBox->AddSlot()
						.HAlign(EHorizontalAlignment::HAlign_Center)
						.VAlign(EVerticalAlignment::VAlign_Top)
						.AutoWidth()
						[
							VBox.ToSharedRef()
						];

						AddPropertyRecursive(HBox, VBox, PropertyHandle);

						EntityGrid->AddSlot(PropColumn.ColumnNum, GridRow)
						[
							HBox.ToSharedRef()
						];
					}
				}

			}
		}
	}
#endif
}

void SMassEntitiesList::PopulateGridColumns()
{
#if WITH_MASSENTITY_DEBUG
	GridColumns.Reset();

	// Column 0 reserved for entity handle
	EntityGrid->AddSlot(0,1)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("EntityHandle", "Entity Handle"))
	];

	int CurColumn = 1;
	for (FName FragmentName : SelectedFragmentNames)
	{
		const UScriptStruct* FragmentStructType = FMassDebugger::GetFragmentTypeFromName(FragmentName);
		if (!FragmentStructType)
		{
			continue;
		}

		FFragmentColumn& FragmentColumn = GridColumns.AddDefaulted_GetRef();
		FragmentColumn.ColumnNum = CurColumn++;
		FragmentColumn.StructType = FragmentStructType;

		for (TFieldIterator<FProperty> It(FragmentStructType); It; ++It)
		{
			FProperty* Property = *It;

			FFragmentColumn::FPropertyColumn& Column = FragmentColumn.PropertyColumns.AddDefaulted_GetRef();
			Column.ColumnNum = CurColumn;
			Column.Property = Property;

			EntityGrid->AddSlot(CurColumn, 1)
			.HAlign(EHorizontalAlignment::HAlign_Left)
			.VAlign(EVerticalAlignment::VAlign_Center)
			.Padding(6.0f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Property->GetName()))
			];
			++CurColumn;
		}

		SGridPanel::FSlot::FSlotArguments& Slot = EntityGrid->AddSlot(FragmentColumn.ColumnNum, 0)
		.ColumnSpan(CurColumn - FragmentColumn.ColumnNum + 1)
		.HAlign(EHorizontalAlignment::HAlign_Center)
		.VAlign(EVerticalAlignment::VAlign_Center)
		.Padding(6.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromName(FragmentName))
		];

		// Separator
		EntityGrid->AddSlot(++CurColumn, 1)
		.RowSpan(100)
		[
			SNew(SSeparator)
			.Orientation(Orient_Vertical)
		];
		++CurColumn;
	}
#endif
}

void SMassEntitiesList::SetTopIndex(int32 NewTopIndex)
{
#if WITH_MASSENTITY_DEBUG
	NewTopIndex = FMath::Clamp(NewTopIndex, 0, FMath::Max(GridRows.Num() - NumGridRowsDrawn, 0));
	int32 Delta = NewTopIndex - TopIndex;
	if (Delta == 0)
	{
		return;
	}
	const int32 MaxGridRow = NumHeaderRows + (2 * NumGridRowsDrawn);

	EntityScroll->SetState((float)NewTopIndex / (float)GridRows.Num(), (float)NumGridRowsDrawn / FMath::Max(1.f, (float)GridRows.Num()));;

	if (TPanelChildren<SGridPanel::FSlot>* ChildrenPtr = static_cast<TPanelChildren<SGridPanel::FSlot>*>(EntityGrid->GetChildren()))
	{
		TPanelChildren<SGridPanel::FSlot>& Children = *ChildrenPtr;

		for (int32 SlotIndex = Children.Num() - 1; SlotIndex >= 0; --SlotIndex)
		{
			SGridPanel::FSlot& Slot = Children[SlotIndex];
			int32 CurRow = Slot.GetRow();
			int32 NewRow = CurRow - (2 * Delta);
			if (CurRow >= NumHeaderRows)
			{
				if (NewRow >= NumHeaderRows && NewRow < MaxGridRow)
				{
					Slot.SetRow(NewRow);
				}
				else
				{
					Children.RemoveAt(SlotIndex);
				}
			}
		}
	}

	TopIndex = NewTopIndex;
	int FillFrom;
	int FillTo;
	if (Delta > 0)
	{
		FillFrom = FMath::Max(NumGridRowsDrawn - Delta, 0);
		FillTo = NumGridRowsDrawn;
	}
	else
	{
		FillFrom = 0;
		FillTo = FMath::Min(NumGridRowsDrawn, -Delta);
	}
	for (int i = FillFrom; i < FillTo; i++)
	{
		FillGridRow(i);
	}
	
#endif
}

FReply SMassEntitiesList::OnClearAllSelectedFragmentsClicked()
{
	SelectedFragmentTypes.Reset();
	SelectedFragmentNames.Reset();
	BuildGrid();
	return FReply::Handled();
}

void SMassEntitiesList::OnFragmentCheckStateChanged(ECheckBoxState NewState, FName FragmentName)
{
#if WITH_MASSENTITY_DEBUG
	const bool bIsChecked = (NewState == ECheckBoxState::Checked);
	if (bIsChecked)
	{
		SelectedFragmentNames.AddUnique(FragmentName);
		SelectedFragmentNames.Sort([](const FName& A, const FName& B) { return A.Compare(B) < 0; });
	}
	else
	{
		SelectedFragmentNames.Remove(FragmentName);
	}

	SelectedFragmentTypes.Reset(SelectedFragmentNames.Num());
	for (FName SelectedFragmentName : SelectedFragmentNames)
	{
		SelectedFragmentTypes.Add(FMassDebugger::GetFragmentTypeFromName(SelectedFragmentName));
	}
	
	for (FGridRow& Row : GridRows)
	{
		Row.bDirty = true;
	}

	BuildGrid();
#endif
}

ECheckBoxState SMassEntitiesList::GetFragmentCheckState(FName FragmentName) const
{
	if (SelectedFragmentNames.Contains(FragmentName))
	{
		return ECheckBoxState::Checked;
	}
	return ECheckBoxState::Unchecked;
}

void SMassEntitiesList::CreateFragmentSelectDropdown()
{
#if WITH_MASSENTITY_DEBUG
	TSharedPtr<SVerticalBox> DropdownContent = SNew(SVerticalBox);

	DropdownContent->AddSlot()
	.AutoHeight()
	.Padding(5.0f)
	[
		SNew(SButton)
			.Text(LOCTEXT("ClearAll", "Clear All"))
			.OnClicked(FOnClicked::CreateSP(this, &SMassEntitiesList::OnClearAllSelectedFragmentsClicked))
	];

	for (const FName& FragmentName : AvailableFragmentNames)
	{
		DropdownContent->AddSlot()
		.AutoHeight()
		.Padding(5.0f)
		[
			SNew(SCheckBox)
			.OnCheckStateChanged(FOnCheckStateChanged::CreateSP(this, &SMassEntitiesList::OnFragmentCheckStateChanged, FragmentName))
			.IsChecked(TAttribute<ECheckBoxState>::CreateSP(this, &SMassEntitiesList::GetFragmentCheckState, FragmentName))
			.Content()
			[
				SNew(STextBlock).Text(FText::FromName(FragmentName))
			]
		];
	}

	TSharedRef<SComboButton> FragmentsButton = SNew(SComboButton)
	.ButtonContent()
	[
		SNew(STextBlock)
		.Text(FText::FromString(TEXT("Select Fragments")))
	]
	.MenuContent()
	[
		SNew(SBox)
		[
			DropdownContent.ToSharedRef()
		]
	]
	.ComboButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton"))
	.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button"))
	.ForegroundColor(FCoreStyle::Get().GetSlateColor("InvertedForeground"))
	.ContentPadding(FMargin(5.0f));

	FragmentSelectBox->SetContent(FragmentsButton);
#endif
}

void SMassEntitiesList::RefreshEntityData()
{
	BuildGrid();
}

#undef LOCTEXT_NAMESPACE