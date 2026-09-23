// Copyright Epic Games, Inc. All Rights Reserved.

#include "Wardrobe/Customizations/CharacterWardrobeItemStateDetails.h"

#include "Wardrobe/CharacterWardrobeItemState.h"

#include "StructUtils/PropertyBag.h"

#include "MaterialEdit/Customization/CharacterMaterialEditHierarchyDetails.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"

#include "Templates/Function.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "CharacterWardrobeItemStateDetails"

namespace UE::CharacterEditPipelineTools::Private
{
	/** Inspect grouping structs by full source path without replacing their assembly-default reset rows. */
	static bool AllSourceLeavesMatch(const TSharedPtr<IPropertyHandle>& Handle, const FString& ParentPath,
		TFunctionRef<bool(FName)> Predicate)
	{
		const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
		if (!Property)
		{
			return false;
		}
		const FString SourcePath = ParentPath.IsEmpty() ? Property->GetName() : ParentPath + TEXT(".") + Property->GetName();
		if (!FCharacterMaterialEditParameterDetails::IsGroupingProperty(Property))
		{
			return Predicate(FName(*SourcePath));
		}

		uint32 NumChildren = 0;
		Handle->GetNumChildren(NumChildren);
		for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
		{
			if (!AllSourceLeavesMatch(Handle->GetChildHandle(ChildIndex), SourcePath, Predicate))
			{
				return false;
			}
		}
		return NumChildren > 0;
	}

	/**
	 * Exports the item's assembly default for the row's property. Unset when the item has no default for that
	 * property, or one of a different type, in which case there is nothing meaningful to reset to.
	 */
	static TOptional<FString> GetDefaultValueAsString(
		const TSharedPtr<IPropertyHandle>& InRowHandle,
		const TWeakObjectPtr<UCharacterWardrobeItemState>& InItemState)
	{
		TOptional<FString> Value;

		const UCharacterWardrobeItemState* ItemState = InItemState.Get();
		if (!ItemState || !InRowHandle.IsValid())
		{
			return Value;
		}

		const FProperty* RowProperty = InRowHandle->GetProperty();
		if (!RowProperty)
		{
			return Value;
		}

		const FInstancedPropertyBag& DefaultValues = ItemState->DefaultValues;

		const FPropertyBagPropertyDesc* DefaultDesc = DefaultValues.FindPropertyDescByName(RowProperty->GetFName());
		if (!DefaultDesc || !DefaultDesc->CachedProperty
			|| !DefaultDesc->CachedProperty->SameType(RowProperty))
		{
			return Value;
		}

		const FProperty* DefaultProperty = DefaultDesc->CachedProperty;
		const void* DefaultValuePtr = DefaultProperty->ContainerPtrToValuePtr<void>(DefaultValues.GetValue().GetMemory());

		FString DefaultValue;
		DefaultProperty->ExportTextItem_Direct(DefaultValue, DefaultValuePtr, nullptr, nullptr, PPF_None);

		return DefaultValue;
	}

	/** Drives the row's reset affordance: shown only while the value differs from the item's assembly default. */
	static bool CanResetToDefault(
		TSharedPtr<IPropertyHandle> InRowHandle,
		TWeakObjectPtr<UCharacterWardrobeItemState> InItemState)
	{
		const TOptional<FString> DefaultValue = GetDefaultValueAsString(InRowHandle, InItemState);
		if (!DefaultValue.IsSet())
		{
			return false;
		}

		FString CurrentValue;
		if (InRowHandle->GetValueAsFormattedString(CurrentValue) != FPropertyAccess::Success)
		{
			return false;
		}

		return DefaultValue.GetValue() != CurrentValue;
	}

	/** Writes the item's assembly default back into the row. */
	static void ResetToDefault(
		TSharedPtr<IPropertyHandle> InRowHandle,
		TWeakObjectPtr<UCharacterWardrobeItemState> InItemState)
	{
		const TOptional<FString> DefaultValue = GetDefaultValueAsString(InRowHandle, InItemState);
		if (DefaultValue.IsSet())
		{
			// Writing through the handle puts this on the same path as a hand-edit, so the view's property-changed
			// handler commits it through the tool: the override survives, now holding the default value. Clearing
			// the override instead would be closer to the affordance's usual meaning, but the parameter would then
			// read as unset until the next assembly repopulated it.
			InRowHandle->SetValueFromFormattedString(DefaultValue.GetValue());
		}
	}
}

FCharacterWardrobeParameterOverridesDetails::FCharacterWardrobeParameterOverridesDetails(
	const TSharedPtr<IPropertyHandle> InBagProperty,
	const TSharedPtr<IPropertyUtilities>& InPropertyUtilities,
	UCharacterWardrobeItemState* InItemState)
	// The bag mirrors the parameters the pipeline assembled, so the schema is not the user's to edit.
	: FPropertyBagInstanceDataDetails(InBagProperty, InPropertyUtilities, /*bInFixedLayout*/ true)
	, ItemState(InItemState)
	, HierarchyDetails(MakeShared<FCharacterMaterialHierarchyDetails>())
{
}

