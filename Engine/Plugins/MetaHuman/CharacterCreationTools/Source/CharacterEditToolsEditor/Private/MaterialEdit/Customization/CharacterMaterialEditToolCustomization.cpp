// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditToolCustomization.h"

// Core
#include "Containers/Map.h"
#include "Templates/UnrealTemplate.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"

// CoreUObject
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

// PropertyEditor
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"

// StructUtilsEditor
#include "InstancedStructDetails.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"

// UnrealEd
#include "ObjectEditorUtils.h"

// CharacterEditToolsEditor
#include "MaterialEdit/Customization/CharacterMaterialEditHierarchyDetails.h"
#include "MaterialEdit/Customization/CharacterMaterialEditLeafStructRows.h"
#include "MaterialEdit/Customization/CharacterMaterialEditParameterDetails.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditToolCustomization"

namespace 
{
	/** Expands grouping structs for shared config-driven controls, retaining the tool's hierarchy and edit policy. */
	class FUVColorPickerStructDetails : public FInstancedStructDataDetails
	{
	public:
		FUVColorPickerStructDetails(
			TSharedPtr<IPropertyHandle> InStructProperty,
			TNotNull<const UCharacterMaterialEditConfig*> InConfig)
			: FInstancedStructDataDetails{ InStructProperty }
			, Config(&*InConfig)
			, HierarchyDetails(MakeShared<FCharacterMaterialHierarchyDetails>())
		{
		}

		TSharedRef<SWidget> CreateViewOptionsWidget(TWeakPtr<IPropertyUtilities> PropertyUtilities)
		{
			const TWeakPtr<FUVColorPickerStructDetails> WeakThis = SharedThis(this);
			return HierarchyDetails->CreateViewOptionsWidget(
				[WeakThis]() -> const UPropertyBagHierarchyRoot*
				{
					const TSharedPtr<FUVColorPickerStructDetails> Details = WeakThis.Pin();
					return Details ? Details->GetHierarchyRoot() : nullptr;
				},
				FSimpleDelegate::CreateSPLambda(this, [this]()
				{
					bLayoutRefreshRequested = true;
				}), PropertyUtilities);
		}

		//~Begin FInstancedStructDataDetails interface
		virtual void Tick(float DeltaTime) override
		{
			FInstancedStructDataDetails::Tick(DeltaTime);
			const uint32 LayoutHash = CalculateLayoutHash();
			if (bLayoutRefreshRequested || LayoutHash != LastLayoutHash)
			{
				bLayoutRefreshRequested = false;
				LastLayoutHash = LayoutHash;
				OnRegenerateChildren.ExecuteIfBound();
			}
		}

		virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override
		{
			const TSharedPtr<IPropertyHandle> Handle = ChildRow.GetPropertyHandle();
			const FProperty* Property = Handle.IsValid() ? Handle->GetProperty() : nullptr;
			if (!Property)
			{
				return;
			}

			// The leaf's dot-path (a flat name for a property bag) drives the data-authored matching below.
			const FName LeafPath(*MakeLeafPath(Property));
			HierarchyDetails->AddUnmappedWarning(ChildRow, LeafPath);

			ParameterDetails.CustomizeRow(ChildRow, LeafPath);
		}
		//~End FInstancedStructDataDetails interface

	protected:
		//~Begin FInstancedStructDataDetails interface
		virtual void AddChildRows(IDetailChildrenBuilder& ChildBuilder, const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties) override
		{
			bLayoutRefreshRequested = false;
			CategoryGroups.Reset();
			PathStack.Reset();
			RefreshMappings();
			TArray<TSharedPtr<IPropertyHandle>> FilteredProperties = ChildProperties;
			FilteredProperties.RemoveAll([this](const TSharedPtr<IPropertyHandle>& Handle)
			{
				return !HasVisibleLeaf(Handle);
			});

			const UPropertyBagHierarchyRoot* Root = GetHierarchyRoot();
			LastLayoutHash = CalculateLayoutHash();
			TArray<TSharedPtr<IPropertyHandle>> VisibleProperties;
			TGuardValue<bool> HierarchyGuard(bUsesHierarchy,
				HierarchyDetails->GetVisibleProperties(Root, FilteredProperties, VisibleProperties));
			if (!bUsesHierarchy)
			{
				VisibleProperties = FilteredProperties;
			}
			HierarchyDetails->UpdatePropertyCounts(ChildProperties, VisibleProperties, /*bFilterNestedProperties*/ true);
			PrepareMaterialControls(VisibleProperties);

			if (bUsesHierarchy)
			{
				HierarchyDetails->AddRows(ChildBuilder, Root, FilteredProperties,
					[this, &ChildBuilder](TSharedPtr<IPropertyHandle> ChildHandle, IDetailGroup* Group)
					{
						AddChildRow(ChildBuilder, ChildHandle, Group);
					},
					[this](TSharedPtr<IPropertyHandle> ChildHandle)
					{
						return HasVisibleLeaf(ChildHandle);
					});
			}
			else
			{
				// The base builder also creates category groups before calling AddChildRow.
				VisibleProperties.RemoveAll([this](const TSharedPtr<IPropertyHandle>& Handle)
				{
					return !HasVisibleLeaf(Handle);
				});
				FInstancedStructDataDetails::AddChildRows(ChildBuilder, VisibleProperties);
			}

			// Widgets retain the handles and texture; no detail row pointers survive generation.
			ParameterDetails.Reset();
		}

