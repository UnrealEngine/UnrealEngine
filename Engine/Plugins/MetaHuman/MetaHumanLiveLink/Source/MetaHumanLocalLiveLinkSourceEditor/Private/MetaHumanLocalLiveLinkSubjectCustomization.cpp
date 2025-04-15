// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLocalLiveLinkSubjectCustomization.h"
#include "MetaHumanLocalLiveLinkSubjectSettings.h"
#include "MetaHumanLocalLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanLocalLiveLinkSubject.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "EditorFontGlyphs.h"
#include "Widgets/Text/STextBlock.h"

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
	if (!CategoryNames.Contains("Monitor") && !CategoryNames.Contains("Image") && !CategoryNames.Contains("Audio"))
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

	TSharedRef<IPropertyHandle> RemoveProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanLocalLiveLinkSubjectSettings, Remove));
	IDetailPropertyRow* RemoveRow = InDetailBuilder.EditDefaultProperty(RemoveProperty);
	check(RemoveRow);

	RemoveRow->CustomWidget()
		.NameContent()
		[
			SNew(STextBlock)
		]
		.ValueContent()
		[
			SNew(SButton)
			.Text(LOCTEXT("RemoveSubject", "Remove Subject"))
			.OnClicked_Lambda([Settings]()
			{
				Settings->Subject->RemoveSubject();

				return FReply::Handled();
			})
		];

	IDetailCategoryBuilder& InfoCategory = InDetailBuilder.EditCategory("Information", LOCTEXT("Information", "Information"), ECategoryPriority::Important);

	TSharedRef<IPropertyHandle> StateProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanLocalLiveLinkSubjectSettings, State));
	IDetailPropertyRow* StateRow = InDetailBuilder.EditDefaultProperty(StateProperty);
	check(StateRow);

	TSharedPtr<SWidget> NameWidget, ValueWidget;
	StateRow->GetDefaultWidgets(NameWidget, ValueWidget);

	StateRow->CustomWidget()
		.NameContent()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.Padding(0, 4, 0 ,0)
			[
				SNew(STextBlock)
				.Font(FAppStyle::Get().GetFontStyle("FontAwesome.8"))
				.Text(FEditorFontGlyphs::Circle)
				.ColorAndOpacity_Lambda([Settings]()
				{
					return Settings->StateLED;
				})
			]
			+SHorizontalBox::Slot()
			.Padding(5, 0, 0 ,0)
			.AutoWidth()
			[
				NameWidget.ToSharedRef()
			]
		]
		.ValueContent()
		[
			ValueWidget.ToSharedRef()
		];

	TSharedRef<IPropertyHandle> StateLEDProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanLocalLiveLinkSubjectSettings, StateLED));
	IDetailPropertyRow* StateLEDRow = InDetailBuilder.EditDefaultProperty(StateLEDProperty);
	check(StateLEDRow);

	StateLEDRow->Visibility(EVisibility::Hidden);
}

#undef LOCTEXT_NAMESPACE
