// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditHierarchyDetails.h"

#include "Algo/Copy.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "Internationalization/Text.h"
#include "MaterialEdit/CharacterMaterialEditViewSettings.h"
#include "Misc/Guid.h"
#include "PropertyHandle.h"
#include "StructUtils/PropertyBag.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialHierarchyDetails"

namespace UE::CharacterMaterialHierarchyDetails::Private
{
	void GetChildCategories(TNotNull<const UHierarchyElement*> Parent, TArray<const UHierarchyCategory*>& OutCategories)
	{
		TSet<const UHierarchyElement*> VisitedElements;
		TFunction<void(TNotNull<const UHierarchyElement*>)> Visit;
		Visit = [&Visit, &VisitedElements, &OutCategories](TNotNull<const UHierarchyElement*> Element)
		{
			if (VisitedElements.Contains(&*Element))
			{
				return;
			}
			VisitedElements.Add(&*Element);
			for (const UHierarchyElement* Child : Element->GetChildren())
			{
				if (!IsValid(Child))
				{
					continue;
				}
				if (const UHierarchyCategory* Category = Cast<UHierarchyCategory>(Child))
				{
					OutCategories.AddUnique(Category);
				}
				else
				{
					Visit(Child);
				}
			}
		};
		Visit(Parent);
	}

	uint32 CalculateElementHash(TNotNull<const UHierarchyElement*> Element, TSet<const UHierarchyElement*>& VisitedElements)
	{
		uint32 Hash = GetTypeHash(&*Element);
		if (VisitedElements.Contains(&*Element))
		{
			return Hash;
		}
		VisitedElements.Add(&*Element);

		Hash = HashCombineFast(Hash, GetTypeHash(Element->GetPersistentIdentity()));
		if (const UHierarchyCategory* Category = Cast<UHierarchyCategory>(Element))
		{
			Hash = HashCombineFast(Hash, GetTypeHash(Category->GetCategoryName()));
		}
		Hash = HashCombineFast(Hash, GetTypeHash(Element->GetChildren().Num()));
		for (const UHierarchyElement* Child : Element->GetChildren())
		{
			Hash = HashCombineFast(Hash, IsValid(Child) ? CalculateElementHash(Child, VisitedElements) : 0);
		}
		return Hash;
	}
}

struct FCharacterMaterialHierarchyDetails::FRow
{
	TSharedPtr<IPropertyHandle> Handle;
	TArray<const UHierarchyCategory*> Categories;
};

void FCharacterMaterialHierarchyDetails::ResetMappingConfig()
{
	MappingConfig.Reset();
	MappedSourcePaths.Reset();
}

void FCharacterMaterialHierarchyDetails::UpdateMappingConfig(TNotNull<const UCharacterMaterialEditConfig*> Config)
{
	MappingConfig = Config;
	MappedSourcePaths.Reset();
	for (const UCharacterMaterialEditMapping* Mapping : Config->Mappings)
	{
		if (!IsValid(Mapping))
		{
			continue;
		}
		Algo::Copy(Mapping->GetMappedProperties(), MappedSourcePaths);
	}
}

bool FCharacterMaterialHierarchyDetails::IsPropertyUnmapped(FName SourcePath) const
{
	// A reference is sufficient; this does not validate types, target slots, or runtime effects.
	return MappingConfig.IsValid() && !SourcePath.IsNone() && !MappedSourcePaths.Contains(SourcePath);
}

bool FCharacterMaterialHierarchyDetails::ShouldShowProperty(FName SourcePath) const
{
	return !bHideUnmappedProperties || !IsPropertyUnmapped(SourcePath);
}