		virtual void AddChildRow(IDetailChildrenBuilder& ChildBuilder, TSharedPtr<IPropertyHandle> ChildHandle, IDetailGroup* PropertyGroup) override
		{
			const FProperty* ChildProperty = ChildHandle.IsValid() && ChildHandle->IsValidHandle() ? ChildHandle->GetProperty() : nullptr;
			if (!ChildProperty || !HasVisibleLeaf(ChildHandle))
			{
				return;
			}

			const FStructProperty* ChildStructProperty = CastField<FStructProperty>(ChildProperty);
			if (ChildStructProperty && FCharacterMaterialEditLeafStructRowRegistry::Get().Find(ChildStructProperty->Struct))
			{
				IDetailGroup* StateParentGroup = PropertyGroup;
				if (!bUsesHierarchy && !StateParentGroup)
				{
					const FName CategoryName = FObjectEditorUtils::GetCategoryFName(ChildProperty);
					if (!CategoryName.IsNone())
					{
						IDetailGroup*& CategoryGroup = CategoryGroups.FindOrAdd(CategoryName);
						if (!CategoryGroup)
						{
							const bool bStartExpanded = true;
							CategoryGroup = &ChildBuilder.AddGroup(CategoryName, FObjectEditorUtils::GetCategoryText(ChildProperty), bStartExpanded);
						}
						StateParentGroup = CategoryGroup;
					}
				}

				if (ParameterDetails.AddLeafStructRows(ChildBuilder, StateParentGroup,
					ChildHandle.ToSharedRef(), FName(*MakeLeafPath(ChildProperty))))
				{
					return;
				}
			}

			if (ChildStructProperty && FCharacterMaterialEditParameterDetails::IsGroupingProperty(ChildProperty))
			{
				// Render the grouping struct as an expandable group and recurse, so its leaf rows still pass
				// through OnChildRowAdded (the default AddProperty path would hide them inside a nested block).
				IDetailGroup& Group = PropertyGroup
					? PropertyGroup->AddGroup(ChildStructProperty->GetFName(), ChildHandle->GetPropertyDisplayName(), /*bStartExpanded*/ true)
					: ChildBuilder.AddGroup(ChildStructProperty->GetFName(), ChildHandle->GetPropertyDisplayName(), /*bStartExpanded*/ true);

				// Track the descent so leaf rows can resolve their full dot-path (e.g. "Iris.MaskType").
				PathStack.Push(ChildStructProperty->GetFName());
				uint32 NumChildren = 0;
				ChildHandle->GetNumChildren(NumChildren);
				for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
				{
					if (const TSharedPtr<IPropertyHandle> GrandChildHandle = ChildHandle->GetChildHandle(ChildIndex))
					{
						AddChildRow(ChildBuilder, GrandChildHandle, &Group);
					}
				}
				PathStack.Pop();
				return;
			}

			// Category grouping for top-level non-struct properties, mirroring the default details panel's
			// category sections. Properties already inside a struct group skip this — they're already nested.
			if (!bUsesHierarchy && !PropertyGroup && ChildHandle.IsValid())
			{
				if (const FProperty* Property = ChildHandle->GetProperty())
				{
					const FName CategoryName = FObjectEditorUtils::GetCategoryFName(Property);
					if (!CategoryName.IsNone())
					{
						IDetailGroup*& Group = CategoryGroups.FindOrAdd(CategoryName);
						if (!Group)
						{
							Group = &ChildBuilder.AddGroup(CategoryName, FObjectEditorUtils::GetCategoryText(Property), /*bStartExpanded*/ true);
						}
						FInstancedStructDataDetails::AddChildRow(ChildBuilder, ChildHandle, Group);
						return;
					}
				}
			}

			FInstancedStructDataDetails::AddChildRow(ChildBuilder, ChildHandle, PropertyGroup);
		}
		//~End FInstancedStructDataDetails interface

	private:
		const UPropertyBagHierarchyRoot* GetHierarchyRoot() const
		{
			return Config.IsValid() ? Cast<UPropertyBagHierarchyRoot>(Config->PropertyHierarchy) : nullptr;
		}

		uint32 CalculateLayoutHash() const
		{
			return HashCombineFast(GetTypeHash(Config.Get()),
				FCharacterMaterialHierarchyDetails::CalculateHierarchyHash(GetHierarchyRoot()));
		}

