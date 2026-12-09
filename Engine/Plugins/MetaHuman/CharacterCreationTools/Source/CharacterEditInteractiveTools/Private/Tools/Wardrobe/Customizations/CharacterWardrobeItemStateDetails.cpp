// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Wardrobe/Customizations/CharacterWardrobeItemStateDetails.h"

#include "Tools/Wardrobe/CharacterWardrobeItemState.h"

#include "StructUtils/PropertyBag.h"

#include "MaterialEdit/Customization/CharacterMaterialEditHierarchyDetails.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"

#include "Algo/Reverse.h"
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

	/** Builds the property-bag source path from the owning bag field through nested struct properties. */
	static FName GetSourcePath(const TSharedPtr<IPropertyHandle>& Handle)
	{
		TArray<const FProperty*> Properties;
		for (TSharedPtr<IPropertyHandle> CurrentHandle = Handle; CurrentHandle.IsValid(); CurrentHandle = CurrentHandle->GetParentHandle())
		{
			if (const FProperty* Property = CurrentHandle->GetProperty())
			{
				Properties.Add(Property);
			}
		}
		Algo::Reverse(Properties);

		FName Path = NAME_None;
		bool bFoundBagProperty = false;
		for (const FProperty* Property : Properties)
		{
			if (!bFoundBagProperty)
			{
				bFoundBagProperty = Cast<UPropertyBag>(Property->GetOwnerStruct()) != nullptr;
			}
			if (bFoundBagProperty)
			{
				Path = FCharacterMaterialEditParameterDetails::MakePath(Path, Property);
			}
		}
		return Path;
	}

	/** Returns whether a nested grouping struct contains any visible, non-merged source leaves. */
	static bool HasVisibleDisplayLeaves(
		const TSharedPtr<IPropertyHandle>& Handle,
		const FCharacterMaterialEditParameterDetails& ParameterDetails,
		const FCharacterMaterialHierarchyDetails& HierarchyDetails)
	{
		const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
		if (!Property)
		{
			return false;
		}

		if (FCharacterMaterialEditParameterDetails::IsGroupingProperty(Property))
		{
			uint32 NumChildren = 0;
			Handle->GetNumChildren(NumChildren);
			for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
			{
				const bool bHasVisibleChild = HasVisibleDisplayLeaves(
					Handle->GetChildHandle(ChildIndex), ParameterDetails, HierarchyDetails);
				if (bHasVisibleChild)
				{
					return true;
				}
			}
			return false;
		}

		const FName Path = GetSourcePath(Handle);
		return HierarchyDetails.ShouldShowProperty(Path) && !ParameterDetails.IsMerged(Path);
	}

	/** Matches custom textures by name; other array entries retain index-based defaults. */
	static int32 FindDefaultArrayIndex(
		FScriptArrayHelper& DefaultArray,
		const FArrayProperty* ArrayProperty,
		const TSharedPtr<IPropertyHandle>& ArrayElementHandle,
		int32 FallbackIndex)
	{
		const TSharedPtr<IPropertyHandle> TextureNameHandle = ArrayElementHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditCustomTexture, TextureName));
		FName TextureName = NAME_None;
		const bool bHasTextureName = TextureNameHandle.IsValid()
			&& TextureNameHandle->GetValue(TextureName) == FPropertyAccess::Success
			&& !TextureName.IsNone();
		if (!bHasTextureName)
		{
			return FallbackIndex;
		}

		const FStructProperty* ElementStruct = CastField<FStructProperty>(ArrayProperty->Inner);
		if (!ElementStruct || ElementStruct->Struct != FCharacterMaterialEditCustomTexture::StaticStruct())
		{
			return FallbackIndex;
		}

		const FNameProperty* DefaultTextureName = FindFProperty<FNameProperty>(
			ElementStruct->Struct, GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditCustomTexture, TextureName));
		if (!DefaultTextureName)
		{
			return FallbackIndex;
		}

		for (int32 Index = 0; Index < DefaultArray.Num(); ++Index)
		{
			const void* ElementValue = DefaultArray.GetRawPtr(Index);
			const FName DefaultTextureNameValue = DefaultTextureName->GetPropertyValue(
				DefaultTextureName->ContainerPtrToValuePtr<void>(ElementValue));
			if (DefaultTextureNameValue == TextureName)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	/** Resolves an assembly default by walking from the property handle to its owning bag field. */
	static TOptional<FString> GetDefaultValueAsString(
		const TSharedPtr<IPropertyHandle>& InRowHandle,
		const TWeakObjectPtr<UCharacterWardrobeItemState>& InItemState)
	{
		TOptional<FString> Value;
		const UCharacterWardrobeItemState* ItemState = InItemState.Get();
		if (!ItemState || !InRowHandle.IsValid() || !InRowHandle->IsValidHandle())
		{
			return Value;
		}

		TArray<TSharedPtr<IPropertyHandle>> HandlePath;
		for (TSharedPtr<IPropertyHandle> CurrentHandle = InRowHandle; CurrentHandle.IsValid(); CurrentHandle = CurrentHandle->GetParentHandle())
		{
			HandlePath.Add(CurrentHandle);
		}
		Algo::Reverse(HandlePath);

		const FInstancedPropertyBag& DefaultValues = ItemState->DefaultValues;
		int32 RootIndex = INDEX_NONE;
		const FPropertyBagPropertyDesc* RootDesc = nullptr;
		for (int32 Index = 0; Index < HandlePath.Num(); ++Index)
		{
			const FProperty* Property = HandlePath[Index].IsValid() ? HandlePath[Index]->GetProperty() : nullptr;
			if (!Property || !Cast<UPropertyBag>(Property->GetOwnerStruct()))
			{
				continue;
			}
			const FPropertyBagPropertyDesc* Desc = DefaultValues.FindPropertyDescByName(Property->GetFName());
			const bool bMatchesRootProperty = Desc && Desc->CachedProperty && Desc->CachedProperty->SameType(Property);
			if (bMatchesRootProperty)
			{
				RootIndex = Index;
				RootDesc = Desc;
				break;
			}
		}
		if (RootIndex == INDEX_NONE || !RootDesc || !RootDesc->CachedProperty)
		{
			return Value;
		}

		const FProperty* DefaultProperty = RootDesc->CachedProperty;
		const void* DefaultMemory = DefaultValues.GetValue().GetMemory();
		if (!DefaultMemory)
		{
			return Value;
		}
		const void* DefaultValue = DefaultProperty->ContainerPtrToValuePtr<void>(DefaultMemory);
		for (int32 Index = RootIndex + 1; Index < HandlePath.Num(); ++Index)
		{
			const TSharedPtr<IPropertyHandle>& CurrentHandle = HandlePath[Index];
			if (!CurrentHandle.IsValid() || !CurrentHandle->IsValidHandle())
			{
				return Value;
			}

			const int32 ArrayIndex = CurrentHandle->GetIndexInArray();
			if (ArrayIndex != INDEX_NONE)
			{
				const FArrayProperty* ArrayProperty = Index > 0
					? CastField<FArrayProperty>(HandlePath[Index - 1]->GetProperty())
					: nullptr;
				if (!ArrayProperty || !DefaultValue)
				{
					return Value;
				}
				FScriptArrayHelper DefaultArray(ArrayProperty, DefaultValue);
				const int32 DefaultIndex = FindDefaultArrayIndex(DefaultArray, ArrayProperty, CurrentHandle, ArrayIndex);
				if (!DefaultArray.IsValidIndex(DefaultIndex))
				{
					return Value;
				}
				DefaultValue = DefaultArray.GetRawPtr(DefaultIndex);
				DefaultProperty = ArrayProperty->Inner;
			}
			else
			{
				DefaultProperty = CurrentHandle->GetProperty();
				if (!DefaultProperty || !DefaultValue)
				{
					return Value;
				}
				DefaultValue = DefaultProperty->ContainerPtrToValuePtr<void>(DefaultValue);
			}
		}

		const FProperty* RowProperty = InRowHandle->GetProperty();
		const bool bHasCompatibleDefault = RowProperty && DefaultProperty && DefaultProperty->SameType(RowProperty) && DefaultValue;
		if (!bHasCompatibleDefault)
		{
			return Value;
		}

		FString DefaultText;
		DefaultProperty->ExportTextItem_Direct(DefaultText, DefaultValue, nullptr, nullptr, PPF_None);
		return DefaultText;
	}

	/** Drives the row's reset affordance: shown only while the value differs from its assembly default. */
	static bool CanResetToDefault(
		TSharedPtr<IPropertyHandle> InRowHandle,
		TWeakObjectPtr<UCharacterWardrobeItemState> InItemState)
	{
		const TOptional<FString> DefaultValue = GetDefaultValueAsString(InRowHandle, InItemState);
		if (!DefaultValue.IsSet() || !InRowHandle.IsValid())
		{
			return false;
		}

		FString CurrentValue;
		return InRowHandle->GetValueAsFormattedString(CurrentValue) == FPropertyAccess::Success
			&& DefaultValue.GetValue() != CurrentValue;
	}

	/** Writes the item's assembly default back through the property handle. */
	static void ResetToDefault(
		TSharedPtr<IPropertyHandle> InRowHandle,
		TWeakObjectPtr<UCharacterWardrobeItemState> InItemState)
	{
		const TOptional<FString> DefaultValue = GetDefaultValueAsString(InRowHandle, InItemState);
		if (DefaultValue.IsSet() && InRowHandle.IsValid())
		{
			// The override remains explicit, but now holds the assembly value; clearing it would leave it unset until
			// assembly.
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
	const bool bFilterNestedProperties = true;
	HierarchyDetails->UpdatePropertyCounts(ChildProperties, VisibleProperties, bFilterNestedProperties);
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
				return UE::CharacterEditPipelineTools::Private::HasVisibleDisplayLeaves(Handle, ParameterDetails, *HierarchyDetails);
			});
	}
	else
	{
		VisibleProperties.RemoveAll([this](const TSharedPtr<IPropertyHandle>& Handle)
		{
			return !UE::CharacterEditPipelineTools::Private::HasVisibleDisplayLeaves(Handle, ParameterDetails, *HierarchyDetails);
		});
		// Match the fixed-layout bag's no-hierarchy fallback, after excluding merged channels.
		FInstancedStructDataDetails::AddChildRows(ChildBuilder, VisibleProperties);
	}

	ParameterDetails.Reset();
}

