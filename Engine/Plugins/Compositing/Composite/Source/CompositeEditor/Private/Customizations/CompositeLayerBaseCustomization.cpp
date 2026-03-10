// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerBaseCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"

TSharedRef<IDetailCustomization> FCompositeLayerBaseCustomization::MakeInstance()
{
	return MakeShared<FCompositeLayerBaseCustomization>();
}

void FCompositeLayerBaseCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailLayout.GetObjectsBeingCustomized(Objects);

	if (Objects.Num() > 0)
	{
		if (TStrongObjectPtr<UObject> PinnedObject = Objects[0].Pin())
		{
			DetailLayout.EditCategory("Composite", PinnedObject->GetClass()->GetDisplayNameText());
		}
	}
}
