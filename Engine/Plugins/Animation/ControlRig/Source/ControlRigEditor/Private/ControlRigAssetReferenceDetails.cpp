// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigAssetReferenceDetails.h"

#include "ContentBrowserModule.h"
#include "ControlRigBlueprintLegacy.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IContentBrowserSingleton.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyCustomizationHelpers.h"
#include "SControlRigAssetReferencePicker.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ControlRigAssetReferenceDetails"

void FControlRigAssetReferenceDetails::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InStructCustomizationUtils)
{
	WeakStructPropertyHandle = InStructPropertyHandle;
	
	FProperty* Property = InStructPropertyHandle->GetProperty();
	if (FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		if (StructProperty->Struct == FControlRigAssetStrongReference::StaticStruct())
		{
			bPropertyIsStrongReference = true;
		}
		else if (StructProperty->Struct == FControlRigAssetSoftReference::StaticStruct())
		{
			bPropertyIsStrongReference = false;
		}
		else
		{
			return;
		}
	}
	else
	{
		return;
	}
	
	void* StructData = nullptr;
	const FPropertyAccess::Result Result = InStructPropertyHandle->GetValueData(StructData);
	if(Result == FPropertyAccess::Success)
	{
		check(StructData);
		if (bPropertyIsStrongReference)
		{
			FControlRigAssetStrongReference* StrongReference = static_cast<FControlRigAssetStrongReference*>(StructData);
			SelectedSource = StrongReference->Get();
		}
		else
		{
			FControlRigAssetSoftReference* SoftReference = static_cast<FControlRigAssetSoftReference*>(StructData);
			SelectedSource = *SoftReference;
		}
	}
	
	//RefreshFilteredEntries();

	InHeaderRow
		.NameContent()
		[
			SNew(STextBlock)
				.Text(LOCTEXT("ControlRigAssetReference", "Control Rig Asset Reference"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		.HAlign(HAlign_Fill)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SAssignNew(ComboButton, SComboButton)
					.OnGetMenuContent(this, &FControlRigAssetReferenceDetails::MakeComboMenuContent)
					//.OnComboBoxOpened(this, &FControlRigAssetReferenceDetails::OnComboBoxOpened)
					.ButtonContent()
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
							{
								return SControlRigAssetReferencePicker::GetDisplayName(SelectedSource);
							})
					]
			]

			+SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(EHorizontalAlignment::HAlign_Right)
			[
				PropertyCustomizationHelpers::MakeBrowseButton(FSimpleDelegate::CreateSP(this, &FControlRigAssetReferenceDetails::OnBrowseToAssetClicked))
			]
		];
}

void FControlRigAssetReferenceDetails::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& InStructBuilder, IPropertyTypeCustomizationUtils& InStructCustomizationUtils)
{
	if (InStructPropertyHandle->IsValidHandle())
	{
		// only fill the children if the blueprint cannot be found
		{
			uint32 NumChildren = 0;
			InStructPropertyHandle->GetNumChildren(NumChildren);

			for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ChildIndex++)
			{
				InStructBuilder.AddProperty(InStructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef());
			}
		}
	}
}

TSharedRef<SWidget> FControlRigAssetReferenceDetails::MakeComboMenuContent()
{
	return SNew(SControlRigAssetReferencePicker)
		.OnSelectionChanged_Lambda([this](FControlRigAssetSoftReference InReference)
			{
				if (WeakStructPropertyHandle.IsValid())
				{
					void* StructData = nullptr;
					const FPropertyAccess::Result Result = WeakStructPropertyHandle.Pin()->GetValueData(StructData);
					if(Result == FPropertyAccess::Success)
					{
						check(StructData);
						if (bPropertyIsStrongReference)
						{
							FControlRigAssetStrongReference* Data = static_cast<FControlRigAssetStrongReference*>(StructData);
							*Data = InReference.LoadStrongReference();
						}
						else
						{
							FControlRigAssetSoftReference* Data = static_cast<FControlRigAssetSoftReference*>(StructData);
							*Data = InReference;
						}
						if (ComboButton.IsValid())
						{
							ComboButton->SetIsOpen(false);
						}
					}
				}
				SelectedSource = InReference;
				if (TSharedPtr<IPropertyHandle> PropertyHandle = WeakStructPropertyHandle.Pin())
				{
					PropertyHandle->NotifyPreChange();
					
					void* StructData = nullptr;
					const FPropertyAccess::Result Result = PropertyHandle->GetValueData(StructData);
					if(Result == FPropertyAccess::Success)
					{
						check(StructData);
						if (bPropertyIsStrongReference)
						{
							FControlRigAssetStrongReference* Data = static_cast<FControlRigAssetStrongReference*>(StructData);
							*Data = InReference.LoadStrongReference();
						}
						else
						{
							FControlRigAssetSoftReference* Data = static_cast<FControlRigAssetSoftReference*>(StructData);
							*Data = InReference;
						}
					}

					PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
					PropertyHandle->NotifyFinishedChangingProperties();
				}
			});
}

void FControlRigAssetReferenceDetails::OnBrowseToAssetClicked() const
{
	if (SelectedSource.IsValid())
	{
		const FSoftObjectPath SoftObjectPath = SelectedSource.ToSoftObjectPath();

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		FAssetData SelectedAsset = AssetRegistry.GetAssetByObjectPath(SoftObjectPath.GetWithoutSubPath());
		if (!SelectedAsset.IsValid())
		{
			SelectedAsset = AssetRegistry.GetAssetByObjectPath(SelectedSource.LoadStrongReference().GetEditorAsset());
		}
		
		IContentBrowserSingleton& ContentBrowserSingleton = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
		ContentBrowserSingleton.SyncBrowserToAssets({SelectedAsset});
	}
}

#undef LOCTEXT_NAMESPACE
