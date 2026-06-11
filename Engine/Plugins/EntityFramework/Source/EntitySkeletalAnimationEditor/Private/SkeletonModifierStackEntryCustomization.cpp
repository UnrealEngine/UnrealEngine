// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonModifierStackEntryCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EntitySkeletalAnimation.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailCustomization.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "SkeletalAnimationCustomization.h"
#include "SkeletonModifierStackCustomization.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackEntry.h"
#include "Widgets/Input/SComboButton.h"
#include "Assets/AssetTypes.h"
#include "Misc/EnumerateRange.h"
#include "UObject/ObjectKey.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyBagRepository.h"
#include "VerseVM/VVMNames.h"

#define LOCTEXT_NAMESPACE "SkeletonModifierStackEntryCustomization"

void FSkeletonModifierStackEntryCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNullWidget::NullWidget
	];
}

void FSkeletonModifierStackEntryCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	static const FName ModifierName = ::Verse::Names::VersePropToUEFName(TEXT("Modifier"));
	TSharedPtr<IPropertyHandle> ModifierHandle = PropertyHandle->GetChildHandle(ModifierName);
	if (!ModifierHandle.IsValid())
	{
		return;
	}
	
	TSharedPtr<IPropertyHandle> EntryHandle = PropertyHandle->GetChildHandle(0);
	if (!EntryHandle.IsValid())
	{
		return;
	}
	
	IDetailPropertyRow& ModifierRow = ChildBuilder.AddProperty(ModifierHandle.ToSharedRef());

	ModifierRow.CustomWidget()
	.NameContent()
	[
		ModifierHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		// TODO: When SEverythingPicker supports asset thumbnails, we should move this to look like an asset picker
		SNew(SComboButton)
		.HasDownArrow(true)
		.OnGetMenuContent_Lambda([EntryHandle, ModifierHandle]()
		{
			return FSkeletalAnimationCustomization::MakeSkeletalAnimationPicker(
				FOnSkeletalAnimationClassPicked::CreateLambda([EntryHandle, ModifierHandle](TSubclassOf<verse::skeletal_animation> InClass)
				{
					FScopedTransaction Transaction(LOCTEXT("EditModifier", "Edit Modifier"));

					ModifierHandle->NotifyPreChange();
					EntryHandle->EnumerateRawData([InClass](void* RawData, const int32 DataIndex, const int32 NumDatas)
					{
						verse::modifier_stack_entry* ModifierStackEntry = (verse::modifier_stack_entry*)RawData;
						verse::modifier_stack* ModifierStack = CastChecked<verse::modifier_stack>(ModifierStackEntry->GetOuter());
						ModifierStack->EditModifierForEditor(ModifierStackEntry, InClass);
						return true;
					});
					ModifierHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
					ModifierHandle->NotifyFinishedChangingProperties();
				}));
		})
		.ButtonContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text_Lambda([ModifierHandle]()
			{
				UObject* Modifier = nullptr;
				FPropertyAccess::Result Result = ModifierHandle->GetValue(Modifier);
				if (Modifier != nullptr && Result == FPropertyAccess::Success)
				{
					check(Modifier);
					return Modifier->GetClass()->GetDisplayNameText();
				}
				else if (Result == FPropertyAccess::MultipleValues)
				{
					return LOCTEXT("MultipleValues", "Multiple Values");
				}

				return LOCTEXT("None", "None");
			})
		]
	];
}

#undef LOCTEXT_NAMESPACE