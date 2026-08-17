// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEdit/Customization/CharacterMaterialEditToolCustomization.h"

// Core
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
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

// UnrealEd
#include "ObjectEditorUtils.h"

// CharacterEditToolsEditor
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
	 * declares, replaces the mapping's two scalar (U/V) rows with a single SUVColorPicker and collapses
	 * the V row.
	 *
	 * The config drives the pairing: each FCharacterMaterialEditUVMapping names its two channel leaves by path
	 * (PropertyU/PropertyV), and this builder pairs the rows by matching each leaf's dot-path against those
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
			TConstArrayView<const FCharacterMaterialEditUVMapping*> InUVMappings,
			TConstArrayView<const FCharacterMaterialEditTextureSelectionMapping*> InTextureSelectionMappings)
			: FInstancedStructDataDetails(InStructProperty)
			, UVMappings(InUVMappings)
			, TextureSelectionMappings(InTextureSelectionMappings)
		{
		}

		//~Begin FInstancedStructDataDetails interface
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

			// Pair the leaf with a config UV mapping by matching its path against PropertyU/PropertyV, keyed by
			// the mapping's index. Once both channel rows have arrived, the U row becomes the picker.
			const int32 MappingIndex = UVMappings.IndexOfByPredicate(
				[&LeafPath](const FCharacterMaterialEditUVMapping* InMapping) { return InMapping && (InMapping->PropertyU == LeafPath || InMapping->PropertyV == LeafPath); });
			if (MappingIndex == INDEX_NONE)
			{
				return;
			}

			FPendingPair& Pair = PendingPairs.FindOrAdd(MappingIndex);
			if (UVMappings[MappingIndex]->PropertyU == LeafPath)
			{
				Pair.UHandle = Handle;
				Pair.URow = &ChildRow;
			}
			else
			{
				Pair.VHandle = Handle;
				Pair.VRow = &ChildRow;
			}

			TryBuildPicker(MappingIndex);
		}
		//~End FInstancedStructDataDetails interface

	protected:
		//~Begin FInstancedStructDataDetails interface
		virtual void AddChildRow(IDetailChildrenBuilder& ChildBuilder, TSharedPtr<IPropertyHandle> ChildHandle, IDetailGroup* PropertyGroup) override
		{
			const FStructProperty* ChildStructProperty = ChildHandle.IsValid() ? CastField<FStructProperty>(ChildHandle->GetProperty()) : nullptr;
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
			if (!PropertyGroup && ChildHandle.IsValid())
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
		/** Per-mapping bookkeeping while the two channel rows arrive (one at a time) from OnChildRowAdded. */
		struct FPendingPair
		{
			TSharedPtr<IPropertyHandle> UHandle;
			TSharedPtr<IPropertyHandle> VHandle;
			IDetailPropertyRow* URow = nullptr;
			IDetailPropertyRow* VRow = nullptr;
		};

		/** Once both channel rows of the mapping at <InMappingIndex> are known, swap the U row for the picker and collapse the V row. */
		void TryBuildPicker(int32 InMappingIndex)
		{
			FPendingPair* Pair = PendingPairs.Find(InMappingIndex);
			if (!Pair || !Pair->UHandle.IsValid() || !Pair->VHandle.IsValid() || !Pair->URow || !Pair->VRow)
			{
				return;
			}

			// The swatch texture and the localizable row label come from the matched config entry.
			const FCharacterMaterialEditUVMapping& Mapping = *UVMappings[InMappingIndex];

			UTexture2D* ColorPickerTexture = Mapping.ColorPickerTexture.LoadSynchronous();
			if (!ColorPickerTexture)
			{
				// Nothing to sample; leave the default two rows untouched.
				PendingPairs.Remove(InMappingIndex);
				return;
			}

			const TSharedPtr<IPropertyHandle> LocalU = Pair->UHandle;
			const TSharedPtr<IPropertyHandle> LocalV = Pair->VHandle;

			// Prefer the config's localizable Label; fall back to the U property's display name if it is unset.
			const FText Label = Mapping.Label.IsEmpty() ? LocalU->GetPropertyDisplayName() : Mapping.Label;

			Pair->URow->CustomWidget()
				// The picker replaces the U row and hides the V row, so the row's reset arrow would otherwise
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
					.ColorPickerTexture(ColorPickerTexture)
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

			// The V channel is edited inside the picker; hide its standalone row.
			LocalV->MarkHiddenByCustomization();
			Pair->VRow->Visibility(EVisibility::Collapsed);

			// Reset so a later rebuild of the children re-pairs cleanly.
			PendingPairs.Remove(InMappingIndex);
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

		TArray<const FCharacterMaterialEditUVMapping*> UVMappings;
		TArray<const FCharacterMaterialEditTextureSelectionMapping*> TextureSelectionMappings;
		TMap<int32, FPendingPair> PendingPairs;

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
	// applies category grouping (from UPROPERTY Category metadata) unconditionally, and adds UV color
	// pickers / texture selectors when the config supplies mappings for them.
	StateHandle->MarkHiddenByCustomization();

	// The unified Mappings array holds every mapping-group kind; gather the per-entry UV and texture-selection
	// mappings the picker UI understands from their grouping objects.
	TArray<const FCharacterMaterialEditUVMapping*> UVMappings;
	TArray<const FCharacterMaterialEditTextureSelectionMapping*> TextureSelectionMappings;
	if (Config)
	{
		for (const TObjectPtr<UCharacterMaterialEditMapping>& Mapping : Config->Mappings)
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

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(FObjectEditorUtils::GetCategoryFName(StateProperty));
	Category.AddCustomBuilder(MakeShared<FUVColorPickerStructDetails>(StateHandle, UVMappings, TextureSelectionMappings));
}

#undef LOCTEXT_NAMESPACE
