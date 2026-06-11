// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonModifierStackCustomization.h"

#include "DetailWidgetRow.h"
#include "EntitySkeletalAnimation.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"
#include "VerseModifierStack.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "IContentBrowserSingleton.h"
#include "ScopedTransaction.h"
#include "SkeletalAnimationCustomization.h"
#include "SPositiveActionButton.h"
#include "SSimpleButton.h"
#include "TedsQueryNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "Animation/AnimSequence.h"
#include "Assets/AssetTypes.h"
#include "Context/TedsPickerContextUtil.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "UObject/OverridableManager.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/SEverythingPicker.h"

#define LOCTEXT_NAMESPACE "SkeletonModifierStackCustomization"

void FSkeletonModifierStackCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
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

void FSkeletonModifierStackCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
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
				return FSkeletalAnimationCustomization::MakeSkeletalAnimationPicker(FOnSkeletalAnimationClassPicked::CreateLambda([StackHandle, ModifierStackHandle](TSubclassOf<verse::skeletal_animation> InClass)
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
