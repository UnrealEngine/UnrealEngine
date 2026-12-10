// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModifierStackEntryCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "ModifierCustomization.h"
#include "ScopedTransaction.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackEntry.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ModifierStackEntryCustomization"

void FModifierStackEntryCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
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

void FModifierStackEntryCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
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

	ModifierRow.CustomWidget(/*bShowChildren*/true)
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
			// Resolve the implementation class backing this entry's stack so the picker can be built by
			// the factory registered for that impl type. Use the first object on multi-select.
			TSubclassOf<UVerseModifierStackImpl> ImplClass = nullptr;
			EntryHandle->EnumerateConstRawData([&ImplClass](const void* RawData, const int32 /*DataIndex*/, const int32 /*NumDatas*/)
			{
				const verse::modifier_stack_entry* ModifierStackEntry = (const verse::modifier_stack_entry*)RawData;
				if (const verse::modifier_stack* ModifierStack = Cast<verse::modifier_stack>(ModifierStackEntry->GetOuter()))
				{
					ImplClass = ModifierStack->GetImplClass();
				}
				return false;
			});

			return FModifierCustomization::MakeModifierPicker(ImplClass,
				FOnModifierClassPicked::CreateLambda([EntryHandle, ModifierHandle](UClass* InClass)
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
