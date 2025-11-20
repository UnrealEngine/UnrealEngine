// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositePassBaseCustomization.h"

#include "DetailLayoutBuilder.h"
#include "Passes/CompositePassBase.h"

#define LOCTEXT_NAMESPACE "FCompositePassBaseCustomization"

TSharedRef<IDetailCustomization> FCompositePassBaseCustomization::MakeInstance()
{
	return MakeShared<FCompositePassBaseCustomization>();
}

void FCompositePassBaseCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailLayout.GetObjectsBeingCustomized(Objects);

	// Rename the bIsEnabled property to specify the type of pass being enabled/disabled. If multiple passes are displayed at once, show "Enable All Passes"
	FText ObjectTypeName = FText::GetEmpty();
	if (Objects.Num() == 1)
	{
		if (TStrongObjectPtr<UObject> PinnedObject = Objects[0].Pin())
		{
			ObjectTypeName = PinnedObject->GetClass()->GetDisplayNameText();
		}
	}
	else if (Objects.Num() > 1)
	{
		ObjectTypeName = LOCTEXT("AllPassesLabel", "All Passes");
	}
	
	TSharedPtr<IPropertyHandle> EnabledHandle = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UCompositePassBase, bIsEnabled));
	DetailLayout.EditDefaultProperty(EnabledHandle)->DisplayName(FText::Format(LOCTEXT("PassEnabledLabelFormat", "Enable {0}"), ObjectTypeName));
}

#undef LOCTEXT_NAMESPACE