const UCharacterMaterialEditConfig* FCharacterWardrobeParameterOverridesDetails::GetMappingConfig() const
{
	const UCharacterWardrobeItemState* State = ItemState.Get();
	return State ? State->MaterialEditConfig.Get() : nullptr;
}

const UPropertyBagHierarchyRoot* FCharacterWardrobeParameterOverridesDetails::GetHierarchyRoot() const
{
	const UCharacterMaterialEditConfig* Config = GetMappingConfig();
	return IsValid(Config) ? Cast<UPropertyBagHierarchyRoot>(Config->PropertyHierarchy) : nullptr;
}

uint32 FCharacterWardrobeParameterOverridesDetails::CalculateLayoutHash() const
{
	const UCharacterMaterialEditConfig* Config = GetMappingConfig();
	return HashCombineFast(GetTypeHash(Config), FCharacterMaterialHierarchyDetails::CalculateHierarchyHash(GetHierarchyRoot()));
}

TSharedRef<SWidget> FCharacterWardrobeParameterOverridesDetails::CreateViewOptionsWidget(TWeakPtr<IPropertyUtilities> PropertyUtilities)
{
	const TWeakPtr<FCharacterWardrobeParameterOverridesDetails> WeakThis = SharedThis(this);
	return HierarchyDetails->CreateViewOptionsWidget(
		[WeakThis]() -> const UPropertyBagHierarchyRoot*
		{
			const TSharedPtr<FCharacterWardrobeParameterOverridesDetails> Details = WeakThis.Pin();
			return Details ? Details->GetHierarchyRoot() : nullptr;
		},
		FSimpleDelegate::CreateSPLambda(this, [this]()
		{
			bLayoutRefreshRequested = true;
		}), PropertyUtilities);
}

void FCharacterWardrobeParameterOverridesDetails::Tick(float DeltaTime)
{
	FPropertyBagInstanceDataDetails::Tick(DeltaTime);
	const uint32 LayoutHash = CalculateLayoutHash();
	if (bLayoutRefreshRequested || LayoutHash != LastLayoutHash)
	{
		bLayoutRefreshRequested = false;
		LastLayoutHash = LayoutHash;
		OnRegenerateChildren.ExecuteIfBound();
	}
}

void FCharacterWardrobeParameterOverridesDetails::AddChildRows(
	IDetailChildrenBuilder& ChildBuilder, const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties)
{
	LastLayoutHash = CalculateLayoutHash();
	bLayoutRefreshRequested = false;
	if (const UCharacterMaterialEditConfig* Config = GetMappingConfig(); IsValid(Config))
	{
		HierarchyDetails->UpdateMappingConfig(Config);
	}
	else
	{
		HierarchyDetails->ResetMappingConfig();
	}
	// Bag fields are runtime source paths; exclude hidden sources before pairing or group creation.
	TArray<TSharedPtr<IPropertyHandle>> FilteredProperties = ChildProperties;
	FilteredProperties.RemoveAll([this](const TSharedPtr<IPropertyHandle>& Handle)
	{
		return UE::CharacterEditPipelineTools::Private::AllSourceLeavesMatch(Handle, FString(), [this](FName SourcePath)
		{
			return !HierarchyDetails->ShouldShowProperty(SourcePath);
		});
	});
	const UPropertyBagHierarchyRoot* Root = GetHierarchyRoot();
	TArray<TSharedPtr<IPropertyHandle>> VisibleProperties;
	const bool bUsesHierarchy = HierarchyDetails->GetVisibleProperties(Root, FilteredProperties, VisibleProperties);
	if (!bUsesHierarchy)
	{
		VisibleProperties = FilteredProperties;
	}
	HierarchyDetails->UpdatePropertyCounts(ChildProperties, VisibleProperties, /*bFilterNestedProperties*/ false);
	PrepareMaterialControls(VisibleProperties);

	if (bUsesHierarchy)
	{
		HierarchyDetails->AddRows(ChildBuilder, Root, FilteredProperties,
			[this, &ChildBuilder](TSharedPtr<IPropertyHandle> Handle, IDetailGroup* Group)
			{
				AddChildRow(ChildBuilder, Handle, Group);
			},
			[this](TSharedPtr<IPropertyHandle> Handle)
			{
				return Handle.IsValid() && Handle->GetProperty() && !ParameterDetails.IsMerged(Handle->GetProperty()->GetFName());
			});
	}
	else
	{
		VisibleProperties.RemoveAll([this](const TSharedPtr<IPropertyHandle>& Handle)
		{
			return !Handle.IsValid() || !Handle->GetProperty() || ParameterDetails.IsMerged(Handle->GetProperty()->GetFName());
		});
		// Match the fixed-layout bag's no-hierarchy fallback, after excluding merged channels.
		FInstancedStructDataDetails::AddChildRows(ChildBuilder, VisibleProperties);
	}

	ParameterDetails.Reset();
}