void FCharacterMaterialHierarchyDetails::AddUnmappedWarning(IDetailPropertyRow& Row, FName SourcePath, FName AdditionalSourcePath) const
{
	if (!IsPropertyUnmapped(SourcePath) && !IsPropertyUnmapped(AdditionalSourcePath))
	{
		return;
	}

	FDetailWidgetDecl* NameContent = Row.CustomNameWidget();
	if (!NameContent)
	{
		TSharedPtr<SWidget> NameWidget;
		TSharedPtr<SWidget> ValueWidget;
		FDetailWidgetRow DefaultRow;
		Row.GetDefaultWidgets(NameWidget, ValueWidget, DefaultRow);
		// Keep the original row's reset override authoritative rather than copying it to a second owner.
		DefaultRow.CustomResetToDefault.Reset();
		Row.CustomWidget(/*bShowChildren*/ true) = DefaultRow;
		NameContent = Row.CustomNameWidget();
	}

	// There is no name-extension slot. Wrap the existing name without replacing the value or reset.
	const TSharedRef<SWidget> ExistingName = NameContent->Widget;
	NameContent->Widget = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(SImage)
			.Image(FAppStyle::Get().GetBrush(TEXT("Icons.Warning")))
			.ColorAndOpacity(FSlateColor::UseForeground())
			.ToolTipText(LOCTEXT("UnmappedPropertyTooltip", "Property is not mapped to a material parameter"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			ExistingName
		];
}

void FCharacterMaterialHierarchyDetails::UpdatePropertyCounts(
	const TArray<TSharedPtr<IPropertyHandle>>& AllProperties,
	const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties, bool bFilterNestedProperties)
{
	TSet<FName> AllPaths;
	TSet<FName> VisiblePaths;
	TFunction<void(const TSharedPtr<IPropertyHandle>&, const FString&, bool, TSet<FName>&)> CollectLeaves;
	CollectLeaves = [this, &CollectLeaves](const TSharedPtr<IPropertyHandle>& Handle,
		const FString& ParentPath, bool bFilterProperties, TSet<FName>& OutPaths)
	{
		const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
		if (!Property)
		{
			return;
		}
		const FString Path = ParentPath.IsEmpty() ? Property->GetName() : ParentPath + TEXT(".") + Property->GetName();
		const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (StructProperty && !UCharacterMaterialEditConfig::IsLeafValueStruct(StructProperty->Struct))
		{
			uint32 NumChildren = 0;
			Handle->GetNumChildren(NumChildren);
			for (uint32 Index = 0; Index < NumChildren; ++Index)
			{
				CollectLeaves(Handle->GetChildHandle(Index), Path, bFilterProperties, OutPaths);
			}
		}
		else if (!bFilterProperties || ShouldShowProperty(FName(*Path)))
		{
			OutPaths.Add(FName(*Path));
		}
	};
	for (const TSharedPtr<IPropertyHandle>& Handle : AllProperties)
	{
		CollectLeaves(Handle, FString(), false, AllPaths);
	}
	for (const TSharedPtr<IPropertyHandle>& Handle : VisibleProperties)
	{
		CollectLeaves(Handle, FString(), bFilterNestedProperties, VisiblePaths);
	}
	TotalPropertyCount = AllPaths.Num();
	VisiblePropertyCount = VisiblePaths.Num();
}

uint32 FCharacterMaterialHierarchyDetails::CalculateHierarchyHash(const UHierarchyElement* Element)
{
	if (!IsValid(Element))
	{
		return 0;
	}
	TSet<const UHierarchyElement*> VisitedElements;
	return UE::CharacterMaterialHierarchyDetails::Private::CalculateElementHash(Element, VisitedElements);
}

bool FCharacterMaterialHierarchyDetails::BuildRows(const UPropertyBagHierarchyRoot* Root,
	const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties, TArray<FRow>& OutRows) const
{
	OutRows.Reset();
	if (!IsValid(Root))
	{
		return false;
	}

	TMap<FGuid, TSharedPtr<IPropertyHandle>> HandlesById;
	TArray<TSharedPtr<IPropertyHandle>> UniqueProperties;
	TSet<const FProperty*> DisplayedProperties;
	for (const TSharedPtr<IPropertyHandle>& Handle : ChildProperties)
	{
		const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
		if (!Property || DisplayedProperties.Contains(Property))
		{
			continue;
		}
		DisplayedProperties.Add(Property);

		// Never resolve through the config's schema: a live displayed state can still use an older bag.
		const UPropertyBag* Bag = Cast<UPropertyBag>(Property->GetOwnerStruct());
		if (const FPropertyBagPropertyDesc* Desc = Bag ? Bag->FindPropertyDescByProperty(Property) : nullptr)
		{
			if (HandlesById.Contains(Desc->ID))
			{
				continue;
			}
			HandlesById.Add(Desc->ID, Handle);
		}
		UniqueProperties.Add(Handle);
	}
	if (HandlesById.IsEmpty())
	{
		return false;
	}

	TSet<const FProperty*> ClaimedProperties;
	TSet<const UHierarchyElement*> VisitedElements;
	TArray<const UHierarchyCategory*> CategoryPath;
	TFunction<void(TNotNull<const UHierarchyElement*>, bool)> Visit;
	Visit = [this, Root, &Visit, &HandlesById, &ClaimedProperties, &VisitedElements, &CategoryPath, &OutRows](
		TNotNull<const UHierarchyElement*> Element, bool bParentVisible)
	{
		if (VisitedElements.Contains(&*Element))
		{
			return;
		}
		VisitedElements.Add(&*Element);

		const UHierarchyCategory* Category = Cast<UHierarchyCategory>(Element);
		bool bVisible = bParentVisible;
		if (Category)
		{
			CategoryPath.Add(Category);
			bVisible = bVisible && IsCategoryVisible(Root, Category->GetPersistentIdentity());
		}

		if (Element->IsA<UPropertyBagHierarchyProperty>())
		{
			const FHierarchyElementIdentity Identity = Element->GetPersistentIdentity();
			const TSharedPtr<IPropertyHandle>* Handle = Identity.Guids.Num() == 1 ? HandlesById.Find(Identity.Guids[0]) : nullptr;
			if (Handle && !ClaimedProperties.Contains((*Handle)->GetProperty()))
			{
				// Hidden occurrences also claim their property, so they cannot leak into the leftovers.
				ClaimedProperties.Add((*Handle)->GetProperty());
				if (bVisible)
				{
					FRow& Row = OutRows.AddDefaulted_GetRef();
					Row.Handle = *Handle;
					Row.Categories = CategoryPath;
				}
			}
		}
		for (const UHierarchyElement* Child : Element->GetChildren())
		{
			if (IsValid(Child))
			{
				Visit(Child, bVisible);
			}
		}
		if (Category)
		{
			CategoryPath.Pop();
		}
	};
	Visit(Root, true);

	for (const TSharedPtr<IPropertyHandle>& Handle : UniqueProperties)
	{
		if (!ClaimedProperties.Contains(Handle->GetProperty()))
		{
			FRow& Row = OutRows.AddDefaulted_GetRef();
			Row.Handle = Handle;
		}
	}
	return true;
}

bool FCharacterMaterialHierarchyDetails::GetVisibleProperties(const UPropertyBagHierarchyRoot* Root,
	const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties,
	TArray<TSharedPtr<IPropertyHandle>>& OutVisibleProperties) const
{
	OutVisibleProperties.Reset();
	TArray<FRow> Rows;
	if (!BuildRows(Root, ChildProperties, Rows))
	{
		return false;
	}
	OutVisibleProperties.Reserve(Rows.Num());
	for (const FRow& Row : Rows)
	{
		OutVisibleProperties.Add(Row.Handle);
	}
	return true;
}

bool FCharacterMaterialHierarchyDetails::AddRows(IDetailChildrenBuilder& ChildBuilder, const UPropertyBagHierarchyRoot* Root,
	const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties,
	TFunctionRef<void(TSharedPtr<IPropertyHandle>, IDetailGroup*)> AddRow,
	TFunction<bool(TSharedPtr<IPropertyHandle>)> ShouldAddRow)
{
	TArray<FRow> Rows;
	if (!BuildRows(Root, ChildProperties, Rows))
	{
		return false;
	}

	TMap<const UHierarchyCategory*, IDetailGroup*> Groups;
	for (const FRow& Row : Rows)
	{
		if (ShouldAddRow && !ShouldAddRow(Row.Handle))
		{
			continue;
		}

		// Lazy ancestor creation means a category with only suppressed compound-control rows stays absent.
		IDetailGroup* ParentGroup = nullptr;
		if (bGroupByCategory)
		{
			for (const UHierarchyCategory* Category : Row.Categories)
			{
				IDetailGroup*& Group = Groups.FindOrAdd(Category);
				if (!Group)
				{
					const FName GroupName(*(Root->GetPathName() + TEXT(":") + Category->GetPathName()));
					Group = ParentGroup
						? &ParentGroup->AddGroup(GroupName, Category->GetCategoryAsText(), true)
						: &ChildBuilder.AddGroup(GroupName, Category->GetCategoryAsText(), true);
				}
				ParentGroup = Group;
			}
		}
		AddRow(Row.Handle, ParentGroup);
	}
	return true;
}

bool FCharacterMaterialHierarchyDetails::IsCategoryVisible(TNotNull<const UPropertyBagHierarchyRoot*> Root, const FHierarchyElementIdentity& Identity) const
{
	const TSet<FHierarchyElementIdentity>* HiddenCategories = HiddenCategoriesByRoot.Find(Root);
	return !HiddenCategories || !HiddenCategories->Contains(Identity);
}

void FCharacterMaterialHierarchyDetails::ToggleCategory(TWeakObjectPtr<const UPropertyBagHierarchyRoot> Root,
	FHierarchyElementIdentity Identity, FSimpleDelegate OnChanged)
{
	// Categories initialize their identity on creation and repair legacy identities in PostLoad.
	if (!Root.IsValid() || !ensure(Identity.IsValid()))
	{
		return;
	}
	for (auto It = HiddenCategoriesByRoot.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}
	TSet<FHierarchyElementIdentity>& HiddenCategories = HiddenCategoriesByRoot.FindOrAdd(Root.Get());
	if (HiddenCategories.Contains(Identity))
	{
		HiddenCategories.Remove(Identity);
	}
	else
	{
		HiddenCategories.Add(MoveTemp(Identity));
	}
	OnChanged.ExecuteIfBound();
}

void FCharacterMaterialHierarchyDetails::BuildCategoryMenu(FMenuBuilder& MenuBuilder,
	TWeakObjectPtr<const UPropertyBagHierarchyRoot> Root, TWeakObjectPtr<const UHierarchyElement> Parent,
	FSimpleDelegate OnChanged, TArray<TWeakObjectPtr<const UHierarchyElement>> Ancestors)
{
	if (!Root.IsValid() || !Parent.IsValid() || Ancestors.Contains(Parent))
	{
		return;
	}
	Ancestors.Add(Parent);
	if (Parent.Get() == Root.Get())
	{
		MenuBuilder.AddMenuEntry(LOCTEXT("ShowAllLabel", "Show All"),
			LOCTEXT("ShowAllTooltip", "Show every category in this material hierarchy."),
			FSlateIcon(), FUIAction(FExecuteAction::CreateSPLambda(this, [this, Root, OnChanged]()
			{
				if (Root.IsValid() && HiddenCategoriesByRoot.Remove(Root.Get()) > 0)
				{
					OnChanged.ExecuteIfBound();
				}
			})));
		MenuBuilder.AddSeparator();
	}

	TArray<const UHierarchyCategory*> Categories;
	UE::CharacterMaterialHierarchyDetails::Private::GetChildCategories(Parent.Get(), Categories);
	for (const UHierarchyCategory* Category : Categories)
	{
		if (Ancestors.Contains(Category))
		{
			continue;
		}
		const FHierarchyElementIdentity Identity = Category->GetPersistentIdentity();
		const FUIAction ToggleAction(
			FExecuteAction::CreateSP(this, &FCharacterMaterialHierarchyDetails::ToggleCategory, Root, Identity, OnChanged),
			FCanExecuteAction::CreateLambda([Root]()
			{
				return Root.IsValid();
			}),
			FIsActionChecked::CreateSPLambda(this, [this, Root, Identity]()
			{
				return Root.IsValid() && IsCategoryVisible(Root.Get(), Identity);
			}));

		TArray<const UHierarchyCategory*> DescendantCategories;
		UE::CharacterMaterialHierarchyDetails::Private::GetChildCategories(Category, DescendantCategories);
		if (!DescendantCategories.IsEmpty())
		{
			MenuBuilder.AddSubMenu(Category->GetCategoryAsText(),
				LOCTEXT("CategoryVisibilityTooltip", "Show this category. Hidden parents also hide their descendants without changing their individual settings."),
				FNewMenuDelegate::CreateSP(this, &FCharacterMaterialHierarchyDetails::BuildCategoryMenu,
					Root, TWeakObjectPtr<const UHierarchyElement>(Category), OnChanged, Ancestors),
				ToggleAction, NAME_None, EUserInterfaceActionType::ToggleButton);
		}
		else
		{
			MenuBuilder.AddMenuEntry(Category->GetCategoryAsText(),
				LOCTEXT("LeafCategoryVisibilityTooltip", "Show this category when its parent categories are shown."),
				FSlateIcon(), ToggleAction, NAME_None, EUserInterfaceActionType::ToggleButton);
		}
	}
}

TSharedRef<SWidget> FCharacterMaterialHierarchyDetails::BuildViewOptionsMenu(const UPropertyBagHierarchyRoot* Root, FSimpleDelegate OnChanged,
	TWeakPtr<IPropertyUtilities> PropertyUtilities)
{
	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.AddWidget(
		SNew(SBox)
		.HAlign(HAlign_Right)
		[
			SNew(STextBlock)
			.Text(TAttribute<FText>::CreateSPLambda(this, [this]()
			{
				return FText::Format(LOCTEXT("PropertyCounts", "Properties: {0} / {1}"),
					FText::AsNumber(VisiblePropertyCount), FText::AsNumber(TotalPropertyCount));
			}))
			.ToolTipText(LOCTEXT("PropertyCountsTooltip", "Visible / Total source properties after category and unmapped-property filters. UV channels count separately; search text and collapsed groups do not affect this count."))
		],
		FText::GetEmpty());
	MenuBuilder.AddSeparator();
	if (IsValid(Root))
	{
		MenuBuilder.AddSubMenu(LOCTEXT("CategoriesLabel", "Categories"),
			LOCTEXT("ShowTooltip", "Choose which material parameter categories are shown."),
			FNewMenuDelegate::CreateSP(this, &FCharacterMaterialHierarchyDetails::BuildCategoryMenu,
				TWeakObjectPtr<const UPropertyBagHierarchyRoot>(Root), TWeakObjectPtr<const UHierarchyElement>(Root),
				OnChanged, TArray<TWeakObjectPtr<const UHierarchyElement>>()));
	}
	MenuBuilder.AddMenuEntry(LOCTEXT("GroupByCategoryLabel", "Group by Category"),
		LOCTEXT("GroupByCategoryTooltip", "Show category headers. When disabled, visible properties follow hierarchy order without category headers."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSPLambda(this, [this, OnChanged]()
			{
				bGroupByCategory = !bGroupByCategory;
				OnChanged.ExecuteIfBound();
			}),
			FCanExecuteAction::CreateLambda([WeakRoot = TWeakObjectPtr<const UPropertyBagHierarchyRoot>(Root)]()
			{
				return WeakRoot.IsValid();
			}),
			FIsActionChecked::CreateSPLambda(this, [this]()
			{
				return bGroupByCategory;
			})),
		NAME_None, EUserInterfaceActionType::ToggleButton);
	MenuBuilder.AddMenuEntry(LOCTEXT("HideUnmappedPropertiesLabel", "Hide Unmapped Properties"),
		LOCTEXT("HideUnmappedPropertiesTooltip", "Hide properties not referenced by any material mapping. Requires a material configuration."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSPLambda(this, [this, OnChanged]()
			{
				bHideUnmappedProperties = !bHideUnmappedProperties;
				OnChanged.ExecuteIfBound();
			}),
			FCanExecuteAction::CreateSPLambda(this, [this]()
			{
				return MappingConfig.IsValid();
			}),
			FIsActionChecked::CreateSPLambda(this, [this]()
			{
				return bHideUnmappedProperties;
			})),
		NAME_None, EUserInterfaceActionType::ToggleButton);

	// The color picker options persist per user and apply to every UV color picker of the panel, which follows them
	// through attributes, so the rows are kept; the tree is refreshed only to measure their new heights.
	MenuBuilder.AddSeparator();
	const auto RefreshTree = [PropertyUtilities]()
	{
		if (const TSharedPtr<IPropertyUtilities> Utilities = PropertyUtilities.Pin())
		{
			Utilities->RequestRefresh();
		}
	};
	MenuBuilder.AddMenuEntry(LOCTEXT("ExpandColorPickersLabel", "Expand Color Pickers"),
		LOCTEXT("ExpandColorPickersTooltip", "Show each color picker's swatch in the panel, to pick by clicking or dragging on it, instead of a color block that opens the swatch in a window."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([RefreshTree]()
			{
				UCharacterMaterialEditViewSettings* Settings = UCharacterMaterialEditViewSettings::Get();
				Settings->SetExpandColorPickers(!Settings->bExpandColorPickers);
				RefreshTree();
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([]()
			{
				return UCharacterMaterialEditViewSettings::Get()->bExpandColorPickers;
			})),
		NAME_None, EUserInterfaceActionType::ToggleButton);
	MenuBuilder.AddMenuEntry(LOCTEXT("ShowColorValuesLabel", "Show Color Values"),
		LOCTEXT("ShowColorValuesTooltip", "Show each color picker's color as hex sRGB and R, G, B (0 to 255) beside it, to copy it, or to type or paste a color that moves the picker to the nearest color it holds."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([RefreshTree]()
			{
				UCharacterMaterialEditViewSettings* Settings = UCharacterMaterialEditViewSettings::Get();
				Settings->SetShowColorValues(!Settings->bShowColorValues);
				RefreshTree();
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([]()
			{
				return UCharacterMaterialEditViewSettings::Get()->bShowColorValues;
			})),
		NAME_None, EUserInterfaceActionType::ToggleButton);
	MenuBuilder.AddMenuEntry(LOCTEXT("ShowUVSlidersLabel", "Show UV Sliders"),
		LOCTEXT("ShowUVSlidersTooltip", "Show the U and V sliders under each color picker's swatch. Hidden, the swatch is all there is to pick by."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([RefreshTree]()
			{
				UCharacterMaterialEditViewSettings* Settings = UCharacterMaterialEditViewSettings::Get();
				Settings->SetShowUVSliders(!Settings->bShowUVSliders);
				RefreshTree();
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([]()
			{
				return UCharacterMaterialEditViewSettings::Get()->bShowUVSliders;
			})),
		NAME_None, EUserInterfaceActionType::ToggleButton);

	MenuBuilder.AddSeparator();
	MenuBuilder.AddMenuEntry(LOCTEXT("RefreshLabel", "Refresh"),
		LOCTEXT("RefreshTooltip", "Rebuild the entire details panel using the current configuration."),
		FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([PropertyUtilities]()
		{
			if (const TSharedPtr<IPropertyUtilities> Utilities = PropertyUtilities.Pin())
			{
				Utilities->RequestForceRefresh();
			}
		})));
	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> FCharacterMaterialHierarchyDetails::CreateViewOptionsWidget(
	TFunction<const UPropertyBagHierarchyRoot*()> GetRoot, FSimpleDelegate OnChanged,
	TWeakPtr<IPropertyUtilities> PropertyUtilities)
{
	const TWeakPtr<FCharacterMaterialHierarchyDetails> WeakThis = AsShared();
	const TSharedRef<SLayeredImage> SettingsImage = SNew(SLayeredImage)
		.Image(FAppStyle::Get().GetBrush(TEXT("Icons.Settings")))
		.ColorAndOpacity(FSlateColor::UseForeground());
	SettingsImage->AddLayer(TAttribute<const FSlateBrush*>::CreateLambda([WeakThis, GetRoot]() -> const FSlateBrush*
	{
		const TSharedPtr<FCharacterMaterialHierarchyDetails> Details = WeakThis.Pin();
		const UPropertyBagHierarchyRoot* Root = GetRoot ? GetRoot() : nullptr;
		if (Details && Details->bHideUnmappedProperties && Details->MappingConfig.IsValid())
		{
			return FAppStyle::Get().GetBrush(TEXT("Icons.BadgeModified"));
		}
		if (!Details || !IsValid(Root))
		{
			return nullptr;
		}

		const TSet<FHierarchyElementIdentity>* HiddenCategories = Details->HiddenCategoriesByRoot.Find(Root);
		if (!HiddenCategories || HiddenCategories->IsEmpty())
		{
			return nullptr;
		}

		TArray<const UHierarchyElement*> PendingElements;
		TSet<const UHierarchyElement*> VisitedElements;
		PendingElements.Add(Root);
		while (!PendingElements.IsEmpty())
		{
			const UHierarchyElement* Element = PendingElements.Pop();
			if (!IsValid(Element) || VisitedElements.Contains(Element))
			{
				continue;
			}
			VisitedElements.Add(Element);
			if (const UHierarchyCategory* Category = Cast<UHierarchyCategory>(Element))
			{
				if (HiddenCategories->Contains(Category->GetPersistentIdentity()))
				{
					return FAppStyle::Get().GetBrush(TEXT("Icons.BadgeModified"));
				}
			}
			for (const UHierarchyElement* Child : Element->GetChildren())
			{
				PendingElements.Add(Child);
			}
		}
		return nullptr;
	}));

	const TFunction<TSharedRef<SWidget>()> MakeMenu = [WeakThis, GetRoot, OnChanged, PropertyUtilities]() -> TSharedRef<SWidget>
	{
		const TSharedPtr<FCharacterMaterialHierarchyDetails> Details = WeakThis.Pin();
		return Details ? Details->BuildViewOptionsMenu(GetRoot ? GetRoot() : nullptr, OnChanged, PropertyUtilities) : SNullWidget::NullWidget;
	};

	return SNew(SBox)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		[
			SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>(TEXT("SimpleComboButton")))
			.HasDownArrow(false)
			.OnGetMenuContent(FOnGetContent::CreateLambda(MakeMenu))
			.AddMetaData<FCharacterMaterialViewOptionsMenuMetaData>(MakeMenu)
			.ToolTipText(LOCTEXT("ViewOptionsTooltip", "View options"))
			.ButtonContent()
			[
				SettingsImage
			]
		];
}

#undef LOCTEXT_NAMESPACE
