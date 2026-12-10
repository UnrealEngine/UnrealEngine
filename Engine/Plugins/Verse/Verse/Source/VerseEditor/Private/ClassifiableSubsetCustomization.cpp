// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ClassifiableSubsetCustomization.h"

#include "ClassifiableSubset.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Delegates/Delegate.h"
#include "DetailWidgetRow.h"
#include "Framework/Application/SlateApplication.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "SolarisEditorUtils.h"
#include "UObject/OverridableManager.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h" 
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ClassififableSubsetCustomization"

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
static bool GClassifiableSubsetClassPickerShowEpicInternalClasses = false;
static FAutoConsoleVariableRef CClassifiableSubsetClassPickerShowEpicInternalClasses(
	TEXT("Verse.ClassifiableSubset.ShowEpicInternalClasses"),
	GClassifiableSubsetClassPickerShowEpicInternalClasses,
	TEXT("If true epic internal classes are shown in the class selection UI.\n"),
	ECVF_Default);
#else
static const bool GClassifiableSubsetClassPickerShowEpicInternalClasses = false;
#endif

namespace ClassifiableSubsetCustomization
{
	static verse::classifiable_subset* GetEditableClassifiableSubsetFromPropertyHandle(const TSharedRef<IPropertyHandle>& PropertyHandle)
	{
		UObject* PropertyValue = nullptr;
		FObjectProperty* ObjectProperty = CastField<FObjectProperty>(PropertyHandle->GetProperty());
		if (ObjectProperty && ObjectProperty->PropertyClass->IsChildOf<verse::classifiable_subset>())
		{
			PropertyHandle->GetValue(PropertyValue);
		}

		return static_cast<verse::classifiable_subset*>(PropertyValue);
	}
} // namespace ClassifiableSubsetCustomization

class ClassifiableSubsetClassFilter : public IClassViewerFilter
{
public:
	ClassifiableSubsetClassFilter(const UClass& InBaseClass)
	: BaseClass(InBaseClass)
	{
	}

	virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef< FClassViewerFilterFuncs > InFilterFuncs) override
	{
		if (InClass == nullptr || InClass->IsChildOf(&BaseClass) == false || InClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Hidden | CLASS_HideDropDown))
		{
			return false;
		}

		// Here we should really evaluate if the place where this property exists should have access to InClass or not based on verse paths, protection levels etc. Right now we do not have tools to evaluate such a thing though so we let it be limited to epic_internal guarding only. 
		const UVerseClass* InVerseClass = Cast<UVerseClass>(InClass);
		if (InVerseClass != nullptr && (InVerseClass->IsEpicInternal() || InVerseClass->IsConstructorEpicInternal()) && !(FSolarisEditorUtils::ShouldShowEpicDeveloperModeForCurrentProject() || GClassifiableSubsetClassPickerShowEpicInternalClasses))
		{
			return false;
		}

		return true;
	}

	virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const TSharedRef< const IUnloadedBlueprintData > InUnloadedClassData, TSharedRef< FClassViewerFilterFuncs > InFilterFuncs) override
	{
		return false;
	}

private:
	const UClass& BaseClass;
}; // ClassifiableSubsetClassFilter

void FClassifiableSubsetCustomization::PreElementsChange(verse::classifiable_subset* EditableClassifiableSubset)
{
	check(EditableClassifiableSubset);
	EditableClassifiableSubset->Modify();

	static const FName ElementsPropertyName = Verse::Names::VersePropToUEFName(GET_MEMBER_NAME_STRING_CHECKED(verse::classifiable_subset, Elements));

	FMapProperty* ElementsProperty = FindFProperty<FMapProperty>(verse::classifiable_subset::StaticClass(), ElementsPropertyName);
	check(ElementsProperty);
	FEditPropertyChain PropertyChain;
	PropertyChain.AddHead(ElementsProperty);
	PropertyChain.SetActiveMemberPropertyNode(ElementsProperty);

	EditableClassifiableSubset->PreEditChange(PropertyChain);
}

void FClassifiableSubsetCustomization::PostElementsChange(verse::classifiable_subset* EditableClassifiableSubset)
{
	check(EditableClassifiableSubset);

	static const FName ElementsPropertyName = Verse::Names::VersePropToUEFName(GET_MEMBER_NAME_STRING_CHECKED(verse::classifiable_subset, Elements));

	FMapProperty* ElementsProperty = FindFProperty<FMapProperty>(verse::classifiable_subset::StaticClass(), ElementsPropertyName);
	check(ElementsProperty);

	FPropertyChangedEvent ChangedEvent(ElementsProperty, EPropertyChangeType::ValueSet);
	EditableClassifiableSubset->PostEditChangeProperty(ChangedEvent);
	EditableClassifiableSubset->MarkPackageDirty();
}

