// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioExample2Factory.h"
#include "AudioExample2Source.h"

#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "AudioExample2"



FText UAudioExample2Factory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "Audio Example 2");
}

FText UAudioExample2Factory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "Audio Example 2 tooltip");
}

ULiveLinkSourceFactory::EMenuType UAudioExample2Factory::GetMenuType() const
{ 
	return EMenuType::SubPanel; 
}

TSharedPtr<SWidget> UAudioExample2Factory::BuildCreationPanel(FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const
{
	TSharedPtr<SEditableTextBox> Text = SNew(SEditableTextBox);

	return  SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			[
				Text.ToSharedRef()
			]
			+SVerticalBox::Slot()
			[
				SNew(SButton)
				.Text(LOCTEXT("Create", "Create"))
				.OnClicked_Lambda([this, InOnLiveLinkSourceCreated, Text]() 
				{ 
					InOnLiveLinkSourceCreated.Execute(CreateSource(Text->GetText().ToString()), Text->GetText().ToString());
					return FReply::Handled();
				})
			];
}

TSharedPtr<ILiveLinkSource> UAudioExample2Factory::CreateSource(const FString& InConnectionString) const
{
	return MakeShared<FAudioExample2Source>(InConnectionString);
}

#undef LOCTEXT_NAMESPACE
