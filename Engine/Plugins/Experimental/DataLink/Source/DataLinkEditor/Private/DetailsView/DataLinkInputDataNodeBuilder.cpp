// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataLinkInputDataNodeBuilder.h"
#include "DataLinkInstance.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

FDataLinkInputDataNodeBuilder::FDataLinkInputDataNodeBuilder(const TSharedRef<IPropertyHandle>& InInputDataElementHandle)
	: FInstancedStructDataDetails(InInputDataElementHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDataLinkInputData, Payload)))
	, InputDataElementHandle(InInputDataElementHandle)
	, InputNameHandle(InInputDataElementHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDataLinkInputData, InputDisplayName)).ToSharedRef())
{
}

void FDataLinkInputDataNodeBuilder::GenerateHeaderRowContent(FDetailWidgetRow& InNodeRow)
{
	FInstancedStructDataDetails::GenerateHeaderRowContent(InNodeRow);

	FText InputName;
	InputNameHandle->GetValueAsDisplayText(InputName);

	InNodeRow
		.ShouldAutoExpand(true)
		.NameContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(INVTEXT("["))
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(3, 0, 0, 0)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(InputDataElementHandle->GetArrayIndex()))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(3, 0, 0, 0)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(INVTEXT("]"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(5, 0, 0, 0)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(InputName)
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		];
}

void FDataLinkInputDataNodeBuilder::Tick(float InDeltaTime)
{
	// TODO: Logic in FInstancedStructDataDetails::Tick calls EnumerateConstRawData which does not check that the underlying handle still has a valid property node
	if (InputDataElementHandle->IsValidHandle())
	{
		FInstancedStructDataDetails::Tick(InDeltaTime);
	}
}
