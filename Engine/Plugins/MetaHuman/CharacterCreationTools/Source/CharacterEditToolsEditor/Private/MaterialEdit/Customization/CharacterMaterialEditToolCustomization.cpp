// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEdit/Customization/CharacterMaterialEditToolCustomization.h"

// Core
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/Function.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"

// CoreUObject
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

// Engine
#include "Engine/Texture2D.h"

// SlateCore
#include "Styling/AppStyle.h"

// Slate
#include "Widgets/Text/STextBlock.h"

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
#include "MaterialEdit/Widgets/STextureSelectionComboBox.h"
#include "MaterialEdit/Widgets/SUVColorPicker.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditToolCustomization"

namespace 
{
	/**
	 * Reads a scalar property handle as a float, accepting either a float- or double-backed property. A
	 * property bag's "Real" property is an FDoubleProperty, so the float overload alone would fail (returning 0
	 * and leaving the picker stuck); fall back to the double overload.
	 */
	static float ReadScalarHandle(const TSharedPtr<IPropertyHandle>& InHandle)
	{
		if (!InHandle.IsValid())
		{
			return 0.0f;
		}

		float FloatValue = 0.0f;
		if (InHandle->GetValue(FloatValue) == FPropertyAccess::Success)
		{
			return FloatValue;
		}

		double DoubleValue = 0.0;
		if (InHandle->GetValue(DoubleValue) == FPropertyAccess::Success)
		{
			return static_cast<float>(DoubleValue);
		}

		return 0.0f;
	}

	/** Writes a float onto a scalar property handle, accepting either a float- or double-backed property. */
	static void WriteScalarHandle(const TSharedPtr<IPropertyHandle>& InHandle, float InValue, EPropertyValueSetFlags::Type InFlags)
	{
		if (!InHandle.IsValid())
		{
			return;
		}

		if (InHandle->SetValue(InValue, InFlags) == FPropertyAccess::Success)
		{
			return;
		}

		InHandle->SetValue(static_cast<double>(InValue), InFlags);
	}

	/**
	 * Node builder that renders an FInstancedStruct's inner rows and, for each UV mapping the config
	 * declares, replaces eligible visible scalar (U/V) pairs with a single SUVColorPicker. Merged V
	 * channels are excluded before hierarchy groups are created.
	 *
	 * The config drives the pairing: each FCharacterMaterialEditUVMapping names its two channel leaves by path
	 * (PropertyU/PropertyV), and this builder preplans visible pairs by matching each leaf's dot-path against those
	 * names (keyed by the mapping's index). Texture-selection leaves are matched the same way, against a
	 * mapping's PropertyName. The builder reads no leaf metadata at all — pairing is entirely config-driven.
	 * The config also supplies the swatch texture and the localizable Label per control. Nested grouping
	 * structs are expanded into IDetailGroups so leaves nested inside them still reach OnChildRowAdded.
	 *
	 * Pure UI: it edits the two float properties through their handles, so the tool's normal Preview/Commit
	 * pipeline drives the material — interactive edits during a drag, a finished edit on release.
	 */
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

			// A texture-selection leaf is rendered as a thumbnail combo box instead of the default enum
			// dropdown. It is identified by being named in a texture-selection mapping (matched by leaf path).
			const FCharacterMaterialEditTextureSelectionMapping* const* TextureSelectionMapping = TextureSelectionMappings.FindByPredicate(
				[&LeafPath](const FCharacterMaterialEditTextureSelectionMapping* InMapping)
				{
					return InMapping && InMapping->PropertyName == LeafPath;
				});
			if (TextureSelectionMapping)
			{
				BuildTextureSelectionRow(ChildRow, Handle, Property, **TextureSelectionMapping);
				return;
			}