void FCharacterWardrobeParameterOverridesDetails::AddChildRow(
	IDetailChildrenBuilder& ChildBuilder, TSharedPtr<IPropertyHandle> ChildHandle, IDetailGroup* PropertyGroup)
{
	if (!ChildHandle.IsValid() || !ChildHandle->IsValidHandle())
	{
		return;
	}

	const FProperty* Property = ChildHandle->GetProperty();
	if (!Property)
	{
		return;
	}

	const FName Path = UE::CharacterEditPipelineTools::Private::GetSourcePath(ChildHandle);
	const bool bIsGroupingProperty = FCharacterMaterialEditParameterDetails::IsGroupingProperty(Property);
	const bool bShouldDisplayLeaf = !bIsGroupingProperty
		&& HierarchyDetails->ShouldShowProperty(Path) && !ParameterDetails.IsMerged(Path);
	if (!bIsGroupingProperty && !bShouldDisplayLeaf)
	{
		return;
	}

	const bool bAddedLeafStructRows = ParameterDetails.AddLeafStructRows(
		ChildBuilder, PropertyGroup, ChildHandle.ToSharedRef(), Path, MakePropertyResetFactory());
	if (bAddedLeafStructRows)
	{
		return;
	}

	if (bIsGroupingProperty)
	{
		uint32 NumChildren = 0;
		ChildHandle->GetNumChildren(NumChildren);
		if (NumChildren > 0)
		{
			const bool bHasVisibleLeaves = UE::CharacterEditPipelineTools::Private::HasVisibleDisplayLeaves(
				ChildHandle, ParameterDetails, *HierarchyDetails);
			if (!bHasVisibleLeaves)
			{
				return;
			}

			const bool bStartExpanded = true;
			IDetailGroup& NestedGroup = PropertyGroup
				? PropertyGroup->AddGroup(Path, ChildHandle->GetPropertyDisplayName(), bStartExpanded)
				: ChildBuilder.AddGroup(Path, ChildHandle->GetPropertyDisplayName(), bStartExpanded);
			IDetailPropertyRow& GroupHeaderRow = NestedGroup.HeaderProperty(ChildHandle.ToSharedRef());
			GroupHeaderRow.OverrideResetToDefault(MakePropertyResetFactory()(ChildHandle.ToSharedRef()));
			const bool bShowGroupingChildren = false;
			GroupHeaderRow.CustomWidget(bShowGroupingChildren)
				.NameContent()
				[
					ChildHandle->CreatePropertyNameWidget()
				];
			for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
			{
				AddChildRow(ChildBuilder, ChildHandle->GetChildHandle(ChildIndex), &NestedGroup);
			}
			return;
		}
	}

	if (!HierarchyDetails->ShouldShowProperty(Path) || ParameterDetails.IsMerged(Path))
	{
		return;
	}

	FInstancedStructDataDetails::AddChildRow(ChildBuilder, ChildHandle, PropertyGroup);
}

