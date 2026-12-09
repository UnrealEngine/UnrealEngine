// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalAnimationCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EntitySkeletalAnimation.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"
#include "VerseModifierStack.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "IContentBrowserSingleton.h"
#include "ScopedTransaction.h"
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
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "UObject/OverridableManager.h"
#include "VersePickerContextUtil.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/SEverythingPicker.h"

#define LOCTEXT_NAMESPACE "SkeletalAnimationCustomization"

void FSkeletalAnimationCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		// TODO: When SEverythingPicker supports asset thumbnails, we should move this to look like an asset picker
		SNew(SComboButton)
		.HasDownArrow(true)
		.OnGetMenuContent_Lambda([PropertyHandle]()
		{
			return MakeSkeletalAnimationPicker(
				FOnSkeletalAnimationClassPicked::CreateLambda([PropertyHandle](TSubclassOf<verse::skeletal_animation> InClass)
				{
					FScopedTransaction Transaction(LOCTEXT("EditAnimation", "Edit Animation"));

					TArray<UObject*> OuterObjects;
					PropertyHandle->GetOuterObjects(OuterObjects);

					PropertyHandle->NotifyPreChange();
					PropertyHandle->EnumerateRawData([InClass, &OuterObjects](void* RawData, const int32 DataIndex, const int32 NumDatas)
					{
						check(NumDatas == OuterObjects.Num());
						UObject** SkeletalAnimation = (UObject**)RawData;
						UObject* Outer = OuterObjects[DataIndex];
						*SkeletalAnimation = NewObject<UObject>(Outer, InClass, NAME_None, RF_Transactional);
						return true;
					});
					PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
					PropertyHandle->NotifyFinishedChangingProperties();
				}));
		})
		.ButtonContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text_Lambda([PropertyHandle]()
			{
				UObject* SkeletalAnimation = nullptr;
				FPropertyAccess::Result Result = PropertyHandle->GetValue(SkeletalAnimation);
				if (SkeletalAnimation != nullptr && Result == FPropertyAccess::Success)
				{
					check(SkeletalAnimation);
					return SkeletalAnimation->GetClass()->GetDisplayNameText();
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

void FSkeletalAnimationCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

TSharedRef<SWidget> FSkeletalAnimationCustomization::MakeSkeletalAnimationPicker(FOnSkeletalAnimationClassPicked OnSkeletalAnimationClassPicked)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* EditorDataStorage = GetMutableDataStorageFeature<ICoreProvider>("EditorDataStorage");
	check(EditorDataStorage);


	return
		SNew(UE::Editor::DataStorage::Picker::SEverythingPicker)
			.WidthOverride(400.0f)
			.HeightOverride(400.0f)
			+ Picker::SEverythingPicker::Context()
			.Label(LOCTEXT("SkelContext", "Skeletal Animations"))
			[
				SNew(UE::Editor::DataStorage::Picker::SVerseTypeListContextView)
					.ScopeRow(UE::Editor::DataStorage::Scope::GetCurrentScope())
					.Query(Queries::Select().Where().All<FVerseTypeInfoTag>().Compile())
					.BaseType(verse::skeletal_animation::StaticClass())
					.ShowBaseType(false) // We don't want verse::skeletal_animation to show up in the picker
					.OnSelectionChanged(Picker::FOnSelectionChanged::CreateLambda([EditorDataStorage, OnSkeletalAnimationClassPicked](const RowHandle Row, ESelectInfo::Type SelectInfo) -> void
						{
							FSlateApplication::Get().DismissAllMenus();

							// Grab the type info column off of your selected type row
							const FTypedElementClassTypeInfoColumn* TypeInfoColumn = EditorDataStorage->GetColumn<FTypedElementClassTypeInfoColumn>(Row);
							if (!TypeInfoColumn)
							{
								return;
							}

							const UClass* SelectedClass = TypeInfoColumn->TypeInfo.Get();
							if (SelectedClass == nullptr || !SelectedClass->IsChildOf<verse::skeletal_animation>())
							{
								return;
							}

							OnSkeletalAnimationClassPicked.ExecuteIfBound(TSubclassOf<verse::skeletal_animation>(const_cast<UClass*>(SelectedClass)));
						}))
					.SearchingEnabled(true)
			];
}

#undef LOCTEXT_NAMESPACE
