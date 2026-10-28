// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicNameCustomization.h"

#include "DetailWidgetRow.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"
#include "SSubsonicNameSelector.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicEventCollectionViews.h"
#include "SubsonicNameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"


namespace UE::Subsonic::Editor
{
	namespace NameCustomizationPrivate
	{
		constexpr float MinValueWidth = 150.0f;

		// The view the Event Tree's Inspector shows, or null for a row shown anywhere else.
		USubsonicEventTreeDetailsView* FindEventTreeView(IPropertyTypeCustomizationUtils& Utils)
		{
			const TSharedPtr<IPropertyUtilities> PropertyUtilities = Utils.GetPropertyUtilities();
			if (!PropertyUtilities.IsValid())
			{
				return nullptr;
			}

			for (const TWeakObjectPtr<UObject>& Object : PropertyUtilities->GetSelectedObjects())
			{
				if (USubsonicEventTreeDetailsView* View = Cast<USubsonicEventTreeDetailsView>(Object.Get()))
				{
					return View;
				}
			}

			return nullptr;
		}
	} // namespace NameCustomizationPrivate

	bool FSubsonicNameTypeIdentifier::IsPropertyTypeCustomized(const IPropertyHandle& PropertyHandle) const
	{
		return PropertyHandle.HasMetaData(NameTypes::MetaDataKey);
	}

	TSharedRef<IPropertyTypeCustomization> FSubsonicNameCustomization::MakeInstance()
	{
		return MakeShared<FSubsonicNameCustomization>();
	}

	void FSubsonicNameCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace NameCustomizationPrivate;

		HeaderRow.FilterString(PropertyHandle->GetPropertyDisplayName());
		HeaderRow.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		];

		USubsonicEventTreeDetailsView* View = FindEventTreeView(Utils);
		USubsonicEventCollection* Collection = View ? View->GetCollection() : nullptr;
		if (!Collection || View->ActionIndex == INDEX_NONE)
		{
			HeaderRow.ValueContent()
			[
				PropertyHandle->CreatePropertyValueWidget()
			];
			return;
		}

		const FName NameType(*PropertyHandle->GetMetaData(NameTypes::MetaDataKey));
		const TWeakObjectPtr<USubsonicEventCollection> WeakCollection(Collection);

		// A rename reaches only the collection's own events, so an inherited action would keep the name it renamed.
		SSubsonicNameSelector::FOnNameRenamed OnNameRenamed;
		if (Collection->GetDefinition().GetEvents().Contains(View->Event))
		{
			OnNameRenamed = SSubsonicNameSelector::FOnNameRenamed::CreateLambda([WeakCollection, NameType](FName OldName, FName NewName)
			{
				if (USubsonicEventCollection* RenamedCollection = WeakCollection.Get())
				{
					NameTypes::RenameName(*RenamedCollection, NameType, OldName, NewName);
				}
			});
		}

		HeaderRow.ValueContent()
		.MinDesiredWidth(MinValueWidth)
		[
			SNew(SSubsonicNameSelector)
			.NameType(NameType)
			.SelectedName_Lambda([PropertyHandle]()
			{
				FName CurrentName;
				PropertyHandle->GetValue(CurrentName);
				return CurrentName;
			})
			.OnGetNames_Lambda([WeakCollection, NameType]()
			{
				const USubsonicEventCollection* NamedCollection = WeakCollection.Get();
				return NamedCollection ? NameTypes::GetNamesToOffer(*NamedCollection, NameType) : TArray<FName>();
			})
			.OnNameCommitted_Lambda([PropertyHandle, NameType](FName NewName)
			{
				FName CurrentName;
				if (PropertyHandle->GetValue(CurrentName) != FPropertyAccess::Success || !CurrentName.IsEqual(NewName, ENameCase::CaseSensitive))
				{
					PropertyHandle->SetValue(NewName);
				}

				NameTypes::NoteNameUsed(NameType, NewName);
			})
			.OnNameRenamed(OnNameRenamed)
		];
	}

	void FSubsonicNameCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
	}
} // namespace UE::Subsonic::Editor