void FCharacterWardrobeParameterOverridesDetails::OnChildRowAdded(IDetailPropertyRow& InChildRow)
{
	const TSharedPtr<IPropertyHandle> RowHandle = InChildRow.GetPropertyHandle();
	if (!RowHandle.IsValid())
	{
		return;
	}

	const FProperty* Property = RowHandle->GetProperty();
	const FName Path = Property ? Property->GetFName() : NAME_None;
	const FName PairedPath = ParameterDetails.GetPairedPath(Path);
	if (!PairedPath.IsNone() && ParameterDetails.CustomizeRow(InChildRow, Path, MakeUVResetFactory(), /*bClampUVToUIRange*/ true))
	{
		HierarchyDetails->AddUnmappedWarning(InChildRow, Path, PairedPath);
		return;
	}

	// Texture widgets retain the host's assembly-default reset override below.
	ParameterDetails.CustomizeRow(InChildRow, Path, MakeUVResetFactory(), /*bClampUVToUIRange*/ true);

	// Incomplete, filtered, ambiguous, or missing-texture pairs remain ordinary editable rows.
	// Preplanning ensures each emitted row receives exactly one reset override.
	InChildRow.OverrideResetToDefault(
		FResetToDefaultOverride::Create(
			TAttribute<bool>::CreateStatic(&UE::CharacterEditPipelineTools::Private::CanResetToDefault, RowHandle, ItemState),
			FSimpleDelegate::CreateStatic(&UE::CharacterEditPipelineTools::Private::ResetToDefault, RowHandle, ItemState)));
	// A grouping row remains intact if any descendant is mapped; nested reset semantics stay unchanged.
	if (Property && UE::CharacterEditPipelineTools::Private::AllSourceLeavesMatch(RowHandle, FString(), [this](FName SourcePath)
		{
			return HierarchyDetails->IsPropertyUnmapped(SourcePath);
		}))
	{
		HierarchyDetails->AddUnmappedWarning(InChildRow, Property->GetFName());
	}
}

void FCharacterWardrobeParameterOverridesDetails::PrepareMaterialControls(
	const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties)
{
	TArray<FCharacterMaterialEditParameterDetails::FMaterialParameterProperty> Leaves;
	for (const TSharedPtr<IPropertyHandle>& Handle : VisibleProperties)
	{
		const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
		if (Property && !FCharacterMaterialEditParameterDetails::IsGroupingProperty(Property)
			&& HierarchyDetails->ShouldShowProperty(Property->GetFName()))
		{
			Leaves.Add({Property->GetFName(), Handle});
		}
	}
	// Keep native grouping rows and their parent reset. Wardrobe write-back does not resolve arbitrary
	// nested handles; only emitted bag leaves (including flat dotted names) participate in shared controls.
	ParameterDetails.Prepare(GetMappingConfig(), Leaves);
}

FCharacterMaterialEditParameterDetails::FMakeUVReset FCharacterWardrobeParameterOverridesDetails::MakeUVResetFactory() const
{
	namespace Private = UE::CharacterEditPipelineTools::Private;
	using FMaterialParameterProperty = FCharacterMaterialEditParameterDetails::FMaterialParameterProperty;
	return [WeakItemState = ItemState](const FMaterialParameterProperty& U, const FMaterialParameterProperty& V)
	{
		return FResetToDefaultOverride::Create(
			TAttribute<bool>::CreateLambda([U, V, WeakItemState]()
			{
				return Private::CanResetToDefault(U.Handle, WeakItemState) || Private::CanResetToDefault(V.Handle, WeakItemState);
			}),
			FSimpleDelegate::CreateLambda([U, V, WeakItemState]()
			{
				Private::ResetToDefault(U.Handle, WeakItemState);
				Private::ResetToDefault(V.Handle, WeakItemState);
			}));
	};
}

TSharedRef<IDetailCustomization> FCharacterWardrobeItemStateDetails::MakeInstance()
{
	return MakeShared<FCharacterWardrobeItemStateDetails>();
}

void FCharacterWardrobeItemStateDetails::CustomizeDetails(IDetailLayoutBuilder& InDetailLayout)
{
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	InDetailLayout.GetObjectsBeingCustomized(CustomizedObjects);
	if (CustomizedObjects.IsEmpty())
	{
		return;
	}

	UCharacterWardrobeItemState* ItemState = Cast<UCharacterWardrobeItemState>(CustomizedObjects[0].Get());
	if (!ItemState)
	{
		return;
	}

	const TSharedRef<IPropertyHandle> BagHandle =
		InDetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UCharacterWardrobeItemState, InstanceParameters));
	BagHandle->MarkHiddenByCustomization();

	IDetailCategoryBuilder& ParametersCategory = InDetailLayout.EditCategory(TEXT("Parameters"));
	const TSharedRef<FCharacterWardrobeParameterOverridesDetails> ParameterDetails =
		MakeShared<FCharacterWardrobeParameterOverridesDetails>(
			BagHandle, InDetailLayout.GetPropertyUtilities(), ItemState);
	ParametersCategory.HeaderContent(ParameterDetails->CreateViewOptionsWidget(InDetailLayout.GetPropertyUtilities()));
	ParametersCategory.AddCustomBuilder(ParameterDetails);
}

#undef LOCTEXT_NAMESPACE