void FCharacterWardrobeParameterOverridesDetails::OnChildRowAdded(IDetailPropertyRow& InChildRow)
{
	const TSharedPtr<IPropertyHandle> RowHandle = InChildRow.GetPropertyHandle();
	if (!RowHandle.IsValid())
	{
		return;
	}

	const FProperty* Property = RowHandle->GetProperty();
	const FName Path = UE::CharacterEditPipelineTools::Private::GetSourcePath(RowHandle);
	const FName PairedPath = ParameterDetails.GetPairedPath(Path);
	const bool bCustomizedUVRow = !PairedPath.IsNone()
		&& ParameterDetails.CustomizeRow(InChildRow, Path, MakeUVResetFactory(), /*bClampUVToUIRange*/ true);
	if (bCustomizedUVRow)
	{
		HierarchyDetails->AddUnmappedWarning(InChildRow, Path, PairedPath);
		return;
	}

	// Incomplete, filtered, ambiguous, or missing-texture pairs remain ordinary editable rows.
	// Preplanning ensures each emitted row receives exactly one reset override.
	InChildRow.OverrideResetToDefault(
		FResetToDefaultOverride::Create(
			TAttribute<bool>::CreateStatic(&UE::CharacterEditPipelineTools::Private::CanResetToDefault, RowHandle, ItemState),
			FSimpleDelegate::CreateStatic(&UE::CharacterEditPipelineTools::Private::ResetToDefault, RowHandle, ItemState)));
	if (Property && !FCharacterMaterialEditParameterDetails::IsGroupingProperty(Property)
		&& HierarchyDetails->IsPropertyUnmapped(Path))
	{
		HierarchyDetails->AddUnmappedWarning(InChildRow, Path);
	}
}