		// Check compound contents before allocating any ancestor groups.
		bool HasVisibleLeaf(const TSharedPtr<IPropertyHandle>& Handle)
		{
			const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
			if (!Property || ParameterDetails.IsMerged(FName(*MakeLeafPath(Property))))
			{
				return false;
			}

			const FStructProperty* GroupingStructProperty = CastField<FStructProperty>(Property);
			if (!FCharacterMaterialEditParameterDetails::IsGroupingProperty(Property))
			{
				return HierarchyDetails->ShouldShowProperty(FName(*MakeLeafPath(Property)));
			}

			PathStack.Push(GroupingStructProperty->GetFName());
			uint32 NumChildren = 0;
			Handle->GetNumChildren(NumChildren);
			bool bHasVisibleLeaf = false;
			for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
			{
				if (HasVisibleLeaf(Handle->GetChildHandle(ChildIndex)))
				{
					bHasVisibleLeaf = true;
					break;
				}
			}
			PathStack.Pop();
			return bHasVisibleLeaf;
		}

		void RefreshMappings()
		{
			ParameterDetails.Reset();
			HierarchyDetails->ResetMappingConfig();
			if (Config.IsValid())
			{
				HierarchyDetails->UpdateMappingConfig(Config.Get());
			}
		}

		void PrepareMaterialControls(const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties)
		{
			TArray<FCharacterMaterialEditParameterDetails::FMaterialParameterProperty> Leaves;
			FCharacterMaterialEditParameterDetails::CollectVisibleParameterProperties(VisibleProperties, Leaves, [this](FName Path)
			{
				return HierarchyDetails->ShouldShowProperty(Path);
			});
			ParameterDetails.Prepare(Config.Get(), Leaves);
		}

		/** Builds the leaf's dot-separated path from the recursion stack (ancestor structs + leaf name). */
		FString MakeLeafPath(const FProperty* InLeafProperty) const
		{
			FString Path;
			for (const FName& Segment : PathStack)
			{
				Path += Segment.ToString();
				Path += TEXT(".");
			}
			Path += InLeafProperty->GetName();
			return Path;
		}

		TWeakObjectPtr<const UCharacterMaterialEditConfig> Config;
		TSharedRef<FCharacterMaterialHierarchyDetails> HierarchyDetails;
		uint32 LastLayoutHash = 0;
		bool bUsesHierarchy = false;
		bool bLayoutRefreshRequested = false;

		FCharacterMaterialEditParameterDetails ParameterDetails;

		/** Ancestor struct names for the row currently being added; maintained by AddChildRow, read by MakeLeafPath. */
		TArray<FName> PathStack;

		/** Category groups created for top-level properties, keyed by UPROPERTY Category name. */
		TMap<FName, IDetailGroup*> CategoryGroups;
	};

	/** Reads the UCharacterMaterialEditConfig referenced by InObject, found generically by property type. */
	static const UCharacterMaterialEditConfig* FindMaterialEditConfig(TNotNull<const UObject*> InObject)
	{
		for (TFieldIterator<FObjectPropertyBase> PropertyIt(InObject->GetClass()); PropertyIt; ++PropertyIt)
		{
			if (PropertyIt->PropertyClass && PropertyIt->PropertyClass->IsChildOf(UCharacterMaterialEditConfig::StaticClass()))
			{
				return Cast<UCharacterMaterialEditConfig>(PropertyIt->GetObjectPropertyValue_InContainer(InObject));
			}
		}

		return nullptr;
	}

	/** Finds the (single) FInstancedStruct property on InClass, or null if there is none. */
	static FStructProperty* FindInstancedStructProperty(TNotNull<const UClass*> InClass)
	{
		for (TFieldIterator<FStructProperty> PropertyIt(InClass); PropertyIt; ++PropertyIt)
		{
			if (PropertyIt->Struct == FInstancedStruct::StaticStruct())
			{
				return *PropertyIt;
			}
		}

		return nullptr;
	}
}

TSharedRef<IDetailCustomization> FCharacterMaterialEditToolCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditToolCustomization>();
}

void FCharacterMaterialEditToolCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	if (Objects.IsEmpty() || !Objects[0].IsValid())
	{
		return;
	}

	const UObject* PropertySet = Objects[0].Get();

	// The config (which UV mapping pairs which properties and supplies the swatch) is carried on the property
	// set and found generically by type — the same reflection trick used to locate the edited struct below.
	const UCharacterMaterialEditConfig* Config = ::FindMaterialEditConfig(PropertySet);
	if (!IsValid(Config))
	{
		return;
	}

	FStructProperty* StateProperty = ::FindInstancedStructProperty(PropertySet->GetClass());
	if (!StateProperty)
	{
		return;
	}

	const TSharedRef<IPropertyHandle> StateHandle = DetailBuilder.GetProperty(StateProperty->GetFName());
	if (!StateHandle->IsValidHandle())
	{
		return;
	}

	// Replace the default inlined rendering of the instanced struct with our node builder. The builder
	// follows the config hierarchy when available, otherwise groups by Category metadata, and adds
	// UV color pickers / texture selectors when the config supplies mappings for them.
	StateHandle->MarkHiddenByCustomization();

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(FObjectEditorUtils::GetCategoryFName(StateProperty));
	const TSharedRef<FUVColorPickerStructDetails> StructDetails =
		MakeShared<FUVColorPickerStructDetails>(StateHandle, Config);
	Category.HeaderContent(StructDetails->CreateViewOptionsWidget(DetailBuilder.GetPropertyUtilities()));
	Category.AddCustomBuilder(StructDetails);
}

#undef LOCTEXT_NAMESPACE