void FClassifiableSubsetCustomization::OnClassPicked(UClass* PickedClass)
{
	CurrentlyPickedClass = PickedClass;
}

void FClassifiableSubsetCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	verse::classifiable_subset* EditableClassifiableSubset = ClassifiableSubsetCustomization::GetEditableClassifiableSubsetFromPropertyHandle(PropertyHandle);
	check(EditableClassifiableSubset);

	HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SHorizontalBox)

			////////////////////////////////////////////////////////////////
			// `Add element` button impl
			////////////////////////////////////////////////////////////////

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4, 0)
			[
				SNew(SComboButton)
				.Method(EPopupMethod::UseCurrentWindow)
				.MenuPlacement(MenuPlacement_AboveAnchor)
				.ButtonContent()
				[
					SNew(STextBlock).Text(LOCTEXT("ClassifiableSubsetCustomization_add_element", "Add element"))
				]
				.OnGetMenuContent_Lambda([this, &CustomizationUtils, EditableClassifiableSubset]
				{
					FClassViewerModule& ClassViewerModule =
						FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");

					FClassViewerInitializationOptions ViewOptions;
					ViewOptions.Mode = EClassViewerMode::ClassPicker;
					ViewOptions.DisplayMode = EClassViewerDisplayMode::TreeView;
					ViewOptions.bAllowViewOptions = false;
					ViewOptions.NameTypeToDisplay = EClassViewerNameTypeToDisplay::DisplayName;
					ViewOptions.bShowNoneOption = false;
					ViewOptions.bShowObjectRootClass = false;
					ViewOptions.bExpandAllNodes = true;
					ViewOptions.InitiallySelectedClass = CurrentlyPickedClass;
					ViewOptions.bShowDefaultClasses = false;

					TSharedPtr<ClassifiableSubsetClassFilter> Filter = MakeShareable(new ClassifiableSubsetClassFilter(*BaseType));
					ViewOptions.ClassFilters.Add(Filter.ToSharedRef());

					TSharedRef<SWidget> ClassPicker =
						ClassViewerModule.CreateClassViewer(ViewOptions,
							FOnClassPicked::CreateSP(this, &FClassifiableSubsetCustomization::OnClassPicked));

					return SNew(SBorder)
						.Padding(8)
						[
							////////////////////////////////////////////////////////////////
							// `Class picker` panel
							////////////////////////////////////////////////////////////////

							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
							[
								ClassPicker
							]

							////////////////////////////////////////////////////////////////
							// `Add` button for adding the selected class
							////////////////////////////////////////////////////////////////
							
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
							[
								SNew(SButton)
								.Text(LOCTEXT("ClassifiableSubsetCustomization_add", "Add"))
								.OnClicked_Lambda([this, &CustomizationUtils, EditableClassifiableSubset, &ClassPicker]
								{
									if (this->CurrentlyPickedClass != nullptr)
									{
										FScopedTransaction Transaction(LOCTEXT("RemoveClassifiableSubsetElement_transaction_add", "Add an element to classifiable_subset"));
										PreElementsChange(EditableClassifiableSubset);

										verse::classifiable_subset::ElementKeyMap NewElements = EditableClassifiableSubset->Elements.Get();
										TNonNullPtr<verse::classifiable_subset_key> NewKey = NewObject<verse::classifiable_subset_key>(EditableClassifiableSubset, NAME_None, RF_Transactional);
										TNonNullPtr<UObject> NewValue = NewObject<UObject>(EditableClassifiableSubset, this->CurrentlyPickedClass, NAME_None, RF_Transactional);

										NewElements.Add(NewKey, FVerseValue(NewValue));
										EditableClassifiableSubset->Elements.Init(NewElements, EditableClassifiableSubset);

										if (FOverridableManager::Get().IsEnabled(EditableClassifiableSubset))
										{
											FOverridableManager::Get().OverrideAllObjectProperties(EditableClassifiableSubset);
										}

										PostElementsChange(EditableClassifiableSubset);
										CustomizationUtils.GetPropertyUtilities()->ForceRefresh();
									}

									return FReply::Handled();
								})
							]
						];
				})
			]

			////////////////////////////////////////////////////////////////
			// `Clear` button impl
			////////////////////////////////////////////////////////////////

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("ClassifiableSubsetCustomization_clear", "Clear"))
				.OnClicked_Lambda([PropertyHandle, &CustomizationUtils, EditableClassifiableSubset]()
				{
					if (EditableClassifiableSubset->Elements.Get().Num() > 0)
					{
						FScopedTransaction Transaction(LOCTEXT("ClassifiableSubsetElement_transaction_clear", "Clear classifiable_subset elements"));
						PreElementsChange(EditableClassifiableSubset);

						EditableClassifiableSubset->Elements.Init(verse::classifiable_subset::ElementKeyMap(), EditableClassifiableSubset);

						if (FOverridableManager::Get().IsEnabled(EditableClassifiableSubset))
						{
							FOverridableManager::Get().OverrideAllObjectProperties(EditableClassifiableSubset);
						}

						PostElementsChange(EditableClassifiableSubset);
						CustomizationUtils.GetPropertyUtilities()->ForceRefresh();
					}

					return FReply::Handled();
				})
			]

			////////////////////////////////////////////////////////////////
			// `Reset` button impl
			////////////////////////////////////////////////////////////////

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("ClassifiableSubsetCustomization_reset", "Reset"))
				.OnClicked_Lambda([PropertyHandle, &CustomizationUtils, EditableClassifiableSubset]()
				{
					FObjectProperty* Property = CastField<FObjectProperty>(PropertyHandle->GetProperty());
					check(Property);
					const UClass* OwningClass = PropertyHandle->GetOuterBaseClass();
					check(OwningClass);
					UObject* DefaultOwningClassObject = OwningClass->GetDefaultObject();
					check(DefaultOwningClassObject);

					void* DefaultValueClassifiableSubsetMemberAddr = Property->ContainerPtrToValuePtr<void>(DefaultOwningClassObject);
					verse::classifiable_subset* DefaultValueClassifiableSubset = CastChecked<verse::classifiable_subset>(Property->GetPropertyValue(DefaultValueClassifiableSubsetMemberAddr));

					FScopedTransaction Transaction(LOCTEXT("ClassifiableSubsetElement_transaction_reset", "Reset classifiable_subset elements to default"));
					PreElementsChange(EditableClassifiableSubset);

					EditableClassifiableSubset->Elements.Init(DefaultValueClassifiableSubset->Elements, EditableClassifiableSubset);

					if (FOverridableManager::Get().IsEnabled(EditableClassifiableSubset))
					{
						FOverridableManager::Get().ClearOverrides(EditableClassifiableSubset);
					}

					PostElementsChange(EditableClassifiableSubset);
					CustomizationUtils.GetPropertyUtilities()->ForceRefresh();

					return FReply::Handled();
				})
			]
		];
}

void FClassifiableSubsetCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	verse::classifiable_subset* EditableClassifiableSubset = ClassifiableSubsetCustomization::GetEditableClassifiableSubsetFromPropertyHandle(PropertyHandle);
	check(EditableClassifiableSubset);

	for (auto& KeyValue : EditableClassifiableSubset->Elements.Get())
	{
		if (ensure(KeyValue.Value.IsInitialized()) == false)
		{
			continue;
		}

		if (ensure(KeyValue.Value.IsUObject()) == false)
		{
			continue;
		}

		verse::classifiable_subset_key* Key = KeyValue.Key;
		TNonNullPtr<UObject> Value = KeyValue.Value.AsUObjectChecked();
		const UClass* ElementClass = Value->GetClass();
		check(ElementClass);

		ChildBuilder.AddCustomRow(LOCTEXT("ClassifiableSubsetCustomization_elements_row", "ClassifiableSubset Elements"))
			.NameContent()
			[
				PropertyHandle->CreatePropertyNameWidget(ElementClass->GetDisplayNameText(), FText::FromString(ElementClass->GetName()))
			]
			.ValueContent()
			[
				SNew(SButton)
				.Text(LOCTEXT("ClassifiableSubsetCustomization_remove", "Remove"))
				.OnClicked_Lambda([PropertyHandle, &CustomizationUtils, Key, EditableClassifiableSubset]()
				{
					verse::classifiable_subset::ElementKeyMap NewElements = EditableClassifiableSubset->Elements.Get();
					if (NewElements.Remove(Key) > 0)
					{
						FScopedTransaction Transaction(LOCTEXT("ClassifiableSubsetElement_transaction_remove", "Remove classifiable_subset element"));
						PreElementsChange(EditableClassifiableSubset);

						EditableClassifiableSubset->Elements.Init(MoveTemp(NewElements), EditableClassifiableSubset);

						if (FOverridableManager::Get().IsEnabled(EditableClassifiableSubset))
						{
							FOverridableManager::Get().ClearOverrides(EditableClassifiableSubset);
						}

						PostElementsChange(EditableClassifiableSubset);
						CustomizationUtils.GetPropertyUtilities()->ForceRefresh();
					}

					return FReply::Handled();
				})
			];
	}
}

#undef LOCTEXT_NAMESPACE