void FCharacterWardrobeParameterOverridesDetails::PrepareMaterialControls(
	const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties)
{
	TArray<FCharacterMaterialEditParameterDetails::FMaterialParameterProperty> Leaves;
	FCharacterMaterialEditParameterDetails::CollectVisibleParameterProperties(
		VisibleProperties, Leaves,
		[this](FName Path)
		{
			return HierarchyDetails->ShouldShowProperty(Path);
		});
	ParameterDetails.Prepare(GetMappingConfig(), Leaves);
}

FCharacterMaterialEditParameterDetails::FMakePropertyReset FCharacterWardrobeParameterOverridesDetails::MakePropertyResetFactory() const
{
	namespace Private = UE::CharacterEditPipelineTools::Private;
	return [WeakItemState = ItemState](const TSharedRef<IPropertyHandle>& Handle)
	{
		const TSharedPtr<IPropertyHandle> SharedHandle = Handle;
		return FResetToDefaultOverride::Create(
			TAttribute<bool>::CreateLambda([SharedHandle, WeakItemState]()
			{
				return Private::CanResetToDefault(SharedHandle, WeakItemState);
			}),
			FSimpleDelegate::CreateLambda([SharedHandle, WeakItemState]()
			{
				Private::ResetToDefault(SharedHandle, WeakItemState);
			}));
	};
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
