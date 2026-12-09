// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/STedsPropertyColumnPanel.h"

#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "IPropertyTreeRow.h"
#include "ObjectEditorUtils.h"
#include "PropertyEditorDelegates.h"
#include "PropertyPath.h"
#include "SPropertyTreeViewImpl.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/Class.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"

#define LOCTEXT_NAMESPACE "STedsPropertyColumnPanel"

namespace UE::Editor::DataStorage
{
	namespace PropertyColumnPanel::Private
	{
		/** Name of the column holding the pin checkbox */
		static const FName PinColumnName(TEXT("Pinned"));
		/** Name of the column holding the value of the tree item */
		static const FName TreeValueColumnName(TEXT("Value"));
		
		UClass* GetSharedClass(TConstArrayView<TWeakObjectPtr<UObject>> Objects)
		{
			UClass* SharedClass = nullptr;
			for (const TWeakObjectPtr<UObject>& WeakObject : Objects)
			{
				if (const UObject* Object = WeakObject.Get())
				{
					UClass* ObjectClass = Object->GetClass();
					if (!SharedClass)
					{
						SharedClass = ObjectClass;
					}
				
					while (SharedClass && !ObjectClass->IsChildOf(SharedClass))
					{
						SharedClass = SharedClass->GetSuperClass();
					}
				}
			}
			
			return SharedClass;
		}
		
		bool HasPropertiesToShow(const FTedsPropertySource& Source, const UClass* SharedClass,
			const FTedsPinnedPropertyColumns& PinnedColumns)
		{
			if (SharedClass)
			{
				static const FName InlineEditConditionToggleName(TEXT("InlineEditConditionToggle"));
			
				for (TFieldIterator<FProperty> PropertyIt(SharedClass); PropertyIt; ++PropertyIt)
				{
					if (!PropertyIt->HasAnyPropertyFlags(CPF_Edit) || PropertyIt->HasMetaData(InlineEditConditionToggleName))
					{
						continue;
					}
				
					if (PinnedColumns.IsPropertyVisible(Source, **PropertyIt, TConstArrayView<const FProperty*>()))
					{
						return true;
					}
				}
			}
			return false;
		}
		
		bool HasCategorizedProperty(const UClass* SharedClass)
		{
			if (SharedClass)
			{
				for (TFieldIterator<FProperty> PropertyIt(SharedClass); PropertyIt; ++PropertyIt)
				{
					if (PropertyIt->HasAnyPropertyFlags(CPF_Edit) && FObjectEditorUtils::GetCategoryFName(*PropertyIt) != NAME_None)
					{
						return true;
					}
				}
			}
			return false;
		}
	}
	
