// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditTextureSelectionMappingCustomization.h"

// CoreUObject
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "StructUtils/StructView.h"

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
#include "IDetailPropertyRow.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "IPropertyUtilities.h"

// CharacterEditToolsEditor
#include "MaterialEdit/Customization/CharacterMaterialEditCustomizationUtils.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"

#define LOCTEXT_NAMESPACE "CharacterMaterialEditTextureSelectionMappingCustomization"

namespace
{
	TSharedPtr<IPropertyHandle> ResolveTextureSelectionMappingHandle(const TSharedRef<IPropertyHandle>& InHandle)
	{
		for (TSharedPtr<IPropertyHandle> ParentHandle = InHandle; ParentHandle.IsValid(); ParentHandle = ParentHandle->GetParentHandle())
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(ParentHandle->GetProperty());
			if (StructProperty && StructProperty->Struct == FCharacterMaterialEditTextureSelectionMapping::StaticStruct())
			{
				return ParentHandle;
			}
		}
		return nullptr;
	}

	struct FResolvedTextureSelectionMapping
	{
		const FCharacterMaterialEditTextureSelectionMapping* Mapping = nullptr;
		const UCharacterMaterialEditConfigSet* ConfigSet = nullptr;
	};

	FResolvedTextureSelectionMapping ResolveTextureSelectionMapping(const TSharedRef<IPropertyHandle>& InHandle)
	{
		const TSharedPtr<IPropertyHandle> MappingHandle = ResolveTextureSelectionMappingHandle(InHandle);
		if (!MappingHandle.IsValid())
		{
			return {};
		}

		void* RawData = nullptr;
		if (MappingHandle->GetValueData(RawData) != FPropertyAccess::Success || !RawData)
		{
			return {};
		}

		FResolvedTextureSelectionMapping Result;
		Result.Mapping = static_cast<const FCharacterMaterialEditTextureSelectionMapping*>(RawData);
		TArray<UObject*> OuterObjects;
		MappingHandle->GetOuterObjects(OuterObjects);
		for (UObject* OuterObject : OuterObjects)
		{
			Result.ConfigSet = OuterObject ? OuterObject->GetTypedOuter<UCharacterMaterialEditConfigSet>() : nullptr;
			if (Result.ConfigSet)
			{
				break;
			}
		}
		return Result;
	}

	TArray<FName> ResolveTargetSlotMaterialParameterNames(
		const TSharedRef<IPropertyHandle>& InHandle,
		ECharacterMaterialEditParameterType InParameterType)
	{
		const FResolvedTextureSelectionMapping Resolved = ResolveTextureSelectionMapping(InHandle);
		if (!Resolved.Mapping || !Resolved.ConfigSet)
		{
			return TArray<FName>();
		}
		return UE::Character::Private::ResolveSlotMaterialParameterNames(Resolved.ConfigSet, Resolved.Mapping->TargetMaterialSlots, InParameterType);
	}

	bool GetBindingTargetMaterialSlotIndex(const TSharedRef<IPropertyHandle>& InBindingHandle, int32& OutSlotIndex)
	{
		const TSharedPtr<IPropertyHandle> TargetSlotIndexHandle = InBindingHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, TargetMaterialSlotIndex));
		return TargetSlotIndexHandle.IsValid()
			&& TargetSlotIndexHandle->GetValue(OutSlotIndex) == FPropertyAccess::Success;
	}

	TArray<FName> ResolveBindingMaterialParameterNames(
		const TSharedRef<IPropertyHandle>& InBindingHandle,
		ECharacterMaterialEditParameterType InParameterType)
	{
		const FResolvedTextureSelectionMapping Resolved = ResolveTextureSelectionMapping(InBindingHandle);
		int32 SlotIndex = INDEX_NONE;
		if (!Resolved.Mapping || !Resolved.ConfigSet
			|| !GetBindingTargetMaterialSlotIndex(InBindingHandle, SlotIndex))
		{
			return TArray<FName>();
		}

		if (SlotIndex == INDEX_NONE)
		{
			return UE::Character::Private::ResolveSlotMaterialParameterNames(Resolved.ConfigSet, Resolved.Mapping->TargetMaterialSlots, InParameterType);
		}
		if (!Resolved.Mapping->TargetMaterialSlots.IsValidIndex(SlotIndex))
		{
			return TArray<FName>();
		}

		const FCharacterMaterialMeshSlot SingleSlot[] = { Resolved.Mapping->TargetMaterialSlots[SlotIndex] };
		return UE::Character::Private::ResolveSlotMaterialParameterNames(Resolved.ConfigSet, SingleSlot, InParameterType);
	}

	FText GetBindingTargetSlotText(const TSharedRef<IPropertyHandle>& InBindingHandle)
	{
		const TSharedPtr<IPropertyHandle> SlotIndexHandle = InBindingHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, TargetMaterialSlotIndex));
		if (!SlotIndexHandle.IsValid())
		{
			return UE::Character::Private::GetNoneText();
		}

		int32 SlotIndex = INDEX_NONE;
		const FPropertyAccess::Result ValueResult = SlotIndexHandle->GetValue(SlotIndex);
		if (ValueResult == FPropertyAccess::MultipleValues)
		{
			return LOCTEXT("MultipleBindingSlotValues", "Multiple Values");
		}
		if (ValueResult != FPropertyAccess::Success)
		{
			return UE::Character::Private::GetNoneText();
		}
		if (SlotIndex == INDEX_NONE)
		{
			return LOCTEXT("AllTargetMaterialSlots", "All Target Material Slots");
		}

		const FResolvedTextureSelectionMapping Resolved = ResolveTextureSelectionMapping(InBindingHandle);
		if (!Resolved.Mapping || !Resolved.Mapping->TargetMaterialSlots.IsValidIndex(SlotIndex))
		{
			return FText::Format(LOCTEXT("InvalidBindingSlot", "Invalid Slot ({0})"), FText::AsNumber(SlotIndex));
		}

		const FCharacterMaterialMeshSlot& Slot = Resolved.Mapping->TargetMaterialSlots[SlotIndex];
		return FText::Format(
			LOCTEXT("SelectedMeshMaterialSlot", "{0} -> {1}"),
			FText::FromName(Slot.MeshName),
			FText::FromName(Slot.MaterialSlotName));
	}

	void AddBindingTargetSlotOptions(FMenuBuilder& MenuBuilder, const TSharedRef<IPropertyHandle>& InBindingHandle)
	{
		const TSharedPtr<IPropertyHandle> SlotIndexHandle = InBindingHandle->GetChildHandle(
			GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, TargetMaterialSlotIndex));
		if (!SlotIndexHandle.IsValid())
		{
			return;
		}

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AllTargetMaterialSlots", "All Target Material Slots"),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([SlotIndexHandle]()
			{
				if (SlotIndexHandle->IsValidHandle() && SlotIndexHandle->IsEditable())
				{
					SlotIndexHandle->SetValue(INDEX_NONE);
				}
			})));

		const FResolvedTextureSelectionMapping Resolved = ResolveTextureSelectionMapping(InBindingHandle);
		if (!Resolved.Mapping)
		{
			return;
		}

		for (int32 SlotIndex = 0; SlotIndex < Resolved.Mapping->TargetMaterialSlots.Num(); ++SlotIndex)
		{
			const FCharacterMaterialMeshSlot& Slot = Resolved.Mapping->TargetMaterialSlots[SlotIndex];
			const FText SlotLabel = FText::Format(
				LOCTEXT("MeshToMaterialSlot", "{0} -> {1}"),
				FText::FromName(Slot.MeshName),
				FText::FromName(Slot.MaterialSlotName));
			MenuBuilder.AddMenuEntry(
				SlotLabel,
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([SlotIndexHandle, SlotIndex]()
				{
					if (SlotIndexHandle->IsValidHandle() && SlotIndexHandle->IsEditable())
					{
						SlotIndexHandle->SetValue(SlotIndex);
					}
				})));
		}
	}

	TArray<FName> ResolveCustomTextureSwitchParameterNames(const TSharedRef<IPropertyHandle>& InBindingHandle)
	{
		return ResolveBindingMaterialParameterNames(InBindingHandle, ECharacterMaterialEditParameterType::Scalar);
	}

	UCharacterMaterialEditConfig* ResolveOwnerConfig(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		TArray<UObject*> OuterObjects;
		InStructHandle->GetOuterObjects(OuterObjects);
		for (UObject* OuterObject : OuterObjects)
		{
			if (UCharacterMaterialEditConfig* Config = Cast<UCharacterMaterialEditConfig>(OuterObject))
			{
				return Config;
			}
			if (UCharacterMaterialEditConfig* Config = OuterObject ? OuterObject->GetTypedOuter<UCharacterMaterialEditConfig>() : nullptr)
			{
				return Config;
			}
		}
		return nullptr;
	}

	FName GetMappingSourcePropertyName(const TSharedRef<IPropertyHandle>& InMappingHandle)
	{
		const TSharedPtr<IPropertyHandle> PropertyNameHandle = InMappingHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, PropertyName));
		FName PropertyName = NAME_None;
		if (PropertyNameHandle.IsValid())
		{
			PropertyNameHandle->GetValue(PropertyName);
		}
		return PropertyName;
	}

	/** Safely follows a possibly nested property path in the config's authored property-bag defaults. */
	bool ResolveTextureSelectionState(const TSharedRef<IPropertyHandle>& InMappingHandle, const FCharacterMaterialEditTextureSelectionState*& OutState)
	{
		OutState = nullptr;
		const UCharacterMaterialEditConfig* Config = ResolveOwnerConfig(InMappingHandle);
		if (!Config)
		{
			return false;
		}

		const FInstancedPropertyBag& PropertyBag = Config->CustomPropertiesStruct;
		const UPropertyBag* BagStruct = PropertyBag.GetPropertyBagStruct();
		const FConstStructView BagValue = PropertyBag.GetValue();
		const void* Container = BagValue.GetMemory();
		if (!BagStruct || !Container)
		{
			return false;
		}

		TArray<FString> PathSegments;
		GetMappingSourcePropertyName(InMappingHandle).ToString().ParseIntoArray(PathSegments, TEXT("."), /*bCullEmpty=*/true);
		if (PathSegments.IsEmpty())
		{
			return false;
		}

		const UStruct* CurrentStruct = BagStruct;
		for (int32 SegmentIndex = 0; SegmentIndex < PathSegments.Num(); ++SegmentIndex)
		{
			const FProperty* Property = CurrentStruct->FindPropertyByName(FName(*PathSegments[SegmentIndex]));
			if (!Property || Property->ArrayDim != 1)
			{
				return false;
			}

			const void* Value = Property->ContainerPtrToValuePtr<void>(Container);
			if (SegmentIndex == PathSegments.Num() - 1)
			{
				const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
				if (!StructProperty || StructProperty->Struct != FCharacterMaterialEditTextureSelectionState::StaticStruct() || !Value)
				{
					return false;
				}
				OutState = static_cast<const FCharacterMaterialEditTextureSelectionState*>(Value);
				return true;
			}

			const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
			if (!StructProperty || !Value)
			{
				return false;
			}
			CurrentStruct = StructProperty->Struct;
			Container = Value;
		}
		return false;
	}

	TArray<FName> ResolveTypedCustomTextureNames(const TSharedRef<IPropertyHandle>& InBindingHandle)
	{
		TArray<FName> Names;
		const TSharedPtr<IPropertyHandle> MappingHandle = ResolveTextureSelectionMappingHandle(InBindingHandle);
		if (!MappingHandle.IsValid())
		{
			return Names;
		}

		const FCharacterMaterialEditTextureSelectionState* State = nullptr;
		if (ResolveTextureSelectionState(MappingHandle.ToSharedRef(), State) && State)
		{
			for (const FCharacterMaterialEditCustomTexture& Texture : State->CustomTextures)
			{
				if (!Texture.TextureName.IsNone())
				{
					Names.AddUnique(Texture.TextureName);
				}
			}
		}
		return Names;
	}

	/**
	 * Resolves the texture parameters available to this entry's MaterialParameterNames combos: the texture
	 * parameters exposed by the materials of its TargetMaterialSlots. The entry struct is read from the
	 * handle's value data. Empty when unresolved or when multiple values are selected.
	 */
	static TArray<FName> ResolveTextureParameterNames(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		// MaterialParameterNames is restricted to texture parameters because this mapping writes textures.
		return ResolveTargetSlotMaterialParameterNames(InStructHandle, ECharacterMaterialEditParameterType::Texture);
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialEditTextureSelectionMappingCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialEditTextureSelectionMappingCustomization>();
}

void FCharacterMaterialEditTextureSelectionMappingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const TSharedPtr<IPropertyHandle> PropertyNameHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, PropertyName));

	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		// Summarize the collapsed element with its source property name.
		SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		.Text_Lambda([PropertyNameHandle]() { return UE::Character::Private::GetNameValueText(PropertyNameHandle); })
	];
}

void FCharacterMaterialEditTextureSelectionMappingCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const FName ParameterNamesName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, MaterialParameterNames);
	const FName CustomTextureBindingsName = GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, CustomTextureBindings);

	const TSharedPtr<IPropertyHandle> PropertyNameHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterMaterialEditTextureSelectionMapping, PropertyName));
	const TSharedPtr<IPropertyUtilities> PropertyUtilities = CustomizationUtils.GetPropertyUtilities();
	const TWeakPtr<IPropertyUtilities> WeakPropertyUtilities = PropertyUtilities;
	if (PropertyNameHandle.IsValid())
	{
		PropertyNameHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([WeakPropertyUtilities]()
		{
			if (const TSharedPtr<IPropertyUtilities> PinnedUtilities = WeakPropertyUtilities.Pin())
			{
				PinnedUtilities->RequestForceRefresh();
			}
		}));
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
		if (!ChildProperty)
		{
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		const FName ChildName = ChildProperty->GetFName();
		if (ChildName == CustomTextureBindingsName)
		{
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef())
				.Visibility(TAttribute<EVisibility>::CreateLambda([InStructPropertyHandle]()
				{
					const FCharacterMaterialEditTextureSelectionState* State = nullptr;
					return ResolveTextureSelectionState(InStructPropertyHandle, State) && State && State->bAllowCustomTextures
						? EVisibility::Visible
						: EVisibility::Collapsed;
				}));
			continue;
		}

		if (ChildName != ParameterNamesName)
		{
			// PropertyName, TextureSelections, and TargetMaterialSlots keep their existing authoring widgets.
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		// Render the MaterialParameterNames array with each element scoped to this entry's TargetMaterialSlots'
		// texture parameters. FDetailArrayBuilder reproduces the array's add/remove/reorder header and calls
		// the generator once per element, so editing TargetMaterialSlots is reflected when a combo reopens.
		const TSharedRef<FDetailArrayBuilder> ArrayBuilder = MakeShared<FDetailArrayBuilder>(ChildHandle.ToSharedRef());
		ArrayBuilder->OnGenerateArrayElementWidget(FOnGenerateArrayElementWidget::CreateLambda(
			[InStructPropertyHandle](TSharedRef<IPropertyHandle> ElementHandle, int32 ElementIndex, IDetailChildrenBuilder& ElementBuilder)
			{
				ElementBuilder.AddProperty(ElementHandle)
					.CustomWidget()
					.NameContent()
					[
						ElementHandle->CreatePropertyNameWidget()
					]
					.ValueContent()
					.MinDesiredWidth(125.0f)
					[
						SNew(SComboButton)
						.OnGetMenuContent_Lambda([InStructPropertyHandle, ElementHandle]()
						{
							// Resolve the texture parameters fresh each time the menu opens.
							FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
							for (const FName& ParameterName : ResolveTextureParameterNames(InStructPropertyHandle))
							{
								MenuBuilder.AddMenuEntry(
									FText::FromName(ParameterName),
									FText::GetEmpty(),
									FSlateIcon(),
									FUIAction(FExecuteAction::CreateLambda([ElementHandle, ParameterName]()
									{
										ElementHandle->SetValue(ParameterName);
									})));
							}
							return MenuBuilder.MakeWidget();
						})
						.ButtonContent()
						[
							SNew(STextBlock)
							.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
							.Text_Lambda([ElementHandle]() { return UE::Character::Private::GetNameValueText(ElementHandle); })
						]
					];
			}));

		ChildBuilder.AddCustomBuilder(ArrayBuilder);
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterMaterialCustomTextureBindingCustomization::MakeInstance()
{
	return MakeShared<FCharacterMaterialCustomTextureBindingCustomization>();
}

void FCharacterMaterialCustomTextureBindingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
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

void FCharacterMaterialCustomTextureBindingCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const TSharedPtr<IPropertyHandle> TargetSlotIndexHandle = InStructPropertyHandle->GetChildHandle(
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, TargetMaterialSlotIndex));
	if (TargetSlotIndexHandle.IsValid())
	{
		ChildBuilder.AddProperty(TargetSlotIndexHandle.ToSharedRef())
			.CustomWidget()
			.NameContent()
			[
				TargetSlotIndexHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(180.0f)
			[
				SNew(SComboButton)
				.IsEnabled_Lambda([TargetSlotIndexHandle]()
				{
					return TargetSlotIndexHandle->IsValidHandle() && TargetSlotIndexHandle->IsEditable();
				})
				.OnGetMenuContent_Lambda([InStructPropertyHandle]()
				{
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					AddBindingTargetSlotOptions(MenuBuilder, InStructPropertyHandle);
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Text_Lambda([InStructPropertyHandle]()
					{
						return GetBindingTargetSlotText(InStructPropertyHandle);
					})
				]
			];
	}

	for (const FName FieldName : {
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, TextureName),
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, MaterialParameter),
		GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, CustomTextureSwitchParameter) })
	{
		const TSharedPtr<IPropertyHandle> FieldHandle = InStructPropertyHandle->GetChildHandle(FieldName);
		if (!FieldHandle.IsValid())
		{
			continue;
		}

		const bool bIsTextureName = FieldName == GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, TextureName);
		const bool bIsMaterialParameter = FieldName == GET_MEMBER_NAME_CHECKED(FCharacterMaterialCustomTextureBinding, MaterialParameter);
		ChildBuilder.AddProperty(FieldHandle.ToSharedRef())
			.CustomWidget()
			.NameContent()
			[
				FieldHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(125.0f)
			[
				SNew(SComboButton)
				.OnGetMenuContent_Lambda([InStructPropertyHandle, FieldHandle, bIsTextureName, bIsMaterialParameter]()
				{
					TArray<FName> Options;
					if (bIsTextureName)
					{
						Options = ResolveTypedCustomTextureNames(InStructPropertyHandle);
					}
					else if (bIsMaterialParameter)
					{
						Options = ResolveBindingMaterialParameterNames(InStructPropertyHandle, ECharacterMaterialEditParameterType::Texture);
					}
					else
					{
						Options = ResolveCustomTextureSwitchParameterNames(InStructPropertyHandle);
					}
					Options.Insert(NAME_None, 0);
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					for (const FName Option : Options)
					{
						MenuBuilder.AddMenuEntry(
							Option.IsNone() ? UE::Character::Private::GetNoneText() : FText::FromName(Option),
							FText::GetEmpty(),
							FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([FieldHandle, Option]()
							{
								FieldHandle->SetValue(Option);
							})));
					}
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Text_Lambda([FieldHandle]()
					{
						return UE::Character::Private::GetNameValueText(FieldHandle);
					})
				]
			];
	}
}

#undef LOCTEXT_NAMESPACE
