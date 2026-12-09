// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditMeshSlotCustomization.h"

// Core
#include "Internationalization/Text.h"

// CoreUObject
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

// SlateCore
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"

// Slate
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

// PropertyEditor
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"

// CharacterEditToolsEditor
#include "MaterialEdit/Customization/CharacterMaterialEditCustomizationUtils.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditMeshSlotCustomization"

namespace
{
	/** Reads the sibling MeshName of the FCharacterMaterialMeshSlot element. */
	static FName GetMeshName(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		FName MeshName;
		if (const TSharedPtr<IPropertyHandle> MeshNameHandle = InStructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialMeshSlot, MeshName)))
		{
			MeshNameHandle->GetValue(MeshName);
		}
		return MeshName;
	}

	/**
	 * Formats the owning array's TitleProperty (e.g. "{MeshName} | {MaterialSlotName}") against this element's
	 * current child values, mirroring the title the property editor would render for an uncustomized struct array
	 * element (which this type customization's header otherwise replaces). The format is read from the parent
	 * array property's metadata, so whatever each owner authors is honoured. Sets bOutHasTitle = false when no
	 * TitleProperty is authored (e.g. a standalone struct) or a referenced child is missing, so the caller can
	 * fall back.
	 */
	static FText FormatTitleProperty(const TSharedRef<IPropertyHandle>& InStructHandle, bool& bOutHasTitle)
	{
		bOutHasTitle = false;

		// TitleProperty is authored on the owning TArray property, so it is reached through the element's parent
		// handle, not the element's own (inner) property.
		static const FName NAME_TitleProperty(TEXT("TitleProperty"));
		FString RawFormat;
		if (const TSharedPtr<IPropertyHandle> ParentHandle = InStructHandle->GetParentHandle())
		{
			if (const FProperty* ParentProperty = ParentHandle->GetProperty())
			{
				RawFormat = ParentProperty->GetMetaData(NAME_TitleProperty);
			}
		}

		if (RawFormat.IsEmpty() || !RawFormat.Contains(TEXT("{")))
		{
			return FText::GetEmpty();
		}

		const FText Format = FText::FromString(RawFormat);
		TArray<FString> ParameterNames;
		FText::GetFormatPatternParameters(Format, ParameterNames);

		FFormatNamedArguments FormatArgs;
		for (const FString& ParameterName : ParameterNames)
		{
			const TSharedPtr<IPropertyHandle> Handle = InStructHandle->GetChildHandle(FName(*ParameterName), /*bRecurse*/ true);
			if (!Handle.IsValid())
			{
				// A token names a property this struct does not have -- fall back rather than show a broken title.
				return FText::GetEmpty();
			}

			FText Value;
			Handle->GetValueAsDisplayText(Value);
			FormatArgs.Add(ParameterName, Value);
		}

		bOutHasTitle = true;
		return FText::Format(Format, FormatArgs);
	}

	/**
	 * Resolves the material slot names of the mesh named by the element's MeshName. The mesh is looked up in
	 * the owning config set's ReferenceMeshes (reached from the element's owning object via the outer chain,
	 * which works whether MaterialSlots sits on the config or on an instanced mapping). Empty when unresolved.
	 */
	static TArray<FName> ResolveMaterialSlotNames(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		TArray<FName> SlotNames;

		const FName MeshName = GetMeshName(InStructHandle);
		if (MeshName.IsNone())
		{
			return SlotNames;
		}

		TArray<UObject*> OuterObjects;
		InStructHandle->GetOuterObjects(OuterObjects);
		const UCharacterMaterialEditConfigSet* ConfigSet =
			(OuterObjects.Num() > 0 && OuterObjects[0]) ? OuterObjects[0]->GetTypedOuter<UCharacterMaterialEditConfigSet>() : nullptr;
		if (!ConfigSet)
		{
			return SlotNames;
		}

		if (const FCharacterMaterialReferenceMesh* ReferenceMesh = ConfigSet->ReferenceMeshes.Find(MeshName))
		{
			ReferenceMesh->SlotMaterials.GenerateKeyArray(SlotNames);
		}

		return SlotNames;
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialEditMeshSlotCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditMeshSlotCustomization>();
}

void FCharacterMaterialEditMeshSlotCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const TSharedPtr<IPropertyHandle> SlotNameHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialMeshSlot, MaterialSlotName));

	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		// Summarize the collapsed element using the owning array's TitleProperty, falling back to "Mesh.Slot".
		SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		.Text_Lambda([InStructPropertyHandle, SlotNameHandle]()
		{
			bool bHasTitle = false;
			const FText TitleText = FormatTitleProperty(InStructPropertyHandle, bHasTitle);
			if (bHasTitle)
			{
				return TitleText;
			}

			const FName MeshName = GetMeshName(InStructPropertyHandle);
			FName SlotName;
			if (SlotNameHandle.IsValid())
			{
				SlotNameHandle->GetValue(SlotName);
			}
			return FText::Format(
				LOCTEXT("MeshSlotSummary", "{0} | {1}"),
				MeshName.IsNone() ? UE::Character::Private::GetNoneText() : FText::FromName(MeshName),
				SlotName.IsNone() ? UE::Character::Private::GetNoneText() : FText::FromName(SlotName));
		})
	];
}

void FCharacterMaterialEditMeshSlotCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const FName MaterialSlotNameName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialMeshSlot, MaterialSlotName);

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
		if (!ChildProperty || ChildProperty->GetFName() != MaterialSlotNameName)
		{
			// MeshName (and anything else) keeps its default row -- MeshName's own GetOptions lists the
			// config set's mesh names.
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		const TSharedRef<IPropertyHandle> SlotNameHandle = ChildHandle.ToSharedRef();
		ChildBuilder.AddProperty(SlotNameHandle)
			.CustomWidget()
			.NameContent()
			[
				SlotNameHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(125.0f)
			[
				SNew(SComboButton)
				.OnGetMenuContent_Lambda([InStructPropertyHandle, SlotNameHandle]()
				{
					// Resolve the slots fresh each time the menu opens, so changing MeshName is reflected
					// without needing the panel to rebuild.
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					for (const FName& SlotName : ResolveMaterialSlotNames(InStructPropertyHandle))
					{
						MenuBuilder.AddMenuEntry(
							FText::FromName(SlotName),
							FText::GetEmpty(),
							FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([SlotNameHandle, SlotName]()
							{
								SlotNameHandle->SetValue(SlotName);
							})));
					}
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text_Lambda([SlotNameHandle]() { return UE::Character::Private::GetNameValueText(SlotNameHandle); })
				]
			];
	}
}

#undef LOCTEXT_NAMESPACE