	void STedsPropertyColumnPanel::Construct(const FArguments& InArgs)
	{
		PinnedColumns = InArgs._PinnedColumns;
		
		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f, 4.0f, 4.0f, 2.0f)
				[
					SNew(SSearchBox)
					.HintText(LOCTEXT("SearchHintText", "Search Properties"))
					.OnTextChanged(this, &STedsPropertyColumnPanel::HandleSearchTextChanged)
				]
				
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(SourceContainer, SVerticalBox)
					]
				]
			]
		];
	}
	
	void STedsPropertyColumnPanel::SetRows(TConstArrayView<RowHandle> InRows, bool bForceRefresh)
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage && SourceContainer.IsValid() && PinnedColumns)
		{
			TArray<FTedsPropertySourceGroup> Groups = PinnedColumns->GroupPropertySourcesByToken(*Storage, InRows);
			TArray<UClass*> GroupClasses;
			GroupClasses.Reserve(Groups.Num());
			for (const FTedsPropertySourceGroup& Group : Groups)
			{
				GroupClasses.Add(PropertyColumnPanel::Private::GetSharedClass(Group.Objects));
			}
			
			for (int32 Index = Groups.Num() - 1; Index >= 0; --Index)
			{
				const FTedsPropertySourceGroup& Group = Groups[Index];
				if (!PropertyColumnPanel::Private::HasPropertiesToShow(
					MakeRepresentativeSource(Group.Token, Group.Label, Group.Objects), GroupClasses[Index], *PinnedColumns))
				{
					Groups.RemoveAt(Index);
					GroupClasses.RemoveAt(Index);
				}
			}

			bool bUnchanged = SourceTrees.Num() == Groups.Num();
			for (int32 Index = 0; bUnchanged && Index < Groups.Num(); ++Index)
			{
				const FSourceTree& Current = *SourceTrees[Index];
				bUnchanged = Current.Token == Groups[Index].Token && Current.Objects == Groups[Index].Objects;
			}

			if (!bUnchanged || bForceRefresh)
			{
				for (const TSharedRef<FSourceTree>& SourceTree : SourceTrees)
				{
					if (SourceTree->Tree.IsValid())
					{
						SourceTree->Tree->SaveExpandedItems();
					}
				}

				SourceTrees.Reset();
				SourceContainer->ClearChildren();

				for (int32 Index = 0; Index < Groups.Num(); ++Index)
				{
					const FTedsPropertySourceGroup& Group = Groups[Index];
					const TSharedRef<FSourceTree> SourceTree = SourceTrees.Add_GetRef(MakeShared<FSourceTree>());
					SourceTree->Token = Group.Token;
					SourceTree->Label = Group.Label;
					SourceTree->Objects = Group.Objects;
					SourceTree->SharedClass = GroupClasses[Index];
				}

				for (int32 SourceIndex = 0; SourceIndex < SourceTrees.Num(); ++SourceIndex)
				{
					const TSharedRef<FSourceTree>& SourceTree = SourceTrees[SourceIndex];

					const FText SectionLabel = SourceTree->Label.IsEmpty()
						? LOCTEXT("RowObjectSectionLabel", "Row")
						: SourceTree->Label;

					// TODO: eventually would love to make this a TEDS Hierarchy Viewer but for now use shared existing resources
					SourceTree->Tree = SNew(SPropertyTreeViewImpl)
						.AllowFavorites(false)
						.IsLockable(false)
						.AllowSearch(false)
						.ShowTopLevelNodes(false)
						.CreateCategoryNodes(PropertyColumnPanel::Private::HasCategorizedProperty(SourceTree->SharedClass))
						.InlineUncategorizedProperties(true)
						.OnPropertyMiddleClicked(this, &STedsPropertyColumnPanel::TogglePinForRow, SourceIndex)
						.ConstructExternalColumnHeaders(this, &STedsPropertyColumnPanel::ConstructPinColumnHeader)
						.ConstructExternalColumnCell(this, &STedsPropertyColumnPanel::ConstructPinColumnCell, SourceIndex)
						.NameColumnWidth(1.0f);

					SourceTree->Tree->SetIsPropertyVisible(
						FIsPropertyVisible::CreateSP(this, &STedsPropertyColumnPanel::IsTreePropertyVisible, SourceIndex));

					TArray<UObject*> ResolvedObjects;
					ResolvedObjects.Reserve(SourceTree->Objects.Num());
					for (const TWeakObjectPtr<UObject>& WeakObject : SourceTree->Objects)
					{
						if (UObject* Object = WeakObject.Get())
						{
							ResolvedObjects.Add(Object);
						}
					}
					SourceTree->Tree->SetObjectArray(ResolvedObjects);

					if (!SearchText.IsEmpty())
					{
						SourceTree->Tree->OnFilterTextChanged(SearchText);
					}

					SourceContainer->AddSlot()
						.AutoHeight()
						.Padding(0.0f, 0.0f, 0.0f, 1.0f)
						[
							SNew(SExpandableArea)
							.InitiallyCollapsed(CollapsedSectionTokens.Contains(SourceTree->Token))
							.OnAreaExpansionChanged(this, &STedsPropertyColumnPanel::HandleSectionExpansionChanged, SourceTree->Token)
							.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
							.BodyBorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
							.HeaderPadding(FMargin(4.0f, 2.0f))
							.Padding(0.0f)
							.HeaderContent()
							[
								SNew(STextBlock)
								.Text(SectionLabel)
								.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
							]
							.BodyContent()
							[
								SourceTree->Tree.ToSharedRef()
							]
						];
				}
			}
		}
	}
	
	void STedsPropertyColumnPanel::ConstructPinColumnHeader(const TSharedRef<SHeaderRow>& HeaderRow)
	{
		HeaderRow->RemoveColumn(PropertyColumnPanel::Private::TreeValueColumnName);
		HeaderRow->SetVisibility(EVisibility::Collapsed);
		
		HeaderRow->AddColumn(
			SHeaderRow::Column(PropertyColumnPanel::Private::PinColumnName)
			.FixedWidth(24.0f)
			.HAlignHeader(HAlign_Center)
			.DefaultLabel(FText::GetEmpty())
			.DefaultTooltip(LOCTEXT("PinColumnTooltip", "Show this property as a column in the spreadsheet.")));
	}
	
	FTedsPropertySource STedsPropertyColumnPanel::MakeRepresentativeSource(const FSourceTree& SourceTree)
	{
		return MakeRepresentativeSource(SourceTree.Token, SourceTree.Label, SourceTree.Objects);
	}
	
	FTedsPropertySource STedsPropertyColumnPanel::MakeRepresentativeSource(FName Token, const FText& Label, TConstArrayView<TWeakObjectPtr<UObject>> Objects)
	{
		return FTedsPropertySource
		{
			.Token = Token,
			.Label = Label,
			.Object = Objects.IsEmpty() ? nullptr : Objects[0]
		};
	}
	
	bool STedsPropertyColumnPanel::IsTreePropertyVisible(const FPropertyAndParent& PropertyAndParent, int32 SourceIndex) const
	{
		if (!PropertyAndParent.ParentProperties.IsEmpty()
			&& (CastField<FOptionalProperty>(PropertyAndParent.ParentProperties[0]) != nullptr
				|| CastField<FArrayProperty>(PropertyAndParent.ParentProperties[0]) != nullptr
				|| CastField<FSetProperty>(PropertyAndParent.ParentProperties[0]) != nullptr
				|| CastField<FMapProperty>(PropertyAndParent.ParentProperties[0]) != nullptr))
		{
			// Array/set/map elements can't be pinned since an array index isn't a stable identity
			// TODO: Eventually you will be able to step into arrays/maps to edit separately but should still disable pinning
			return false;
		}
		
		if (!PinnedColumns || !SourceTrees.IsValidIndex(SourceIndex))
		{
			return true;
		}
		
		return PinnedColumns->IsPropertyVisible(MakeRepresentativeSource(*SourceTrees[SourceIndex]),
			PropertyAndParent.Property, PropertyAndParent.ParentProperties);
	}
	
	void STedsPropertyColumnPanel::HandleSectionExpansionChanged(bool bExpanded, FName Token)
	{
		if (bExpanded)
		{
			CollapsedSectionTokens.Remove(Token);
		}
		else
		{
			CollapsedSectionTokens.Add(Token);
		}
	}

	void STedsPropertyColumnPanel::HandleSearchTextChanged(const FText& InSearchText)
	{
		SearchText = InSearchText;
		for (const TSharedRef<FSourceTree>& SourceTree : SourceTrees)
		{
			if (SourceTree->Tree.IsValid())
			{
				SourceTree->Tree->OnFilterTextChanged(SearchText);
			}
		}
	}
	
	TOptional<FTedsPropertyColumnInfo> STedsPropertyColumnPanel::MakeColumnForRow(const TSharedRef<IPropertyTreeRow>& Row,
		int32 SourceIndex) const
	{
		if (SourceTrees.IsValidIndex(SourceIndex))
		{
			if (const TSharedPtr<FPropertyPath> Path = Row->GetPropertyPath(); Path.IsValid())
			{
				const TSharedRef<FSourceTree>& SourceTree = SourceTrees[SourceIndex];
				return FTedsPinnedPropertyColumns::MakeColumnFromPropertyPath(SourceTree->Token, SourceTree->Label, *Path);
			}
		}
		return {};
	}
	
	TSharedRef<SWidget> STedsPropertyColumnPanel::ConstructPinColumnCell(const FName& ColumnName,
		const TSharedRef<IPropertyTreeRow>& Row, int32 SourceIndex)
	{
		TOptional<FTedsPropertyColumnInfo> RowColumn = ColumnName == PropertyColumnPanel::Private::PinColumnName ? 
			MakeColumnForRow(Row, SourceIndex) : TOptional<FTedsPropertyColumnInfo>();
		if (RowColumn.IsSet())
		{
			const TWeakPtr<FTedsPinnedPropertyColumns> WeakPinnedColumns = PinnedColumns;
			const FTedsPropertyColumnInfo Column = MoveTemp(*RowColumn);

			const TSharedRef<TWeakPtr<SCheckBox>> WeakPinCheckBox = MakeShared<TWeakPtr<SCheckBox>>();
			
			const TSharedRef<SCheckBox> PinCheckBox = SNew(SCheckBox)
				.BackgroundImage(FAppStyle::GetNoBrush())
				.BackgroundHoveredImage(FAppStyle::GetNoBrush())
				.BackgroundPressedImage(FAppStyle::GetNoBrush())
				.CheckedImage(FAppStyle::Get().GetBrush("Icons.Pinned"))
				.CheckedHoveredImage(FAppStyle::Get().GetBrush("Icons.Pinned"))
				.CheckedPressedImage(FAppStyle::Get().GetBrush("Icons.Pinned"))
				.UncheckedImage(FAppStyle::Get().GetBrush("Icons.Unpinned"))
				.UncheckedHoveredImage(FAppStyle::Get().GetBrush("Icons.Unpinned"))
				.UncheckedPressedImage(FAppStyle::Get().GetBrush("Icons.Pinned"))
				.ForegroundColor_Lambda([WeakPinnedColumns, Column, WeakPinCheckBox]() -> FSlateColor
				{
					const TSharedPtr<FTedsPinnedPropertyColumns> Pinned = WeakPinnedColumns.Pin();
					const bool bPinned = Pinned && Pinned->IsPinned(Column);

					const TSharedPtr<SCheckBox> CheckBox = WeakPinCheckBox->Pin();
					const bool bHovered = CheckBox.IsValid() && CheckBox->IsHovered();
					
					if (bPinned)
					{
						return bHovered ? FStyleColors::ForegroundHover : FStyleColors::Foreground;
					}
					return bHovered ? FStyleColors::Foreground : FStyleColors::Foreground.GetSpecifiedColor().CopyWithNewOpacity(0.3f);
				})
				.IsChecked_Lambda([WeakPinnedColumns, Column]()
				{
					const TSharedPtr<FTedsPinnedPropertyColumns> Pinned = WeakPinnedColumns.Pin();
					return Pinned && Pinned->IsPinned(Column) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([WeakPinnedColumns, Column](ECheckBoxState)
				{
					if (const TSharedPtr<FTedsPinnedPropertyColumns> Pinned = WeakPinnedColumns.Pin())
					{
						Pinned->Toggle(Column);
					}
				});
			
			*WeakPinCheckBox = PinCheckBox;
			return PinCheckBox;
		}
		return SNullWidget::NullWidget;
	}
	
	void STedsPropertyColumnPanel::TogglePinForRow(const TSharedPtr<FPropertyPath>& Path, int32 SourceIndex)
	{
		if (PinnedColumns && Path.IsValid() && SourceTrees.IsValidIndex(SourceIndex))
		{
			const TSharedRef<FSourceTree>& SourceTree = SourceTrees[SourceIndex];
			if (TOptional<FTedsPropertyColumnInfo> Column = FTedsPinnedPropertyColumns::MakeColumnFromPropertyPath(SourceTree->Token, SourceTree->Label, *Path))
			{
				PinnedColumns->Toggle(MoveTemp(*Column));
			}
		}
	}
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE
