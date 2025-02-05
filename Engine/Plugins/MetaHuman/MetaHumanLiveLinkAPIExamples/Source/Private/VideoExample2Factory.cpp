// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample2Factory.h"
#include "VideoExample2Source.h"

#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "VideoExample2"



FText UVideoExample2Factory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "Video Example 2");
}

FText UVideoExample2Factory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "Video Example 2 tooltip");
}

ULiveLinkSourceFactory::EMenuType UVideoExample2Factory::GetMenuType() const
{ 
	return EMenuType::SubPanel; 
}

TSharedPtr<SWidget> UVideoExample2Factory::BuildCreationPanel(FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const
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

TSharedPtr<ILiveLinkSource> UVideoExample2Factory::CreateSource(const FString& InConnectionString) const
{
	return MakeShared<FVideoExample2Source>(InConnectionString);
}

#undef LOCTEXT_NAMESPACE
