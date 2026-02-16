// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionViews.h"

#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "Internationalization/Internationalization.h"
#include "Misc/AssertionMacros.h"
#include "SubsonicEventCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicEventCollectionViews)

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	void FCollectionPropertyCustomizationBase::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
	{
		// Only supports modifying a single collection at a time
		TArray<TWeakObjectPtr<UObject>> Objects;
		DetailLayout.GetObjectsBeingCustomized(Objects);
		if (Objects.Num() == 1 && Objects.Last().IsValid())
		{
			if (USubsonicEventCollectionViewBase* View = CastChecked<USubsonicEventCollectionViewBase>(Objects.Last()))
			{
				TSharedPtr<IPropertyHandle> DefinitionHandle = DetailLayout.AddObjectPropertyData(
					TArray<UObject*> { View->GetCollection() },
					USubsonicEventCollection::GetDefinitionPropertyName());

				if (DefinitionHandle.IsValid())
				{
					const FText CategoryDisplayName = HeaderName.IsEmptyOrWhitespace() ? FText::FromName(PropertyName) : HeaderName;
					TSharedPtr<IPropertyHandle> ChildProperty = DefinitionHandle->GetChildHandle(PropertyName);
					if (ChildProperty.IsValid())
					{
						IDetailCategoryBuilder& Category = DetailLayout.EditCategory(PropertyName, CategoryDisplayName);
						Category.InitiallyCollapsed(false);
						Category.AddProperty(ChildProperty);
					}
				}
			}
		}
	}

	FCollectionParametersDetailCustomization::FCollectionParametersDetailCustomization()
	{
		PropertyName = FSubsonicEventCollectionDefinition::GetParametersPropertyName();
		HeaderName = LOCTEXT("ParametersDetails_DisplayName", "Parameters");
	}

	FCollectionEventsDetailCustomization::FCollectionEventsDetailCustomization()
	{
		PropertyName = FSubsonicEventCollectionDefinition::GetEventsPropertyName();
		HeaderName = LOCTEXT("EventsDetails_DisplayName", "Events");
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE // "SubsonicEditor"
