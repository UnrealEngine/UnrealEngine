// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoBaseLiveLinkSubjectCustomization.h"
#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"
#include "MetaHumanVideoBaseLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanLocalLiveLinkSubjectMonitorWidget.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"

#include "Widgets/Text/STextBlock.h"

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

	IDetailCategoryBuilder& MonitorCategory = InDetailBuilder.EditCategory("Image", LOCTEXT("Image", "Image"), ECategoryPriority::Important);

	TSharedPtr<SMetaHumanLocalLiveLinkSubjectMonitorWidget> LocalLiveLinkSubjectMonitorWidget = SNew(SMetaHumanLocalLiveLinkSubjectMonitorWidget, Settings);

	MonitorCategory.AddCustomRow(LOCTEXT("Image", "Image"))
		.WholeRowContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.MaxHeight(200)
			[
				SNew(SMetaHumanVideoBaseLiveLinkSubjectMonitorWidget, Settings, LocalLiveLinkSubjectMonitorWidget)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				LocalLiveLinkSubjectMonitorWidget.ToSharedRef()
			]
		];

	TSharedRef<IPropertyHandle> FocalLengthProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanVideoBaseLiveLinkSubjectSettings, FocalLength));
	IDetailPropertyRow* FocalLengthRow = InDetailBuilder.EditDefaultProperty(FocalLengthProperty);
	check(FocalLengthRow);

	TSharedPtr<SWidget> NameWidget, ValueWidget;
	FocalLengthRow->GetDefaultWidgets(NameWidget, ValueWidget);

	FocalLengthRow->CustomWidget()
		.NameContent()
		[
			NameWidget.ToSharedRef()
		]
		.ValueContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.ToolTipText_Lambda([Settings]()
			{
				if (Settings->FocalLength < 0)
				{
					return LOCTEXT("FocalNotSetTooltip", "Focal length is set when a Head Translation Neutral is captured");
				}
				else
				{
					return FText::FromString(FString::Printf(TEXT("%.2f pixels"), Settings->FocalLength));
				}
			})
			.Text_Lambda([Settings]()
			{
				if (Settings->FocalLength < 0)
				{ 
					return LOCTEXT("FocalNotSet", "Not Set");
				}
				else
				{
					return FText::FromString(FString::Printf(TEXT("%.2f px"), Settings->FocalLength));
				}
			})
		];
}

#undef LOCTEXT_NAMESPACE
