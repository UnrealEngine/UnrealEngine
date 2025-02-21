// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoBaseLiveLinkSubjectCustomization.h"
#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"
#include "MetaHumanVideoBaseLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanLocalLiveLinkSubjectMonitorWidget.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"

#define LOCTEXT_NAMESPACE "MetaHumanVideoBaseLiveLinkSource"



TSharedRef<IDetailCustomization> FMetaHumanVideoBaseLiveLinkSubjectCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanVideoBaseLiveLinkSubjectCustomization>();
}

void FMetaHumanVideoBaseLiveLinkSubjectCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);

	check(Objects.Num() == 1);
	UMetaHumanVideoBaseLiveLinkSubjectSettings* Settings = Cast<UMetaHumanVideoBaseLiveLinkSubjectSettings>(Objects[0]);

	if (!Settings->bHasSubject)
	{
		return;
	}

	IDetailCategoryBuilder& MonitorCategory = InDetailBuilder.EditCategory("Monitor", LOCTEXT("Monitor", "Monitor"), ECategoryPriority::Important);

	TSharedPtr<SMetaHumanLocalLiveLinkSubjectMonitorWidget> LocalLiveLinkSubjectMonitorWidget = SNew(SMetaHumanLocalLiveLinkSubjectMonitorWidget, Settings);

	MonitorCategory.AddCustomRow(LOCTEXT("Monitor", "Monitor"))
		.WholeRowContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.MaxHeight(400)
			[
				SNew(SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget, Settings, LocalLiveLinkSubjectMonitorWidget)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				LocalLiveLinkSubjectMonitorWidget.ToSharedRef()
			]
		];
}

#undef LOCTEXT_NAMESPACE
