// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialTextureSelectionCustomization.h"

#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"

namespace
{
	/**
	 * Walks up from a selection entry to the mapping that owns it. The chain is normally the TextureSelections
	 * array then the mapping struct, but it is searched by struct type rather than by a fixed number of hops so
	 * that any intermediate nodes the details panel inserts do not break the lookup. Null when this entry is
	 * edited outside a mapping (e.g. a standalone struct row).
	 */
	static TSharedPtr<IPropertyHandle> FindOwningMappingHandle(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		for (TSharedPtr<IPropertyHandle> Handle = InStructHandle->GetParentHandle(); Handle.IsValid(); Handle = Handle->GetParentHandle())
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(Handle->GetProperty());
			if (StructProperty && StructProperty->Struct == FCharacterMaterialEditTextureSelectionMapping::StaticStruct())
			{
				return Handle;
			}
		}

		return TSharedPtr<IPropertyHandle>();
	}

	/** The owning mapping's MaterialParameterNames array handle, or null when unresolved. */
	static TSharedPtr<IPropertyHandle> FindParameterNamesHandle(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		const TSharedPtr<IPropertyHandle> MappingHandle = FindOwningMappingHandle(InStructHandle);
		if (!MappingHandle.IsValid())
		{
			return TSharedPtr<IPropertyHandle>();
		}

		return MappingHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, MaterialParameterNames));
	}

	/**
	 * The parameter name feeding the value at InElementIndex, as a row label. Empty when there is no matching
	 * name -- unresolved, multiple values selected, or a value past the end of MaterialParameterNames (which
	 * Apply() ignores, since it pairs the two arrays only up to the shorter one). Callers leave the default
	 * index label in place for those, rather than inventing a name for a value that drives nothing.
	 */
	static FText ResolveParameterNameText(const TSharedRef<IPropertyHandle>& InStructHandle, int32 InElementIndex)
	{
		const TSharedPtr<IPropertyHandle> NamesHandle = FindParameterNamesHandle(InStructHandle);
		const TSharedPtr<IPropertyHandleArray> NamesArray = NamesHandle.IsValid() ? NamesHandle->AsArray() : nullptr;
		if (!NamesArray.IsValid())
		{
			return FText::GetEmpty();
		}

		uint32 NumNames = 0;
		if (NamesArray->GetNumElements(NumNames) != FPropertyAccess::Success || InElementIndex < 0 || static_cast<uint32>(InElementIndex) >= NumNames)
		{
			return FText::GetEmpty();
		}

		// Read through the element handle rather than the raw struct data so a multi-selection reports
		// MultipleValues and falls back, instead of silently labeling every row from the first object.
		FName ParameterName;
		if (NamesArray->GetElement(InElementIndex)->GetValue(ParameterName) != FPropertyAccess::Success || ParameterName.IsNone())
		{
			return FText::GetEmpty();
		}

		return FText::FromName(ParameterName);
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialTextureSelectionCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialTextureSelectionCustomization>();
}

void FCharacterMaterialTextureSelectionCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// Only the children are customized, but the header still has to be filled in: an empty header row makes
	// FDetailPropertyRow::ShowOnlyChildren() true, which drops the entry's own row and inlines its children.
	// The default widgets are recreated as-is, so the array keeps the "{PropertyValue} - {Label}" summary its
	// TitleProperty meta produces (painted by SPropertyEditorArrayItem as the row's value).
	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		InStructPropertyHandle->CreatePropertyValueWidget(/*bDisplayDefaultPropertyButtons*/ false)
	];
}

void FCharacterMaterialTextureSelectionCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const FName ParameterValuesName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialTextureSelection, MaterialParameterValues);

	// The row labels are resolved when the rows are generated, so editing MaterialParameterNames afterwards
	// would leave them stale. Refresh on both the array itself and its elements: picking a parameter in an
	// existing element only reports the child change.
	const TSharedPtr<IPropertyUtilities> PropertyUtilities = CustomizationUtils.GetPropertyUtilities();
	const TSharedPtr<IPropertyHandle> NamesHandle = FindParameterNamesHandle(InStructPropertyHandle);
	if (NamesHandle.IsValid() && PropertyUtilities.IsValid())
	{
		// Deferred rather than ForceRefresh(), which can rebuild the panel from inside the change it is
		// reacting to.
		const FSimpleDelegate OnNamesChanged = FSimpleDelegate::CreateSP(PropertyUtilities.ToSharedRef(), &IPropertyUtilities::RequestForceRefresh);
		NamesHandle->SetOnPropertyValueChanged(OnNamesChanged);
		NamesHandle->SetOnChildPropertyValueChanged(OnNamesChanged);
	}

	uint32 NumChildren = 0;
	InStructPropertyHandle->GetNumChildren(NumChildren);
	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = InStructPropertyHandle->GetChildHandle(ChildIndex);
		if (!ChildHandle.IsValid())
		{
			continue;
		}

		const FProperty* ChildProperty = ChildHandle->GetProperty();
		if (!ChildProperty || ChildProperty->GetFName() != ParameterValuesName)
		{
			// PropertyValue, Label and Thumbnail all keep their default rows.
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		// FDetailArrayBuilder reproduces the array's add/remove/reorder header and calls the generator once
		// per element, so the labels are rebuilt whenever the array changes.
		const TSharedRef<FDetailArrayBuilder> ArrayBuilder = MakeShared<FDetailArrayBuilder>(ChildHandle.ToSharedRef());
		ArrayBuilder->OnGenerateArrayElementWidget(FOnGenerateArrayElementWidget::CreateLambda(
			[InStructPropertyHandle](TSharedRef<IPropertyHandle> ElementHandle, int32 ElementIndex, IDetailChildrenBuilder& ElementBuilder)
			{
				// Only the label is overridden; the default soft-object picker stays as the value widget.
				IDetailPropertyRow& ElementRow = ElementBuilder.AddProperty(ElementHandle);

				const FText ParameterNameText = ResolveParameterNameText(InStructPropertyHandle, ElementIndex);
				if (!ParameterNameText.IsEmpty())
				{
					ElementRow.DisplayName(ParameterNameText);
				}
			}));

		ChildBuilder.AddCustomBuilder(ArrayBuilder);
	}
}
