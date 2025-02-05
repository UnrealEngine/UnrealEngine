// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoLiveLinkSourceCustomization.h"
#include "MetaHumanVideoLiveLinkSourceSettings.h"
#include "MetaHumanVideoLiveLinkSubjectSettings.h"
#include "MetaHumanMediaSourceWidget.h"

#include "UObject/Package.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SEditableTextBox.h"

#define LOCTEXT_NAMESPACE "MetaHumanVideoLiveLinkSource"



TSharedRef<IDetailCustomization> FMetaHumanVideoLiveLinkSourceCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanVideoLiveLinkSourceCustomization>();
}

void FMetaHumanVideoLiveLinkSourceCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);

	check(Objects.Num() == 1);
	UMetaHumanVideoLiveLinkSourceSettings* Settings = Cast<UMetaHumanVideoLiveLinkSourceSettings>(Objects[0]);

	// Return if some derived class of the settings has already applied customization
	TArray<FName> CategoryNames;
	InDetailBuilder.GetCategoryNames(CategoryNames);
	if (CategoryNames.Contains("Create"))
	{
		return;
	}

	MediaSource = SNew(SMetaHumanMediaSourceWidget, SMetaHumanMediaSourceWidget::EMediaType::Video);

	SubjectName = SNew(SEditableTextBox).MinDesiredWidth(140);

	IDetailCategoryBuilder& CreateCategory = InDetailBuilder.EditCategory("Create", LOCTEXT("Create", "Create"), ECategoryPriority::Important);

	CreateCategory.AddCustomRow(LOCTEXT("Create", "Create"))
		.WholeRowContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MediaSource.ToSharedRef()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(5, 0)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.MinDesiredWidth(140)
					.Text(LOCTEXT("SubjectName", "Subject name"))
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					SubjectName.ToSharedRef()
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(5)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("Connect", "Connect"))
					.IsEnabled_Lambda([this]()
					{
						return MediaSource->CanCreate();
					})
					.OnClicked_Lambda([this, Settings]()
					{
						UMetaHumanVideoLiveLinkSubjectSettings *SubjectSettings = NewObject<UMetaHumanVideoLiveLinkSubjectSettings>(GetTransientPackage());
						SubjectSettings->Setup();
						SubjectSettings->MediaSourceCreateParams = MediaSource->GetCreateParams();

						Settings->RequestSubjectCreation(SubjectName->GetText().IsEmpty() ? MediaSource->GetCreateParams().VideoName : SubjectName->GetText().ToString(), SubjectSettings);

						return FReply::Handled();
					})
				]
			]
		];
}

#undef LOCTEXT_NAMESPACE
