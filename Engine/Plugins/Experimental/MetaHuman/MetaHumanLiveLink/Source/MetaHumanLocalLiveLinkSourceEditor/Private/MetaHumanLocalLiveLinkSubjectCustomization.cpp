// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLocalLiveLinkSubjectCustomization.h"
#include "MetaHumanLocalLiveLinkSubjectSettings.h"
#include "MetaHumanLocalLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanLocalLiveLinkSubject.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"

#include "Widgets/Input/SButton.h"

#define LOCTEXT_NAMESPACE "MetaHumanLocalLiveLinkSource"



TSharedRef<IDetailCustomization> FMetaHumanLocalLiveLinkSubjectCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanLocalLiveLinkSubjectCustomization>();
}

void FMetaHumanLocalLiveLinkSubjectCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);

	check(Objects.Num() == 1);
	UMetaHumanLocalLiveLinkSubjectSettings* Settings = Cast<UMetaHumanLocalLiveLinkSubjectSettings>(Objects[0]);

	if (!Settings->bHasSubject)
	{
		return;
	}

	// Only create the monitor widget if derived class of the settings has not already created it
	TArray<FName> CategoryNames;
	InDetailBuilder.GetCategoryNames(CategoryNames);
	if (!CategoryNames.Contains("Monitor"))
	{
		IDetailCategoryBuilder& MonitorCategory = InDetailBuilder.EditCategory("Monitor", LOCTEXT("Monitor", "Monitor"), ECategoryPriority::Important);

		MonitorCategory.AddCustomRow(LOCTEXT("Monitor", "Monitor"))
			.WholeRowContent()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SMetaHumanLocalLiveLinkSubjectMonitorWidget, Settings)
				]
			];
	}

	IDetailCategoryBuilder& RemoveCategory = InDetailBuilder.EditCategory("Remove", LOCTEXT("Remove", "Remove"), ECategoryPriority::Important);

	RemoveCategory.AddCustomRow(LOCTEXT("Remove", "Remove"))
		.WholeRowContent()
		[
			SNew(SButton)
			.Text(LOCTEXT("RemoveSubject", "Remove Subject"))
			.OnClicked_Lambda([Settings]()
			{
				Settings->Subject->RemoveSubject();

				return FReply::Handled();
			})
		];
}

#undef LOCTEXT_NAMESPACE
