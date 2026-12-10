// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModifierStackCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "ModifierCustomization.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SPositiveActionButton.h"
#include "SSimpleButton.h"
#include "Styling/AppStyle.h"
#include "VerseModifierStack.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "ModifierStackCustomization"

void FModifierStackCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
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

void FModifierStackCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	TSharedPtr<IPropertyHandle> ModifierStackHandle = PropertyHandle->GetChildHandle(0);
	check(ModifierStackHandle.IsValid());

	static const FName StackName = ::Verse::Names::VersePropToUEFName(TEXT("Entries"));
	TSharedPtr<IPropertyHandle> StackHandle = PropertyHandle->GetChildHandle(StackName);
	check(StackHandle.IsValid());
	IDetailPropertyRow& StackRow = ChildBuilder.AddProperty(StackHandle.ToSharedRef());
	StackRow.ShowPropertyButtons(false);

	TSharedPtr<IPropertyHandleArray> StackArrayHandle = StackHandle->AsArray();
	StackArrayHandle->SetOnCanItemChange(FCanPropertyItemChange::CreateLambda([](EPropertyChangeType::Type InChangeType, int32 InIndex) -> FCanPropertyItemChangeRetType
	{
		if (InChangeType == EPropertyChangeType::Duplicate)
		{
			return MakeError(LOCTEXT("CannotDuplicate", "Cannot duplicate modifier stack entries"));
		}

		const bool bIsInsertingModifier = (InChangeType == EPropertyChangeType::ArrayAdd) && (InIndex != -1);
		if (bIsInsertingModifier)
		{
			return MakeError(LOCTEXT("CannotInsert", "Cannot insert modifier stack entries"));
		}

		return MakeValue(true);
	}));

	StackRow.CustomWidget(true)
	.NameContent()
	[
		StackHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.0f, 0.0f)
		[
			SNew(SPositiveActionButton)
			.Text(LOCTEXT("AddModifier", "Add Modifier"))
			.OnGetMenuContent_Lambda([this, StackHandle, ModifierStackHandle]()
			{
				// Resolve the implementation class backing this stack so the picker can be built by the
				// factory registered for that impl type. Use the first object on multi-select.
				TSubclassOf<UVerseModifierStackImpl> ImplClass = nullptr;
				ModifierStackHandle->EnumerateConstRawData([&ImplClass](const void* RawData, const int32 /*DataIndex*/, const int32 /*NumDatas*/)
				{
					const verse::modifier_stack* ModifierStack = (const verse::modifier_stack*)RawData;
					ImplClass = ModifierStack->GetImplClass();
					return false;
				});

				return FModifierCustomization::MakeModifierPicker(ImplClass, FOnModifierClassPicked::CreateLambda([StackHandle, ModifierStackHandle](UClass* InClass)
				{
					FScopedTransaction Transaction(LOCTEXT("AddModifier", "Add Modifier"));

					TSharedPtr<IPropertyHandleArray> StackArrayHandle = StackHandle->AsArray();
					FPropertyHandleItemAddResult Result = StackArrayHandle->AddItem();
					if (Result.GetAccessResult() != FPropertyAccess::Fail)
					{
						TSharedPtr<IPropertyHandle> ElementHandle;
						uint32 NumElements = 0;
						if(StackArrayHandle->GetNumElements(NumElements) == FPropertyAccess::Success && NumElements > 0)
						{
							ElementHandle = StackArrayHandle->GetElement(NumElements - 1);
						}

						if (ElementHandle.IsValid())
						{
							ElementHandle->NotifyPreChange();
						}
						ModifierStackHandle->EnumerateRawData([InClass, &Result](void* RawData, const int32 DataIndex, const int32 NumDatas)
						{
							verse::modifier_stack* ModifierStack = (verse::modifier_stack*)RawData;
							ModifierStack->SetupNewModifiersForEditor(InClass);
							return true;
						});
						if (ElementHandle.IsValid())
						{
							ElementHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
							ElementHandle->NotifyFinishedChangingProperties();
						}
					}
				}));
			})
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.0f, 0.0f)
		[
			SNew(SSimpleButton)
			.Icon(FAppStyle::GetBrush("Icons.Delete"))
			.OnClicked_Lambda([StackHandle]()
			{
				FScopedTransaction Transaction(LOCTEXT("ClearModifiers", "Clear Modifiers"));

				TSharedPtr<IPropertyHandleArray> StackArrayHandle = StackHandle->AsArray();
				StackArrayHandle->EmptyArray();
				return FReply::Handled();
			})
		]
	];
}

#undef LOCTEXT_NAMESPACE