			const int32 MappingIndex = FindUVMappingIndex(LeafPath);
			if (const FColorPickerPair* Pair = ColorPickerPairs.Find(MappingIndex);
				Pair && UVMappings[MappingIndex]->PropertyU == LeafPath)
			{
				BuildPicker(ChildRow, MappingIndex, *Pair);
			}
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
			PrepareColorPickerPairs(VisibleProperties);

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
			ColorPickerPairs.Reset();
			MergedVPaths.Reset();
		}

		virtual void AddChildRow(IDetailChildrenBuilder& ChildBuilder, TSharedPtr<IPropertyHandle> ChildHandle, IDetailGroup* PropertyGroup) override
		{
			const FProperty* ChildProperty = ChildHandle.IsValid() && ChildHandle->IsValidHandle() ? ChildHandle->GetProperty() : nullptr;
			if (!ChildProperty || !HasVisibleLeaf(ChildHandle))
			{
				return;
			}

			const FStructProperty* ChildStructProperty = CastField<FStructProperty>(ChildProperty);
			if (ChildStructProperty && !UCharacterMaterialEditConfig::IsLeafValueStruct(ChildStructProperty->Struct))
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
			if (!Property || MergedVPaths.Contains(FName(*MakeLeafPath(Property))))
			{
				return false;
			}

			const FStructProperty* GroupingStructProperty = CastField<FStructProperty>(Property);
			if (!GroupingStructProperty || UCharacterMaterialEditConfig::IsLeafValueStruct(GroupingStructProperty->Struct))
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
			HierarchyDetails->ResetMappingConfig();
			// Config edits can reallocate mapping arrays between details rebuilds.
			UVMappings.Reset();
			TextureSelectionMappings.Reset();
			if (!Config.IsValid())
			{
				return;
			}

			HierarchyDetails->UpdateMappingConfig(Config.Get());
			for (UCharacterMaterialEditMapping* Mapping : Config->Mappings)
			{
				if (const UCharacterMaterialEditUVMappings* UVGroup = Cast<UCharacterMaterialEditUVMappings>(Mapping))
				{
					for (const FCharacterMaterialEditUVMapping& Entry : UVGroup->Mappings)
					{
						UVMappings.Add(&Entry);
					}
				}
				else if (const UCharacterMaterialEditTextureSelectionMappings* TextureSelectionGroup = Cast<UCharacterMaterialEditTextureSelectionMappings>(Mapping))
				{
					for (const FCharacterMaterialEditTextureSelectionMapping& Entry : TextureSelectionGroup->Mappings)
					{
						TextureSelectionMappings.Add(&Entry);
					}
				}
			}
		}

		int32 FindUVMappingIndex(FName LeafPath) const
		{
			return UVMappings.IndexOfByPredicate(
				[LeafPath](const FCharacterMaterialEditUVMapping* InMapping)
				{
					return InMapping && (InMapping->PropertyU == LeafPath || InMapping->PropertyV == LeafPath);
				});
		}

		/** Handles and texture are retained until widgets take ownership; no detail row is retained. */
		struct FColorPickerPair
		{
			TSharedPtr<IPropertyHandle> UHandle;
			TSharedPtr<IPropertyHandle> VHandle;
			TStrongObjectPtr<UTexture2D> Texture;
			bool bAmbiguous = false;
		};

		void PrepareColorPickerPairs(const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties)
		{
			ColorPickerPairs.Reset();
			MergedVPaths.Reset();
			TFunction<void(const TSharedPtr<IPropertyHandle>&)> Visit;
			Visit = [this, &Visit](const TSharedPtr<IPropertyHandle>& Handle)
			{
				const FProperty* Property = Handle.IsValid() && Handle->IsValidHandle() ? Handle->GetProperty() : nullptr;
				if (!Property)
				{
					return;
				}

				// Mirror AddChildRow's grouping-struct descent, including its dot-path matching.
				const FStructProperty* GroupingStructProperty = CastField<FStructProperty>(Property);
				if (GroupingStructProperty && !UCharacterMaterialEditConfig::IsLeafValueStruct(GroupingStructProperty->Struct))
				{
					PathStack.Push(GroupingStructProperty->GetFName());
					uint32 NumChildren = 0;
					Handle->GetNumChildren(NumChildren);
					for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
					{
						Visit(Handle->GetChildHandle(ChildIndex));
					}
					PathStack.Pop();
					return;
				}

				const FName LeafPath(*MakeLeafPath(Property));
				if (!HierarchyDetails->ShouldShowProperty(LeafPath))
				{
					return;
				}
				// Texture-selection mappings claim their leaves even when their widget cannot be built.
				if (TextureSelectionMappings.ContainsByPredicate(
					[LeafPath](const FCharacterMaterialEditTextureSelectionMapping* InMapping)
					{
						return InMapping && InMapping->PropertyName == LeafPath;
					}))
				{
					return;
				}

				// Use the first matching config entry, just as row customization does.
				const int32 MappingIndex = FindUVMappingIndex(LeafPath);
				if (MappingIndex == INDEX_NONE)
				{
					return;
				}
				FColorPickerPair& Pair = ColorPickerPairs.FindOrAdd(MappingIndex);
				TSharedPtr<IPropertyHandle>& ChannelHandle = UVMappings[MappingIndex]->PropertyU == LeafPath
					? Pair.UHandle : Pair.VHandle;
				Pair.bAmbiguous |= ChannelHandle.IsValid();
				ChannelHandle = Handle;
			};
			for (const TSharedPtr<IPropertyHandle>& Handle : VisibleProperties)
			{
				Visit(Handle);
			}

			for (auto PairIt = ColorPickerPairs.CreateIterator(); PairIt; ++PairIt)
			{
				FColorPickerPair& Pair = PairIt.Value();
				const FProperty* UProperty = Pair.UHandle.IsValid() && Pair.UHandle->IsValidHandle() ? Pair.UHandle->GetProperty() : nullptr;
				const FProperty* VProperty = Pair.VHandle.IsValid() && Pair.VHandle->IsValidHandle() ? Pair.VHandle->GetProperty() : nullptr;
				if (!Pair.bAmbiguous && UProperty && VProperty && Pair.UHandle != Pair.VHandle
					&& UProperty->ArrayDim == 1 && VProperty->ArrayDim == 1 && UProperty->SameType(VProperty)
					&& (UProperty->IsA<FFloatProperty>() || UProperty->IsA<FDoubleProperty>()))
				{
					Pair.Texture.Reset(UVMappings[PairIt.Key()]->ColorPickerTexture.LoadSynchronous());
				}
				if (!Pair.Texture.IsValid())
				{
					// Incomplete, filtered, invalid, or missing-texture pairs stay ordinary rows.
					PairIt.RemoveCurrent();
					continue;
				}
				MergedVPaths.Add(UVMappings[PairIt.Key()]->PropertyV);
			}
		}

		/** Builds the U row once; its V channel was excluded before row/group creation. */
		void BuildPicker(IDetailPropertyRow& ChildRow, int32 InMappingIndex, const FColorPickerPair& Pair)
		{
			const FCharacterMaterialEditUVMapping& Mapping = *UVMappings[InMappingIndex];
			const TSharedPtr<IPropertyHandle> LocalU = Pair.UHandle;
			const TSharedPtr<IPropertyHandle> LocalV = Pair.VHandle;

			// Prefer the config's localizable Label; fall back to the U property's display name if it is unset.
			const FText Label = Mapping.Label.IsEmpty() ? LocalU->GetPropertyDisplayName() : Mapping.Label;

			ChildRow.CustomWidget()
				// The picker replaces both channels, so the row's reset arrow would otherwise
				// only reset U. Override it to reset both channels (and to show whenever either differs).
				.OverrideResetToDefault(FResetToDefaultOverride::Create(
					FIsResetToDefaultVisible::CreateLambda([LocalU, LocalV](TSharedPtr<IPropertyHandle>)
					{
						return LocalU->DiffersFromDefault() || LocalV->DiffersFromDefault();
					}),
					FResetToDefaultHandler::CreateLambda([LocalU, LocalV](TSharedPtr<IPropertyHandle>)
					{
						LocalU->ResetToDefault();
						LocalV->ResetToDefault();
					})))
				.NameContent()
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
				]
				.ValueContent()
				.MinDesiredWidth(125.0f)
				.MaxDesiredWidth(160.0f)
				[
					SNew(SUVColorPicker)
					.ColorPickerTexture(Pair.Texture.Get())
					.ColorPickerLabel(Label)
					.ULabelOverride(LocalU->GetPropertyDisplayName())
					.VLabelOverride(LocalV->GetPropertyDisplayName())
					.UV_Lambda([LocalU, LocalV]()
					{
						return FVector2f(ReadScalarHandle(LocalU), ReadScalarHandle(LocalV));
					})
					.OnUVChanged_Lambda([LocalU, LocalV](const FVector2f& InUV, bool bInIsDragging)
					{
						// Interactive while dragging -> the tool previews; a finished edit on release commits.
						const EPropertyValueSetFlags::Type Flags =
							bInIsDragging ? EPropertyValueSetFlags::InteractiveChange : EPropertyValueSetFlags::DefaultFlags;
						WriteScalarHandle(LocalU, InUV.X, Flags);
						WriteScalarHandle(LocalV, InUV.Y, Flags);
					})
				];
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

		/**
		 * Replaces a texture-selection enum row with a thumbnail combo box. The enum's value selects the matching
		 * config mapping's TextureSelections entry by its PropertyValue; the combo box shows each option's
		 * thumbnail and writes the picked option's PropertyValue back to the enum (a discrete commit). Matching on
		 * PropertyValue rather than position keeps this in step with Apply(), which resolves the same way.
		 *
		 * Only byte-backed leaves get the picker, matching what Apply()'s TryReadByte() accepts -- the selection is
		 * read and written here through the uint8 property-handle accessors, which a wider enum does not support.
		 */
		void BuildTextureSelectionRow(IDetailPropertyRow& InChildRow, const TSharedPtr<IPropertyHandle>& InHandle, const FProperty* InProperty, const FCharacterMaterialEditTextureSelectionMapping& InMapping)
		{
			if (InMapping.TextureSelections.IsEmpty())
			{
				// Nothing to pick from; leave the default enum dropdown untouched.
				return;
			}

			// The picker reads and writes the selection through the uint8 property-handle accessors, matching what
			// Apply()'s TryReadByte() accepts; a leaf backed by a wider enum is rejected up front rather than
			// offered a picker whose edits could never be committed.
			const UEnum* SelectionEnum = nullptr;
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(InProperty))
			{
				const FNumericProperty* UnderlyingProperty = EnumProperty->GetUnderlyingProperty();
				if (!UnderlyingProperty || UnderlyingProperty->GetElementSize() != sizeof(uint8))
				{
					return;
				}

				SelectionEnum = EnumProperty->GetEnum();
			}
			else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(InProperty))
			{
				SelectionEnum = ByteProperty->Enum;
			}
			else
			{
				// Neither a byte nor an enum leaf, so it cannot drive a selection at all.
				return;
			}

			// Resolve the option thumbnails, index-aligned with TextureSelections (not the enum's values --
			// each option's PropertyValue is captured separately, since selections need not be contiguous).
			// Held as TStrongObjectPtr so a GC pass between the load here and the widget's own references below
			// can't collect a texture that nothing else happens to reference.
			TArray<TStrongObjectPtr<UTexture2D>> Thumbnails;
			TArray<uint8> PropertyValues;
			Thumbnails.Reserve(InMapping.TextureSelections.Num());
			PropertyValues.Reserve(InMapping.TextureSelections.Num());
			for (const FCharacterMaterialTextureSelection& Selection : InMapping.TextureSelections)
			{
				Thumbnails.Emplace(Selection.Thumbnail.LoadSynchronous());
				PropertyValues.Add(Selection.PropertyValue);
			}

			// Per-option tooltip labels: prefer each selection's explicit Label, falling back to the source
			// enum's entry name for that PropertyValue when a label is unset -- e.g. a legacy enum-backed
			// selector, where a property bag would instead carry an explicit Label per option.
			TArray<FText> OptionLabels;
			OptionLabels.Reserve(InMapping.TextureSelections.Num());
			for (int32 OptionIndex = 0; OptionIndex < InMapping.TextureSelections.Num(); ++OptionIndex)
			{
				const FText& SelectionLabel = InMapping.TextureSelections[OptionIndex].Label;
				if (!SelectionLabel.IsEmpty())
				{
					OptionLabels.Add(SelectionLabel);
				}
				else
				{
					OptionLabels.Add(SelectionEnum
						? SelectionEnum->GetDisplayNameTextByValue(PropertyValues[OptionIndex])
						: FText::GetEmpty());
				}
			}

			InChildRow.CustomWidget()
				.NameContent()
				[
					InHandle->CreatePropertyNameWidget()
				]
				.ValueContent()
				.MinDesiredWidth(64.0f)
				[
					SNew(STextureSelectionComboBox, Thumbnails, OptionLabels)
					.SelectedIndex_Lambda([InHandle, PropertyValues]()
					{
						// A failed or mixed read must not fall back to 0 -- that would confidently show whichever
						// option happens to carry PropertyValue 0. INDEX_NONE renders as no selection instead.
						uint8 Value = 0;
						if (InHandle->GetValue(Value) != FPropertyAccess::Success)
						{
							return static_cast<int32>(INDEX_NONE);
						}

						return PropertyValues.IndexOfByKey(Value);
					})
					.OnSelectionChanged_Lambda([InHandle, PropertyValues](int32 InNewIndex)
					{
						if (!PropertyValues.IsValidIndex(InNewIndex))
						{
							return;
						}

						// A discrete pick commits immediately as its own edit (the tool's Commit).
						ensure(InHandle->SetValue(PropertyValues[InNewIndex], EPropertyValueSetFlags::DefaultFlags) == FPropertyAccess::Success);
					})
				];
		}

		TWeakObjectPtr<const UCharacterMaterialEditConfig> Config;
		TSharedRef<FCharacterMaterialHierarchyDetails> HierarchyDetails;
		uint32 LastLayoutHash = 0;
		bool bUsesHierarchy = false;
		bool bLayoutRefreshRequested = false;

		TArray<const FCharacterMaterialEditUVMapping*> UVMappings;
		TArray<const FCharacterMaterialEditTextureSelectionMapping*> TextureSelectionMappings;
		TMap<int32, FColorPickerPair> ColorPickerPairs;
		TSet<FName> MergedVPaths;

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
