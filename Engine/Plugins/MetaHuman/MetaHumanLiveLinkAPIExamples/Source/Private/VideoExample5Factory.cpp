// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample5Factory.h"
#include "VideoExample5Source.h"

#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "VideoExample5"



FText UVideoExample5Factory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "Video Example 5");
}

FText UVideoExample5Factory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "Video Example 5 tooltip");
}

ULiveLinkSourceFactory::EMenuType UVideoExample5Factory::GetMenuType() const
{ 
	return EMenuType::SubPanel; 
}

TSharedPtr<SWidget> UVideoExample5Factory::BuildCreationPanel(FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const
{
	TSharedPtr<SEditableTextBox> Text = SNew(SEditableTextBox);

	return	SNew(SVerticalBox)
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

TSharedPtr<ILiveLinkSource> UVideoExample5Factory::CreateSource(const FString& InConnectionString) const
{
	return MakeShared<FVideoExample5Source>(InConnectionString);
}

#undef LOCTEXT_NAMESPACE
